import struct

from pathlib import Path


class PE:
    def __init__(self, path, data=None):
        self.path = Path(path)
        self.b = self.path.read_bytes() if data is None else data
        pe = self.u32(0x3c)
        assert self.b[pe:pe+4] == b'PE\0\0'
        self.machine, count = self.unpack('<HH', pe+4)
        optional_size = self.u16(pe+20)
        opt = pe+24
        self.is64 = self.u16(opt) == 0x20b
        self.base = self.unpack('<Q' if self.is64 else '<I', opt+(24 if self.is64 else 28))[0]
        self.dirs = [self.unpack('<II', opt+(112 if self.is64 else 96)+i*8) for i in range(16)]
        sec = opt+optional_size
        self.sections = []
        for i in range(count):
            o = sec+40*i
            name = self.b[o:o+8].rstrip(b'\0').decode()
            virtual_size, rva, size, offset = self.unpack('<IIII', o+8)
            self.sections.append(dict(name=name, rva=rva, virtual_size=virtual_size, size=size, offset=offset))

    def unpack(self, fmt, offset):
        return struct.unpack_from(fmt, self.b, offset)

    def u16(self, offset):
        return self.unpack('<H', offset)[0]

    def u32(self, offset):
        return self.unpack('<I', offset)[0]

    def offset(self, rva):
        for s in self.sections:
            if s['rva'] <= rva < s['rva']+max(s['size'], s['virtual_size']):
                return s['offset']+rva-s['rva']
        if rva < min(s['rva'] for s in self.sections):
            return rva
        raise ValueError(hex(rva))

    def cstr(self, rva):
        o = self.offset(rva)
        return self.b[o:self.b.index(b'\0', o)].decode(errors='replace')

    def exports(self):
        rva, size = self.dirs[0]
        if not rva:
            return []
        o = self.offset(rva)
        _, _, _, _, _, base, funcs, names, frva, nrva, orva = self.unpack('<IIHHIIIIIII', o)
        result = []
        for i in range(names):
            name = self.cstr(self.u32(self.offset(nrva)+i*4))
            ordinal = self.u16(self.offset(orva)+i*2)
            address = self.u32(self.offset(frva)+ordinal*4)
            result.append(dict(name=name, ordinal=base+ordinal, rva=address, va=self.base+address, offset=self.offset(address)))
        return result

    def resources(self):
        rva, size = self.dirs[2]
        if not rva:
            return []
        start = self.offset(rva)
        result = []
        def walk(rel, path):
            if len(path)>4:
                raise ValueError('resource depth')
            o = start+rel
            named, ids = self.unpack('<HH', o+12)
            for i in range(named+ids):
                name, target = self.unpack('<II', o+16+i*8)
                if name & 0x80000000:
                    no = start+(name & 0x7fffffff)
                    n = self.u16(no)
                    key = self.b[no+2:no+2+n*2].decode('utf-16le')
                else:
                    key = name
                if target & 0x80000000:
                    walk(target & 0x7fffffff, path+[key])
                else:
                    drva, length, cp, _ = self.unpack('<IIII', start+target)
                    off = self.offset(drva)
                    result.append(dict(path=path+[key], offset=off, size=length, data=self.b[off:off+length]))
        walk(0, [])
        return result

    def strings(self):
        result = []
        for r in self.resources():
            if r['path'][0] != 6:
                continue
            b = r['data']
            o = 0
            for i in range(16):
                n = struct.unpack_from('<H', b, o)[0]
                o += 2
                value = b[o:o+n*2].decode('utf-16le')
                if value:
                    result.append(dict(id=(r['path'][1]-1)*16+i, lang=r['path'][2], text=value, offset=r['offset']+o))
                o += n*2
        return result
