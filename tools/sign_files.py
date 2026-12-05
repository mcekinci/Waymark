"""Sign Waymark's own binaries with Microsoft Trusted Signing, so Smart App Control lets them run.

Only files containing the selected publisher identity in their version resource are signed.
Configuration (environment):
  WAYMARK_SIGNING_METADATA  metadata.json for the Trusted Signing account:
                            {"Endpoint": "...", "CodeSigningAccountName": "...", "CertificateProfileName": "..."}
  WAYMARK_SIGNING_DLIB      Azure.CodeSigning.Dlib.dll (x64) from the Trusted Signing client tools
  WAYMARK_SIGNTOOL          optional signtool.exe; default: the newest Windows SDK x64 signtool
  WAYMARK_REQUIRE_SIGNING=1 fail instead of leaving files unsigned when signing is not configured
Sign-in uses the Azure credential chain (Azure CLI `az login`, or AZURE_CLIENT_ID / AZURE_TENANT_ID / AZURE_CLIENT_SECRET).
Usage: python tools/sign_files.py <file-or-folder>...   (folders: every owned .exe/.dll below them)
"""
import os,re,subprocess,sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from pe_binary import PE
def publisher():
 resources=Path(__file__).resolve().parents[1]/'resources'
 path=resources/'publisher_private.hpp'
 if os.environ.get('WAYMARK_PUBLIC_RELEASE')=='1' or not path.is_file():
  path=resources/'publisher_identity.hpp'
 match=re.search(r'^#define WAYMARK_PUBLISHER_TEXT L"([^"\\]+)"$',path.read_text(encoding='utf-8'),re.M)
 if not match:raise ValueError(f'Invalid publisher identity: {path.name}')
 return match[1]
TIMESTAMP='http://timestamp.acs.microsoft.com'
def owned(path):
 owner=publisher().encode('utf-16le')
 try:return any(r['path'][0]==16 and owner in r['data'] for r in PE(path).resources())
 except Exception:return False
def collect(items):
 files=[]
 for item in map(Path,items):
  candidates=[item] if item.is_file() else sorted(p for p in item.rglob('*') if p.is_file() and p.suffix.lower() in ('.exe','.dll'))
  files+=[p for p in candidates if owned(p)]
 return files
def signtool():
 if os.environ.get('WAYMARK_SIGNTOOL'):return Path(os.environ['WAYMARK_SIGNTOOL'])
 kits=Path(os.environ.get('ProgramFiles(x86)',r'C:\Program Files (x86)'))/'Windows Kits/10/bin'
 found=sorted(kits.glob('10.*/x64/signtool.exe'),key=lambda p:tuple(int(x) for x in p.parent.parent.name.split('.')))
 if not found:raise SystemExit('signtool.exe not found; install the Windows SDK or set WAYMARK_SIGNTOOL')
 return found[-1]
def configured():
 return bool(os.environ.get('WAYMARK_SIGNING_METADATA'))
def sign(items,log=None):
 """Signs and verifies the owned files among items. Returns the signed paths ([] when signing is not configured)."""
 files=collect(items)
 if not files:return []
 if not configured():
  if os.environ.get('WAYMARK_REQUIRE_SIGNING')=='1':raise SystemExit('Signing is required but WAYMARK_SIGNING_METADATA is not set')
  print(f'WARNING: signing not configured; {len(files)} owned files left unsigned (Smart App Control will block them)')
  return []
 metadata=Path(os.environ['WAYMARK_SIGNING_METADATA']);dlib=Path(os.environ.get('WAYMARK_SIGNING_DLIB',''))
 if not metadata.is_file() or not dlib.is_file():raise SystemExit('WAYMARK_SIGNING_METADATA and WAYMARK_SIGNING_DLIB must name existing files')
 tool=signtool();out=open(log,'a',encoding='utf-8') if log else None
 try:
  for start in range(0,len(files),20): # a few files per call keeps command lines short
   subprocess.run([str(tool),'sign','/v','/fd','SHA256','/tr',TIMESTAMP,'/td','SHA256','/dlib',str(dlib),'/dmdf',str(metadata),*map(str,files[start:start+20])],check=True,stdout=out,stderr=subprocess.STDOUT)
  for file in files:subprocess.run([str(tool),'verify','/pa','/q',str(file)],check=True,stdout=out,stderr=subprocess.STDOUT)
 finally:
  if out:out.close()
 print(f'signed and verified {len(files)} owned files')
 return files
if __name__=='__main__':
 if len(sys.argv)<2:raise SystemExit(__doc__)
 sign(sys.argv[1:])
