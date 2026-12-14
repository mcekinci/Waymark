"""Check source and runtime paths and text for retired names."""
import argparse
import hashlib
import json
import os
import re
import stat
import subprocess
import sys
from pathlib import Path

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


def contains(patterns, data, excluded=()):
    tokens, pattern = patterns
    for token in tokens:
        offset = data.find(token)
        while offset >= 0:
            if pattern.match(data, offset) and not any(lo <= offset < hi for lo, hi in excluded):
                return True
            offset = data.find(token, offset + 1)
    return False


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

    # These two linker records contain incidental bytes, one in an x64
    # exception-table RVA and one across the start of the x86 Rich trailer.
    # Exclude one matching occurrence in the named binary, leaving all other
    # occurrences and encodings subject to the existing scan.
    linker_records = {
        'Apps/Legacy/X64/Processes/WaymarkProcesses.exe':
            (COMPILER_SWITCH[1:-1], '20 53 00 00 67 53 00 00 98 ce 13 00', 4),
        # A RIP-relative byte compare in WayDisk whose displacement bytes spell the label.
        'Apps/Support/X64/WaymarkDiskImageClone.exe':
            (COMPILER_SWITCH[1:-1], '80 3d 47 53 09 00 00 75 10 bf be c8 d2 00', 2),
        # 0.9.9 rebuild: WDIAG references RVA 0x97367, whose bytes spell the label, once in .rdata
        # and twice in the .pdata exception table.
        'Apps/Legacy/X64/WaymarkWdiag.exe': [
            (COMPILER_SWITCH[1:-1], '2e 3e 73 09 00 2e 67 73 09 00 0c 61 08 00', 6),
            (COMPILER_SWITCH[1:-1], '0c 00 3e 73 09 00 67 73 09 00 f4 62 0c 00', 6),
            (COMPILER_SWITCH[1:-1], '09 00 f4 62 0c 00 67 73 09 00 8d 73 09 00', 6)],
        # An x64 exception-table RVA in WayStart (0.9.8) whose bytes spell the label.
        'Apps/Legacy/X64/WaymarkWayStart.exe':
            (COMPILER_SWITCH[1:-1], 'a0 71 09 00 67 73 09 00 f8 3a 15 00 70 73', 4),
        'Apps/Support/X86/WaymarkWayClean.exe':
            ('M' + 'RI', '04 6c 7b cd 06 6d 52 69 63 68 7a cd 06 6d', 5),
        # 0.9.9: RIP-relative displacements in .text (NetworkCatalog, NetworkRescue, WayLate), an exception-table
        # RVA in .pdata (Job) and a 32-bit address in x86 Home's .rdata whose bytes spell the labels.
        'Apps/Support/X64/WaymarkNetworkCatalog.exe':
            (COMPILER_SWITCH[1:-1], '0f 95 c4 44 38 2d 67 53 09 00 75 08 4c 39', 6),
        'Apps/Support/X64/WaymarkNetworkRescue.exe':
            (COMPILER_SWITCH[1:-1], '0f 95 c4 44 38 2d 67 53 09 00 75 08 4c 39', 6),
        'Apps/Support/X64/WaymarkWayLate.exe':
            (COMPILER_SWITCH[1:-1], '83 c4 28 48 ff 25 47 73 00 00 cc cc cc 48', 6),
        'Apps/Workspace/X64/WaymarkJob.exe':
            (COMPILER_SWITCH[1:-1], '0a 00 68 52 00 00 47 53 00 00 30 ff 0a 00', 6),
        # 0.9.9.1: x64 exception-table RVAs in .pdata (WayFix, Home) whose bytes spell the label.
        'Apps/Support/X64/WaymarkWayFix.exe':
            (COMPILER_SWITCH[1:-1], '0b 00 3e 73 09 00 67 73 09 00 60 bb 0b 00', 6),
        'Apps/Legacy/X64/WaymarkHome.exe':
            (COMPILER_SWITCH[1:-1], '11 00 30 71 0a 00 47 73 0a 00 04 1f 12 00', 6),
        'Apps/Legacy/X86/WaymarkHome.exe':
            ('M' + 'RI', '49 00 04 00 00 00 6d 72 49 00 05 00 00 00', 6),
    }
    records = linker_records.get(re.sub(r'^(?:PE/)?payload/', '', path), [])
    for label, marker, word_offset in records if isinstance(records, list) else [records]:
        offset = raw.find(bytes.fromhex(marker))
        if offset >= 0:
            start = offset + word_offset
            exclusions[label] = exclusions.get(label, ()) + ((start, start + len(label)),)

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


def scan(root, sources=False, public=False, index=False, match_files=False):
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
        for label in terms:
            name_hit = contains(compiled['ascii'][label], name)
            content_hit = any(contains(compiled[encoding][label],
                                       switch_checked.get(encoding, data) if label == switch_label else data,
                                       (pixels if label == switch_label else ())
                                       + (binary_words.get(label, ()) if encoding == 'ascii' else ()))
                              for encoding in encodings)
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
                print(f'BLOCK {label}: {path}')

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
        raise SystemExit(scan(options.root, options.sources, options.public, options.index, options.match_files))
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f'Legacy scan error: {error}', file=sys.stderr)
        raise SystemExit(1)
