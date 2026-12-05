"""Generic PE parsing, resource editing and layout validation."""
import struct

from reconstruction.inspect_pe import PE
from reconstruction.resources import Editor, align, u16, u32

def imports(pe):
 result={};descriptors=[]
 if not pe.dirs[1][0]:return result,descriptors
 offset=pe.offset(pe.dirs[1][0]);width=8 if pe.is64 else 4
 for i in range(200):
  raw=pe.b[offset+20*i:offset+20*i+20];row=struct.unpack('<IIIII',raw)
  if not any(row):break
  descriptors.append(raw);at=pe.offset(row[0] or row[4]);j=0
  while True:
   value=int.from_bytes(pe.b[at+j*width:at+(j+1)*width],'little')
   if not value:break
   if not value>>(width*8-1):result[pe.cstr(value+2)]=row[4]+j*width
   j+=1
 return result,descriptors

def relocations(pe):
 rva,size=pe.dirs[5]
 if not rva:return []
 at=pe.offset(rva);end=at+size;result=[]
 while at+8<=end:
  page,length=struct.unpack_from('<II',pe.b,at)
  if not page and not length:break
  assert length>=8 and length%2==0 and at+length<=end
  for offset in range(at+8,at+length,2):
   item=u16(pe.b,offset);kind=item>>12
   if kind:result.append((page+(item&4095),kind))
  at+=length
 return result

def finish_relocations(editor,extra):
 pe=editor.original
 # Preserve fixed-base images. A partial table would imply nonexistent ASLR.
 if not pe.dirs[5][0]:return
 groups={}
 for rva,kind in sorted(set(relocations(pe)+extra)):groups.setdefault(rva&~4095,[]).append((kind<<12)|(rva&4095))
 data=bytearray()
 for page,items in sorted(groups.items()):
  if len(items)%2:items.append(0)
  data+=struct.pack('<II',page,8+2*len(items))+struct.pack('<'+'H'*len(items),*items)
 rva=editor.section('.wreloc',data,0x42000040);editor.directory(5,rva,len(data))

def ensure_bootstrap_imports(editor):
 names,descriptors=imports(editor.original);needed=[n for n in ['GetProcAddress','GetModuleHandleW'] if n not in names]
 if not needed:return names
 width=8 if editor.original.is64 else 4;rva=editor.next_rva;data=bytearray(20*(len(descriptors)+2))
 for i,raw in enumerate(descriptors):data[i*20:i*20+20]=raw
 def append(value,alignment=1):
  while len(data)%alignment:data.append(0)
  at=len(data);data.extend(value);return rva+at
 dll=append(b'KERNEL32.dll\0');hints=[append(b'\0\0'+n.encode()+b'\0',2) for n in needed]
 table=b''.join(v.to_bytes(width,'little') for v in hints)+b'\0'*width;lookup=append(table,width);iat=append(table,width)
 struct.pack_into('<IIIII',data,20*len(descriptors),lookup,0,0,dll,iat)
 editor.section('.wapi',data,0xc0000040);editor.directory(1,rva,20*(len(descriptors)+2));editor.directory(11,0,0)
 names.update({n:iat+i*width for i,n in enumerate(needed)});return names

def validate_layout(pe):
 opt=pe.u32(60)+24;sa=u32(pe.b,opt+32);fa=u32(pe.b,opt+36)
 for i,s in enumerate(pe.sections):
  assert s['rva']%sa==0
  if s['size']:assert s['offset']%fa==0 and s['size']%fa==0 and s['offset']+s['size']<=len(pe.b)
  if i:
   previous=pe.sections[i-1];assert s['rva']==align(previous['rva']+max(previous['size'],previous['virtual_size']),sa),(pe.path,previous,s)
 last=pe.sections[-1];assert u32(pe.b,opt+56)==align(last['rva']+max(last['size'],last['virtual_size']),sa)
 assert pe.offset(u32(pe.b,opt+16))<len(pe.b)
