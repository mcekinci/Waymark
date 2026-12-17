"""Check source and runtime paths and text for retired names."""
import argparse
import hashlib
import json
import os
import re
import stat
import struct
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

# Third-party exception pinned by path, term and SHA-256.
ALLOWED = {
    ('Drivers/Network/X64/Intel-I211-12.18.13.0/e1r68x64.din', 'trade' ' secret'):
        '27ec9f024144b1875e383c3dc7aa238e1212ea6df44489a391c7bdbc5c16bca6',
}
SOURCE_EXCLUSIONS = {'build', 'work', '.planning', '.git', '__pycache__',
                     '.claude', '.impeccable', '.taste-skill', 'private'}
ENCODINGS = ('ascii', 'utf-16-le', 'utf-16-be')
PNG_MAGIC = b'\x89PNG\r\n\x1a\n'
COMPILER_SWITCH = '/GS-'


def read_policy(public):
    default = Path(__file__).resolve().parents[1] / 'private/legacy_terms.json'
    terms_file = default if public else Path(os.environ.get('WAYMARK_SCAN_POLICY') or default)
    if not terms_file.is_file():
        raise ValueError('the private term list is required (tools/private/legacy_terms.json)')
    policy = json.loads(terms_file.read_text(encoding='utf-8-sig'))
    for section in ('retired', 'legacy', 'known', 'word_labels', 'short_labels'):
        if not policy.get(section):
            raise ValueError(f'missing or empty private term list section: {section}')
    return policy


def compile_terms(terms, encoding, policy, public):
    def encode(token):
        return token.encode(encoding)

    def encoded_class(characters):
        brackets = b'[' + characters + b']'
        if encoding == 'utf-16-le':
            return brackets + b'\0'
        if encoding == 'utf-16-be':
            return b'\0' + brackets
        return brackets

    word = encoded_class(b'a-z0-9')
    delimiter = encoded_class(rb'\x00\x09\x0a\x0d\x20-\x2f\x3a-\x40\x5b-\x60\x7b-\x7e')
    patterns = {}
    for label, spellings in terms.items():
        alternatives = []
        tokens = tuple(encode(term.lower()) for term in spellings)
        for raw in tokens:
            token = re.escape(raw)
            if label in policy['short_labels'] and (not public or label == COMPILER_SWITCH[1:-1]):
                # Punctuation and whitespace delimit actual short ASCII words.
                token = b'(?:^|(?<=' + delimiter + b'))' + token + b'(?=$|' + delimiter + b')'
            elif (label in policy['word_labels'] or raw == encode('re' 'vo')
                  or (not public and label in policy['known'])):
                token = b'(?<!' + word + b')' + token + b'(?!' + word + b')'
            alternatives.append(token)
        patterns[label] = tokens, re.compile(b'|'.join(alternatives))
    return patterns


def without_compiler_switch(data, encoding):
    def encode(token):
        return token.encode(encoding)

    boundary = b'(?:' + b'|'.join(re.escape(encode(ch)) for ch in ' \t\r\n\'"\x60\0') + b')'
    # Remove the switch only where it is its own argument (also in quoted examples).
    switch = re.compile(b'(^|' + boundary + b')' + re.escape(encode(COMPILER_SWITCH.lower()))
                        + b'(?=$|' + boundary + b')')
    return switch.sub(lambda match: match[1] + encode(' ' * len(COMPILER_SWITCH)), data)


def png_pixels(data):
    """Yield byte ranges occupied by PNG image data, including PNGs inside icons."""
    position = 0
    while (start := data.find(PNG_MAGIC, position)) >= 0:
        position = start + len(PNG_MAGIC)
        while position + 12 <= len(data):
            size = int.from_bytes(data[position:position + 4], 'big')
            name = data[position + 4:position + 8]
            end = position + 8 + size
            if not name.isalpha() or end + 4 > len(data):
                break
            if name == b'IDAT':
                yield position + 8, end
            position = end + 4
            if name == b'IEND':
                break


def occurrences(patterns, data, excluded=()):
    tokens, pattern = patterns
    for token in tokens:
        offset = data.find(token)
        while offset >= 0:
            match = pattern.match(data, offset)
            if match and not any(lo <= offset and match.end() <= hi for lo, hi in excluded):
                yield offset, match.end()
            offset = data.find(token, offset + 1)


def require(condition):
    if not condition:
        raise ValueError('unsupported PE structure')


class Image:
    """Only accept file-backed, unambiguous mappings in conventional x86/x64 images."""

    def word(self, pos):
        return struct.unpack_from('<I', self.raw, pos)[0]

    def __init__(self, raw):
        self.raw = raw
        self.records = None
        pe = self.word(60)
        require(raw[:2] == b'MZ' and 64 <= pe <= len(raw)-24 and pe % 4 == 0)
        self.pe = pe
        signature, machine, count, size, flags = struct.unpack_from('<4sHH12xHH', raw, pe)
        require(signature == b'PE\0\0' and flags & 2 and 1 <= count <= 96)
        opt = pe + 24
        self.wide = machine == 0x8664
        prefix = 112 if self.wide else 96
        magic = struct.unpack_from('<H', raw, opt)[0]
        require((machine, magic) in ((0x8664, 0x20b), (0x14c, 0x10b)))
        require(size >= prefix and opt + size + 40*count <= len(raw))
        self.base = self.word(opt + 28) if not self.wide else struct.unpack_from('<Q', raw, opt+24)[0]
        require(not self.base % 65536)
        align, file_align = struct.unpack_from('<II', raw, opt+32)
        image_size, self.headers = struct.unpack_from('<II', raw, opt+56)
        require(512 <= file_align <= 65536 and align >= max(4096, file_align)
                and not (align & (align-1) or file_align & (file_align-1)))
        require(opt + size + 40*count <= self.headers <= len(raw)
                and not self.headers % file_align and not image_size % align)
        self.sections = []
        previous = self.headers
        for pos in range(opt + size, opt + size + 40*count, 40):
            name, length, rva, stored, start, attrs = struct.unpack_from('<8sIIII12xI', raw, pos)
            require(length and rva >= previous and not rva % align)
            previous = rva + max(length, stored)
            if stored:
                require(self.headers <= start and start + stored <= len(raw)
                        and not (start % file_align or stored % file_align))
                for section in self.sections:
                    require(start >= section.stop or start + stored <= section.start)
            self.sections.append(Section(name.rstrip(b'\0').decode('ascii'), rva, start,
                                         start + stored, min(stored, length), attrs))
        require(previous <= image_size < previous + align)
        number = self.word(opt + prefix - 4)
        require(number <= 16 and size >= prefix + 8*number)
        self.dirs = [(0, 0)] * 16
        for index in range(number):
            addr, length = struct.unpack_from('<II', raw, opt + prefix + 8*index)
            if not addr and not length:
                continue
            require(addr and length)
            if index == 4:  # Certificates use file offsets.
                require(addr % 8 == 0 and addr >= max(s.stop for s in self.sections)
                        and addr + length <= len(raw))
                continue
            self.map(addr, length)
            for other, span in self.dirs:
                require(addr + length <= other or other + span <= addr)
            self.dirs[index] = addr, length

    def map(self, addr, length=1):
        for s in self.sections:
            if s.rva <= addr and addr + length <= s.rva + s.length:
                return s.start + addr - s.rva, s
        raise ValueError('unmapped address')

    def section(self, pos):
        return next((s for s in self.sections if s.start <= pos < s.stop), None)

    def data(self, addr, length):
        pos, s = self.map(addr, length)
        require(s.readonly() and not self.directory_overlap(addr, length))
        return pos

    def directory_overlap(self, addr, length, skip=None):
        return any(i != skip and addr < r+n and r < addr+length
                   for i, (r, n) in enumerate(self.dirs) if n)

    def resource_strings(self):
        # RT_STRING entries are counted, not terminated. A length word does
        # not satisfy the ordinary boundary regex for a standalone label.
        addr, size = self.dirs[2]
        if not size:
            return
        base, _ = self.map(addr, size)
        visited = set()

        def entries(offset):
            require(offset not in visited and offset+16 <= size)
            visited.add(offset)
            count = sum(struct.unpack_from('<HH', self.raw, base+offset+12))
            require(offset+16+8*count <= size)
            for i in range(count):
                yield struct.unpack_from('<II', self.raw, base+offset+16+i*8)

        for kind, blocks in entries(0):
            if kind != 6:
                continue
            require(blocks & 0x80000000)
            for _, languages in entries(blocks & 0x7fffffff):
                require(languages & 0x80000000)
                for _, leaf in entries(languages & 0x7fffffff):
                    require(leaf+16 <= size)
                    rva, length = struct.unpack_from('<II', self.raw, base+leaf)
                    require(addr <= rva and rva+length <= addr+size)
                    pos = base + rva-addr
                    end = pos + length
                    for _ in range(16):
                        require(pos+2 <= end)
                        length = 2*struct.unpack_from('<H', self.raw, pos)[0]
                        pos += 2
                        require(pos+length <= end)
                        if length:
                            yield pos, pos+length
                        pos += length

    def check_names(self, addr):
        # A directory may reference strings outside its own span. A name
        # pointing into a numeric field takes precedence over its binary use.
        def name(rva):
            pos, section = self.map(rva)
            end = self.raw.find(b'\0', pos, section.start + section.length)
            require(end >= pos and not (rva <= addr <= rva + end-pos))

        exports, length = self.dirs[0]
        if exports:
            require(length >= 40)
            pos, _ = self.map(exports, length)
            name(self.word(pos+12))
            count = self.word(pos+24)
            if count:
                table, _ = self.map(self.word(pos+32), count*4)
                for i in range(count):
                    name(self.word(table+4*i))

        width = 8 if self.wide else 4
        for directory, stride in ((1, 20), (13, 32)):
            start, length = self.dirs[directory]
            if not start:
                continue
            base, _ = self.map(start, length)
            for pos in range(base, base+length-stride+1, stride):
                if not any(self.raw[pos:pos+stride]):
                    break
                if directory == 1:
                    name(self.word(pos+12))
                    lookup = self.word(pos) or self.word(pos+16)
                else:
                    require(self.word(pos) == 1)
                    name(self.word(pos+4))
                    lookup = self.word(pos+16)
                slot, section = self.map(lookup, width)
                while slot+width <= section.start + section.length:
                    value = int.from_bytes(self.raw[slot:slot+width], 'little')
                    if not value:
                        break
                    if value < 1 << (8*width-1):
                        name(value+2)
                    slot += width
                else:
                    raise ValueError('unterminated import table')
            else:
                raise ValueError('unterminated import directory')

    def functions(self):
        addr, size = self.dirs[3]
        require(addr % 4 == 0 and size and size % 12 == 0)
        start, s = self.map(addr, size)
        require(s.readonly())
        last = 0
        for pos in range(start, start+size, 12):
            begin, end, unwind = struct.unpack_from('<III', self.raw, pos)
            require(last <= begin < end and not unwind % 4)
            require(self.map(begin, end-begin)[1].code())
            info = self.data(unwind, 4)
            version, prolog, slots, frame = self.raw[info:info+4]
            require(version & 7 in (1, 2) and version >> 3 <= 4 and prolog <= end-begin)
            tail = 4 + ((slots+1) & ~1)*2
            self.data(unwind, tail + (12 if version >> 3 == 4 else 4 if version >> 3 else 0))
            yield pos, begin, end, info + tail, version >> 3
            last = end

    def jump_table(self, entry):
        # MSVC x64 switch tables: 4-byte RVAs into one function's code. The entry and at least three of the two
        # entries on each side must land in the same function (from the exception directory).
        def function(addr):
            try:
                pos, s = self.map(addr, 4)
            except ValueError:
                return None
            if not s.readonly() or self.directory_overlap(addr, 4):
                return None
            value = self.word(pos)
            return next(((begin, end) for _, begin, end, _, _ in self.records if begin <= value < end), None)
        own = function(entry)
        return bool(own) and sum(function(entry + 4*k) == own for k in (-2, -1, 1, 2)) >= 3

    def action_table(self, addr, starts, handlers):
        # MSVC compressed exception data. Follow a language handler's FuncInfo
        # to a short unwind map of funclet RVAs (one-byte counts and links).
        for tail in handlers:
            handler, record = struct.unpack_from('<II', self.raw, tail)
            if not record or record >= addr:
                continue
            try:
                if not self.map(handler)[1].code():
                    continue
                info = self.data(record, 9)
                if self.raw[info] != 0x28:
                    continue
                table = self.word(info+1)
                if not table < addr < table+636 or (addr-table-2) % 5:
                    continue
                count = self.raw[self.data(table, 1)]
                if count & 1 or count < 4:
                    continue
                size = 1 + 5*(count >> 1)
                pos = self.data(table, size)
                if addr+4 > table+size or self.word(info+5) != table+size:
                    continue
                self.data(table+size, 1)
                if all(self.raw[pos+i] == (14 if i == 1 else 46)
                       and self.word(pos+i+1) in starts for i in range(1, size, 5)):
                    return True
            except (ValueError, struct.error):
                continue
        return False

    def instruction(self, pos, addr, begin, end):
        raw = self.raw
        delta = struct.unpack_from('<i', raw, pos)[0]
        if raw[pos-3:pos] == b'\x48\xff\x25' and begin <= addr-3 and addr+4 == end:
            target = addr + 4 + delta
            iat, size = self.dirs[12]
            require(iat <= target <= iat+size-8 and not target % 8)
            slot, s = self.map(target, 8)
            require(s.readonly() and any(raw[slot:slot+8]))
            return 'RIP-relative import jump'
        if raw[pos-2:pos] == b'\x80\x3d' and raw[pos+4] == 0:
            left, right = addr-2, addr+5
        elif raw[pos-3:pos] == b'\x44\x38\x2d':
            left, right = addr-3, addr+4
        else:
            return
        require(begin <= left and right+2 <= end)
        branch = pos + right-addr
        require(raw[branch] == 0x75 and begin <= right+2+struct.unpack_from('b', raw, branch+1)[0] < end)
        target = right + delta
        _, s = self.map(target)
        require(s.attrs & 0xe0000000 == 0xc0000000 and not self.directory_overlap(target, 1))
        return 'RIP-relative byte compare'

    def relocated(self, addr, pos):
        target = self.word(pos) - self.base
        require(addr % 4 == 0 and self.map(target)[1].code() and not self.directory_overlap(target, 1))
        page_dir, size = self.dirs[5]
        start, section = self.map(page_dir, size)
        require(section.readonly() and not page_dir % 4)
        stop = start + size
        hits = 0
        while start < stop:
            page, length = struct.unpack_from('<II', self.raw, start)
            require(not page % 4096 and length >= 8 and not length % 4 and start+length <= stop)
            for entry, in struct.iter_unpack('<H', self.raw[start+8:start+length]):
                if entry >> 12 == 3 and page + (entry & 4095) == addr:
                    hits += 1
            start += length
        return hits == 1

    def rich(self, pos):
        end = pos+1
        require(end % 4 == 0 and 88 <= end <= self.pe-8 and self.raw[end:end+4] == b'Rich')
        key = self.word(end+4)

        def rotate(n, bits):
            bits %= 32
            return (n << bits) | (n >> (32-bits))

        for start in range(end-24, 63, -8):
            if self.word(start) ^ key != 0x536e6144:
                continue
            require(all(self.word(i) == key for i in range(start+4, start+16, 4)))
            total = start + sum(rotate(self.raw[i], i) for i in range(start) if not 60 <= i < 64)
            total += sum(rotate(self.word(i)^key, self.word(i+4)^key)
                         for i in range(start+16, end, 8))
            return total & 0xffffffff == key
        return False

    def classify(self, pos, stop):
        try:
            if not self.wide and stop-pos == 3 and pos < self.pe and self.rich(pos):
                return 'Rich checksum boundary'
            s = self.section(pos)
            if not s:
                return
            addr = s.rva + pos-s.start
            if pos+4 > s.start+s.length or self.directory_overlap(addr, 4, 3 if self.wide else None):
                return
            self.check_names(addr)
            if not self.wide:
                if s.readonly() and self.relocated(addr, pos):
                    return 'HIGHLOW code pointer'
                return
            reason = None
            starts, handlers = set(), set()
            if self.records is None:
                self.records = tuple(self.functions())
            for record, begin, end, tail, flags in self.records:
                if pos in (record, record+4):
                    reason = 'exception-table function RVA'
                elif begin <= addr < end:
                    reason = self.instruction(pos, addr, begin, end)
                starts.add(begin)
                if flags == 3:
                    handlers.add(tail)
            if reason:
                return reason
            if s.readonly() and self.action_table(addr, starts, handlers):
                return 'exception action RVA'
            # The label sits inside one 4-byte entry of a switch jump table.
            if s.readonly() and addr % 4 + stop-pos <= 4 and self.jump_table(addr - addr % 4):
                return 'switch jump-table RVA'
        except (ValueError, IndexError, struct.error):
            return


class Section(NamedTuple):
    name: str
    rva: int
    start: int
    stop: int
    length: int
    attrs: int

    def readonly(self):
        return self.attrs & 0xe0000000 == 0x40000000

    def code(self):
        return self.attrs & 0xe0000020 == 0x60000020


def public_binary_words(raw, path, digest):
    if not raw or not raw.startswith(b'MZ'):
        return {}
    exclusions = {}
    # The static C runtime names its floating-point remainder function in this table.
    prefix = b'\0modf\0\0\0\0ldexp\0\0\0_cabs\0\0\0_hypot\0\0'
    math_word = b'f' + b'mod'
    offset = raw.find(prefix + math_word + b'\0\0\0\0frexp\0\0\0_y0\0_y1\0_yn\0')
    if offset >= 0:
        start = offset + len(prefix)
        exclusions['F' + 'Mod'] = ((start, start + len(math_word)),)

    # The pinned archive DLL names the Apple IIGS using the ZIP platform label.
    # Match the surrounding bytes because this label moves between engine builds.
    match = re.fullmatch(r'(?:(?:PE/)?payload/)?Apps/Files/(X64|X86)/Archive/7z\.dll', path)
    if match:
        manifest = Path(__file__).resolve().parents[1] / 'archive_engine_manifest.json'
        expected = json.loads(manifest.read_text(encoding='utf-8'))['runtime'][match[1]]['sha256']
        marker = b'APPLE ' + COMPILER_SWITCH[1:-1].encode() + b'\0\0\0\0OS/2\0'
        offset = raw.find(marker)
        if digest == expected and offset >= 0:
            start = offset + len(b'APPLE ')
            exclusions[COMPILER_SWITCH[1:-1]] = ((start, start + 2),)
    # The pinned PawnIO installer has incidental short-label bytes in its binary data.
    if (path in ('Apps/Legacy/X64/PawnIO/PawnIO_setup.exe',
                 'PE/payload/Apps/Legacy/X64/PawnIO/PawnIO_setup.exe',
                 'payload/Apps/Legacy/X64/PawnIO/PawnIO_setup.exe')
            and digest == '1f519a22e47187f70a1379a48ca604981c4fcf694f4e65b734aaa74a9fba3032'):
        exclusions['M' + 'RI'] = ((0x1DFF49, 0x1DFF4C),)
        exclusions['B' + 'BY'] = ((0x18DC0E, 0x18DC11),)
        exclusions[COMPILER_SWITCH[1:-1]] = ((0xC7E66, 0xC7E68), (0x10C71B, 0x10C71D))
    return exclusions


def source_files(root, sources, public):
    stack = [root]
    while stack:
        path = stack.pop()
        relative = path.relative_to(root)
        if public and relative.parts == ('.git',):
            continue
        if sources and (path.name.casefold() in SOURCE_EXCLUSIONS
                        or path.name.startswith('Codex-Release') or '.bak' in path.name):
            continue
        try:
            attributes = getattr(path.lstat(), 'st_file_attributes', 0)
            if path.is_symlink() or attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                raise ValueError('symbolic link or reparse point cannot be scanned')
            if path.is_dir():
                if path != root:
                    yield relative.as_posix(), None
                stack.extend(sorted(path.iterdir(), reverse=True))
            else:
                yield relative.as_posix(), path.read_bytes()
        except (OSError, ValueError) as error:
            raise ValueError(f'{relative.as_posix()}: {error}') from error


def index_files(root, match_files):
    git = ['git', '-C', str(root)]
    records = subprocess.check_output([*git, 'ls-files', '--stage', '-z']).split(b'\0')
    with subprocess.Popen([*git, 'cat-file', '--batch'], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE) as blobs:
        for record in filter(None, records):
            metadata, path = record.split(b'\t', 1)
            file_mode, oid, stage = metadata.split()
            name = path.decode('utf-8')
            if file_mode not in (b'100644', b'100755') or stage != b'0':
                raise ValueError(f'non-regular or unmerged index entry: {name}')
            blobs.stdin.write(oid + b'\n')
            blobs.stdin.flush()
            header = blobs.stdout.readline().split()
            if len(header) != 3 or header[:2] != [oid, b'blob']:
                raise ValueError(f'cannot read index blob: {name}')
            size = int(header[2])
            data = blobs.stdout.read(size)
            if len(data) != size or blobs.stdout.read(1) != b'\n':
                raise ValueError(f'incomplete index blob: {name}')
            if match_files and data != (root / name).read_bytes():
                raise ValueError(f'index differs from generated file: {name}')
            yield name, data
        blobs.stdin.close()
        if blobs.wait():
            raise ValueError('could not read the git index')


def scan(root, sources=False, public=False, index=False, match_files=False, verbose=False):
    policy = read_policy(public)
    strict = policy['legacy'] | policy['known']
    terms = policy['retired'] | strict
    pins_file = Path(__file__).with_name('legacy-source-pins.json')
    pins = json.loads(pins_file.read_text(encoding='utf-8')) if (sources or public) and pins_file.is_file() else {}
    compiled = {encoding: compile_terms(terms, encoding, policy, public) for encoding in ENCODINGS}
    switch_label = COMPILER_SWITCH[1:-1]
    blocked_count = known_count = allowed_count = file_count = 0

    files = index_files(root, match_files) if index else source_files(root, sources, public)
    for path, raw in files:
        name = path.encode('ascii', errors='replace').lower()
        data = raw.lower() if raw is not None else b''
        encodings = ENCODINGS if b'\0' in data else ('ascii',)
        switch_text = COMPILER_SWITCH.lower()
        switch_checked = {encoding: without_compiler_switch(data, encoding)
                          for encoding in encodings if switch_text.encode(encoding) in data}
        # Incidental bytes inside encoded pixels are not standalone words.
        pixels = tuple(png_pixels(raw)) if raw and Path(path).suffix.lower() in ('.png', '.ico') else ()
        digest = hashlib.sha256(raw).hexdigest() if raw is not None else None
        binary_words = public_binary_words(raw, path, digest) if public else {}
        file_count += raw is not None
        image = None
        strings = []
        if public and raw and raw.startswith(b'MZ') and Path(path).suffix.lower() in ('.exe', '.dll', '.sys'):
            try:
                image = Image(raw)
                strings.extend(image.resource_strings())
            except (ValueError, struct.error):
                image = None  # Unsupported images still get the complete text scan.
        for label in terms:
            name_hit = next(occurrences(compiled['ascii'][label], name), None)
            content_hit = None
            for encoding in encodings:
                checked = switch_checked.get(encoding, data) if label == switch_label else data
                excluded = pixels if label == switch_label else ()
                if encoding == 'ascii':
                    excluded += binary_words.get(label, ())
                for pos, stop in occurrences(compiled[encoding][label], checked, excluded):
                    section = image.section(pos) if image else None
                    location = section.name if section else 'outside sections'
                    if image and pos < image.headers:
                        location = 'headers'
                    reason = None
                    if (image and encoding == 'ascii' and label in policy['short_labels']
                            and 2 <= stop-pos <= 3):
                        reason = image.classify(pos, stop)
                    if reason:
                        if verbose:
                            print(f'FIELD {label}: {path} {encoding} 0x{pos:08x} {location} {reason}')
                    elif not content_hit:
                        content_hit = f'{encoding} 0x{pos:08x} {location} (no verified exception)'
                        if not verbose:
                            break
                if content_hit and not verbose:
                    break
            if not content_hit and label == switch_label:
                for start, stop in strings:
                    text = without_compiler_switch(data[start:stop], 'utf-16-le')
                    hit = next(occurrences(compiled['utf-16-le'][label], text), None)
                    if hit:
                        content_hit = f'utf-16-le 0x{start+hit[0]:08x} (string resource)'
                        break
            if not (name_hit or content_hit):
                continue
            if (not name_hit and label in policy['retired'] and digest is not None
                    and pins.get(path, {}).get(label) == digest):
                allowed_count += 1
                print(f'ALLOWED {label}: {path} (pinned source migration or negative fixture)')
            elif not public and digest is not None and ALLOWED.get((path, label)) == digest:
                allowed_count += 1
                print(f'ALLOWED {label}: {path} (pinned third-party file)')
            elif not public and label in policy['known']:
                known_count += 1
                print(f'KNOWN (decide later) {label}: {path}')
            else:
                blocked_count += 1
                detail = f'path at 0x{name_hit[0]:08x}' if name_hit else content_hit
                print(f'BLOCK {label}: {path} ({detail})')

    scope = 'Index' if index else 'Public' if public else 'Legacy'
    print(f'{scope} scan: {file_count} files scanned; {blocked_count} hits '
          f'({blocked_count} blocked, {known_count} known, {allowed_count} allowed, 0 errors).')
    return int(bool(blocked_count))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path, help='staged runtime or source directory')
    parser.add_argument('--sources', action='store_true', help='skip generated and private source trees')
    parser.add_argument('--public', action='store_true', help='block private component names in source')
    parser.add_argument('--index', action='store_true', help='read staged Git paths and blobs')
    parser.add_argument('--match-files', action='store_true', help='verify index blobs equal the generated files')
    parser.add_argument('--verbose', action='store_true', help='list verified PE fields')
    parser.add_argument('--optional', action='store_true',
                        help='skip with a notice when the private term list is absent (clean public builds)')
    options = parser.parse_args()
    if options.optional and not (Path(__file__).resolve().parents[1] / 'private/legacy_terms.json').is_file():
        print('Legacy scan skipped: the maintainer term list (tools/private/legacy_terms.json) is not present.')
        raise SystemExit(0)
    if not options.root.is_dir():
        parser.error(f'not a directory: {options.root}')
    if options.index and not options.public or options.match_files and not options.index:
        parser.error('--index needs --public and --match-files needs --index')
    try:
        raise SystemExit(scan(options.root, options.sources, options.public, options.index, options.match_files, options.verbose))
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f'Legacy scan error: {error}', file=sys.stderr)
        raise SystemExit(1)
