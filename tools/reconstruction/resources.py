"""PE resource round trips. Code/import RVAs and existing resource keys are kept.

Uses only the Python standard library; no binary writer dependency is required.
"""
import struct
from pathlib import Path

def align(n,a=4): return (n+a-1)//a*a
def word(n): return struct.pack('<H',n)
def wide(s): return s.encode('utf-16le')+b'\0\0'
def u16(b,o): return struct.unpack_from('<H',b,o)[0]
def u32(b,o): return struct.unpack_from('<I',b,o)[0]
def token(b,o):
    n=u16(b,o)
    if n==0xffff: return b[o:o+4],o+4
    end=o
    while u16(b,end): end+=2
    return b[o:end+2],end+2
def text_token(b,o,change):
    value,end=token(b,o)
    if u16(value,0)==0xffff: return value,end
    return wide(change(value[:-2].decode('utf-16le'))),end
def pad(b): b.extend(b'\0'*(align(len(b))-len(b)))

def string_table(b,change):
    out=bytearray();o=0
    for _ in range(16):
        n=u16(b,o);o+=2;s=b[o:o+n*2].decode('utf-16le');o+=n*2
        s=change(s);encoded=s.encode('utf-16le');out+=word(len(encoded)//2)+encoded
    assert o==len(b)
    return bytes(out)

def dialog(b,change,refresh_font=False):
    extended=u16(b,0)==1 and u16(b,2)==0xffff
    header=26 if extended else 18
    style=u32(b,12 if extended else 0)
    count=u16(b,16 if extended else 8)
    out=bytearray(b[:header]);o=header
    for i in range(3):
        value,o=(text_token(b,o,change) if i==2 else token(b,o));out+=value
    if style&0x40:
        n=6 if extended else 2;font=bytearray(b[o:o+n]);o+=n
        value,o=token(b,o)
        if refresh_font:
            struct.pack_into('<H',font,0,max(9,u16(font,0)))
            value=wide('Segoe UI')
        out+=font+value
    controls=[]
    for _ in range(count):
        o=align(o);pad(out);n=24 if extended else 18
        raw=b[o:o+n];out+=raw;o+=n
        cls,o=token(b,o);out+=cls
        value,o=text_token(b,o,change);out+=value
        extra=u16(b,o);out+=b[o:o+2+extra];o+=2+extra
        controls.append(raw+cls)
    assert not any(b[o:]),('dialog-tail',len(b)-o)
    return bytes(out),controls

def menu(b,change):
    version,offset=struct.unpack_from('<HH',b,0)
    out=bytearray(b[:4+offset]);o=4+offset;commands=[]
    def level():
        nonlocal o
        while True:
            if version==0:
                flags=u16(b,o);out.extend(b[o:o+2]);o+=2
                popup=bool(flags&0x10);last=bool(flags&0x80)
                if not popup:
                    commands.append(u16(b,o));out.extend(b[o:o+2]);o+=2
                value,o=text_token(b,o,change);out.extend(value)
                if popup: level()
            else:
                assert version==1
                o=align(o);pad(out)
                raw=b[o:o+14];out.extend(raw);o+=14
                command=u32(raw,8);flags=u16(raw,12);commands.append(command)
                value,o=text_token(b,o,change);out.extend(value)
                o=align(o);pad(out)
                if flags&1:
                    out.extend(b[o:o+4]);o+=4;level()
                last=bool(flags&0x80)
            if last:break
    level()
    assert not any(b[o:]),('menu-tail',len(b)-o)
    return bytes(out),commands

def version_info(b,change,change_key=None):
    def node(o):
        length,value_length,kind=struct.unpack_from('<HHH',b,o)
        end=o+length
        keydata,p=token(b,o+6);key=keydata[:-2].decode('utf-16le');p=align(p)
        n=value_length*(2 if kind else 1);value=b[p:p+n];p+=n
        if kind and value_length:
            text=value.decode('utf-16le').rstrip('\0');value=wide(change_key(key,text) if change_key else change(text));value_length=len(value)//2
        out=bytearray(b'\0'*6+keydata);pad(out);out+=value
        while align(p)<end:
            p=align(p)
            if not u16(b,p):break
            child,consumed=node(p);pad(out);out+=child;p+=consumed
        struct.pack_into('<HHH',out,0,len(out),value_length,kind)
        return bytes(out),length
    result,n=node(0);assert n<=len(b) and not any(b[n:]);return result

def build_tree(resources,rva):
    tree={}
    for path,data in resources.items():
        node=tree
        for key in path[:-1]:node=node.setdefault(key,{})
        node[path[-1]]=data
    out=bytearray()
    def reserve(n):
        pad(out);o=len(out);out.extend(b'\0'*n);return o
    def order(key):return (0,key) if isinstance(key,str) else (1,key)
    def write(node):
        keys=sorted(node,key=order);o=reserve(16+len(keys)*8)
        named=sum(isinstance(k,str) for k in keys)
        struct.pack_into('<HH',out,o+12,named,len(keys)-named)
        for i,k in enumerate(keys):
            if isinstance(k,str):
                encoded=k.encode('utf-16le');ko=reserve(2+len(encoded));out[ko:ko+2+len(encoded)]=word(len(encoded)//2)+encoded
                key=ko|0x80000000
            else:key=k
            value=node[k]
            if isinstance(value,dict):target=write(value)|0x80000000
            else:
                target=reserve(16);data=reserve(len(value));out[data:data+len(value)]=value
                struct.pack_into('<IIII',out,target,rva+data,len(value),0,0)
            struct.pack_into('<II',out,o+16+i*8,key,target)
        return o
    assert write(tree)==0
    return bytes(out)

class Editor:
    def __init__(self,pe):
        self.original=pe;self.b=bytearray(pe.b)
        self.header=pe.u32(0x3c);self.opt=self.header+24
        self.section_table=self.opt+pe.u16(self.header+20)
        self.count=len(pe.sections)
        self.file_align=pe.u32(self.opt+36);self.section_align=pe.u32(self.opt+32)
        self.next_rva=align(max(s['rva']+max(s['virtual_size'],s['size']) for s in pe.sections),self.section_align)
        # Changed images have no valid original signature. Remove its detached
        # certificate overlay as well as its directory, so Publisher details do
        # not retain an unrelated original signing identity.
        cert,size=pe.dirs[4]
        end=max(s['offset']+s['size'] for s in pe.sections if s['offset'])
        if cert>=end and cert+size==len(self.b) and not any(self.b[end:cert]):
            self.b=self.b[:end]
        self.directory(4,0,0)
    def section(self,name,data,characteristics,virtual_size=None,rva=None):
        rva=self.next_rva if rva is None else rva
        assert rva>=self.next_rva and rva%self.section_align==0
        header=self.section_table+self.count*40
        assert header+40<=self.original.u32(self.opt+60)
        assert not any(self.b[header:header+40])
        raw=align(len(self.b),self.file_align);size=align(len(data),self.file_align) if data else 0
        if size:self.b.extend(b'\0'*(raw+size-len(self.b)));self.b[raw:raw+len(data)]=data
        vs=virtual_size or len(data)
        self.b[header:header+40]=struct.pack('<8sIIIIIIHHI',name.encode().ljust(8,b'\0'),vs,rva,size,raw if size else 0,0,0,0,0,characteristics)
        self.count+=1;struct.pack_into('<H',self.b,self.header+6,self.count)
        self.next_rva=align(rva+max(vs,size),self.section_align)
        struct.pack_into('<I',self.b,self.opt+56,self.next_rva)
        if characteristics&0x20:
            struct.pack_into('<I',self.b,self.opt+4,u32(self.b,self.opt+4)+size)
        elif characteristics&0x40:
            struct.pack_into('<I',self.b,self.opt+8,u32(self.b,self.opt+8)+size)
        elif characteristics&0x80:
            struct.pack_into('<I',self.b,self.opt+12,u32(self.b,self.opt+12)+vs)
        # A changed image has no valid old PE checksum/certificate.
        struct.pack_into('<I',self.b,self.opt+64,0)
        self.directory(4,0,0)
        return rva
    def directory(self,index,rva,size):
        struct.pack_into('<II',self.b,self.opt+(112 if self.original.is64 else 96)+index*8,rva,size)
    def resources(self,items):
        original=self.original
        index=next(i for i,s in enumerate(original.sections) if s['rva']==original.dirs[2][0])
        section=original.sections[index];rva=section['rva'];data=build_tree(items,rva)
        last=index==len(original.sections)-1
        raw_end=section['offset']+section['size']
        cert,certsize=original.dirs[4]
        replace_tail=(len(self.b)==raw_end or (cert>=raw_end and cert+certsize==len(self.b) and not any(self.b[raw_end:cert])))
        if len(data)<=section['size'] or (last and replace_tail):
            rawsize=max(section['size'],align(len(data),self.file_align))
            if last and replace_tail:self.b=self.b[:section['offset']]+bytearray(rawsize)
            else:self.b[section['offset']:raw_end]=b'\0'*section['size']
            self.b[section['offset']:section['offset']+len(data)]=data
            header=self.section_table+index*40
            struct.pack_into('<I',self.b,header+8,len(data));struct.pack_into('<I',self.b,header+16,rawsize)
            if last:
                self.next_rva=align(rva+rawsize,self.section_align)
                struct.pack_into('<I',self.b,self.opt+56,self.next_rva)
            if rawsize>section['size']:
                struct.pack_into('<I',self.b,self.opt+8,u32(self.b,self.opt+8)+rawsize-section['size'])
            self.resource_layout='rebuilt existing section'
        else:
            rva=self.next_rva;data=build_tree(items,rva)
            self.section('.wrsrc',data,0x40000040);self.resource_layout='appended section; obsolete resource bytes cleared'
            self.b[section['offset']:raw_end]=b'\0'*section['size']
        self.directory(2,rva,len(data));self.directory(4,0,0)
        struct.pack_into('<I',self.b,self.opt+64,0)
    def save(self,path):
        Path(path).parent.mkdir(parents=True,exist_ok=True);Path(path).write_bytes(self.b)
