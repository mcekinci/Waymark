"""Build independent native payload cabinets."""
import concurrent.futures,hashlib,json,os,subprocess,sys
from pathlib import Path
from release.public_drivers import public_release
from vendor_payloads import retired_vendor_path
HERE=Path(__file__).resolve().parents[1]
RUNTIME=Path(os.environ.get('WAYMARK_RUNTIME_STAGE',str(HERE/'build/FastRuntime')));OUT=Path(os.environ.get('WAYMARK_PACKED_STAGE',str(HERE/'build/FastPacked')))
assert OUT.parent.resolve()==(HERE/'build').resolve(), 'Packed stage must be directly under build' 
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def group(path, *, public_notices=False):
 if path.startswith('Apps/Files/') or (public_notices and path in ('LICENSE','THIRD-PARTY-NOTICES.txt')):return 0
 if path.startswith('Drivers/'):return 2
 if path.startswith('Apps/Legacy/') and Path(path).name in ('WaymarkHome.exe','Waymark-Help.html'):return 3
 return 1
def arch(path):
 parts=path.lower().split('/')
 if path.lower() in ('waymark-arm64.exe','waymarkpe-arm64.exe'):return 3
 if 'arm64' in parts:return 3
 if 'x64' in parts or path.lower().endswith('_x64.exe') or '/ofgb/' in path.lower():return 2
 if 'x86' in parts or path.lower().endswith('_x32.exe'):return 1
 return 0
def cabinet(label,files):
 folder=OUT/label;folder.mkdir(parents=True,exist_ok=True)
 cab=folder/'payload.cab'
 layout=folder/'cabinet-layout.txt';layout_version='architecture-folders-v1'
 if '--reuse-cabs' in sys.argv or ('--incremental' in sys.argv and cab.is_file() and (folder/'inputs.json').is_file()):
  frozen=json.loads((folder/'inputs.json').read_text())
  matches=layout.is_file() and layout.read_text()==layout_version and frozen=={p.relative_to(RUNTIME).as_posix():sha(p) for p in files}
  if '--reuse-cabs' in sys.argv:assert matches,label
  if matches:
   assert cab.is_file();return cab
 lines=['.OPTION EXPLICIT','.Set CabinetNameTemplate=payload.cab',f'.Set DiskDirectoryTemplate={folder}','.Set Cabinet=ON','.Set Compress=ON','.Set CompressionType=LZX','.Set CompressionMemory=21','.Set MaxDiskSize=0','.Set MaxCabinetSize=0','.Set FolderSizeThreshold=1000000000']
 # CAB folders are independent LZX streams. Do not force decompression of a
 # skipped architecture to reach later shared/native files in the same stream.
 ordered=sorted(files,key=lambda p:(arch(p.relative_to(RUNTIME).as_posix()),p.relative_to(RUNTIME).as_posix()))
 previous=None
 for p in ordered:
  current=arch(p.relative_to(RUNTIME).as_posix())
  if previous is not None and current!=previous:lines.append('.New Folder')
  lines.append(f'"{p}" "{str(p.relative_to(RUNTIME))}"');previous=current
 ddf=folder/'payload.ddf';ddf.write_text('\n'.join(lines),encoding='ascii')
 with (folder/'makecab.log').open('w') as log:subprocess.run(['makecab.exe','/F',str(ddf)],cwd=folder,stdout=log,stderr=subprocess.STDOUT,check=True)
 (folder/'inputs.json').write_text(json.dumps({p.relative_to(RUNTIME).as_posix():sha(p) for p in files},indent=2))
 layout.write_text(layout_version)
 return cab
def header(path,records,cabs,titles):
 identity=hashlib.sha256(''.join(sha(p) for p in cabs).encode()).hexdigest()[:24]
 rows=[f'static const wchar_t payloadIdentity[]=L"{identity}";','static const PayloadCab payloadCabs[]={']
 rows +=[f'{{{200+i},L"{title}"}},' for i,title in enumerate(titles)]
 rows+=['};','static const PayloadFile payloadFiles[]={']
 for r in records:
  name=r['path'].replace('/',chr(92)).replace(chr(92),chr(92)*2)
  rows.append(f'{{L"{name}",L"{r["sha256"]}",{r["bytes"]}ULL,{r["group"]},{r["arch"]}}},')
 rows.append('};');path.write_text('\n'.join(rows));return identity
def main():
 public=public_release()
 OUT.mkdir(exist_ok=True)
 files=sorted(p for p in RUNTIME.rglob('*') if p.is_file() and not retired_vendor_path(p.relative_to(RUNTIME)) and p.name not in ['Waymark.session','Waymark-self-test.txt'])
 records=[{'path':p.relative_to(RUNTIME).as_posix(),'sha256':sha(p),'bytes':p.stat().st_size,'group':group(p.relative_to(RUNTIME).as_posix(),public_notices=public),'arch':arch(p.relative_to(RUNTIME).as_posix())} for p in files]
 names=['files','core','network','home']
 sets=[[p for p,r in zip(files,records) if r['group']==i] for i in range(len(names))]
 # Only the full suite contains the adjacent Waymark Home launcher.
 files_only=[p for p in sets[0] if p.name.lower()!='waymark.exe']
 with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
  jobs=[pool.submit(cabinet,f'group-{i}',part) for i,part in enumerate(sets)]
  files_job=pool.submit(cabinet,'files',files_only)
  cabs=[job.result() for job in jobs]
  files_cab=files_job.result()
 identity=header(OUT/'fast_payload.hpp',records,cabs,['File Manager','core tools','network drivers','Waymark Home'])
 files_rows=[r for r in records if r['group']==0 and Path(r['path']).name.lower()!='waymark.exe']
 header(OUT/'files_payload.hpp',files_rows,[files_cab],['File Manager'])
 (OUT/'files-manifest.json').write_text(json.dumps(files_rows,indent=2))
 (OUT/'payload-manifest.json').write_text(json.dumps(records,indent=2))
 payloads=[('payload',cabs),('files-payload',[files_cab])]
 for name,parts in payloads:
  (OUT/(name+'.rc')).write_text('#include <windows.h>\n'+''.join(f'{200+i} RCDATA "{cab.as_posix()}"\n' for i,cab in enumerate(parts)))
 (OUT/'files_bridge.cpp').write_text('#define COMPACT_BRIDGE L"--files"\n#include "../../src/compact_bootstrap.cpp"\n')
 cmd=r'''@echo off
setlocal
cd /d "%~dp0\..\.."
call tools\release\build-identity.cmd
call tools\vcvars.cmd x86 >nul
if errorlevel 1 exit /b 1
rc /nologo /fo build\FastPacked\payload.res build\FastPacked\payload.rc
if errorlevel 1 exit /b 1
rc /nologo /fo build\FastPacked\files-payload.res build\FastPacked\files-payload.rc
if errorlevel 1 exit /b 1
rc /nologo /I resources %WAYMARK_IDENTITY_RC% /fo build\FastPacked\root.res resources\root.rc
if errorlevel 1 exit /b 1
rc /nologo /I resources %WAYMARK_IDENTITY_RC% /D WAYMARK_FILES_STARTER /D WAYMARK_APP_ICON=\"icons/files.ico\" /fo build\FastPacked\files.res resources\root.rc
if errorlevel 1 exit /b 1
rc /nologo /I resources %WAYMARK_IDENTITY_RC% /D WAYMARK_PE_STARTER /D WAYMARK_APP_ICON=\"icons/winpe.ico\" /fo build\FastPacked\pe.res resources\root.rc
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /W4 /wd4191 %WAYMARK_IDENTITY_CL% /I build\FastPacked /Fo"build\FastPacked\bootstrap.obj" /Fe"build\FastPacked\Waymark.exe" src\fast_bootstrap.cpp build\FastPacked\root.res build\FastPacked\payload.res /link /subsystem:windows /manifest:no /dynamicbase /nxcompat
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /W4 /wd4191 /DCOMPACT_TEST %WAYMARK_IDENTITY_CL% /I build\FastPacked /Fo"build\FastPacked\extract-test.obj" /Fe"build\FastPacked\extract-test.exe" src\fast_bootstrap.cpp build\FastPacked\payload.res /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /W4 /DFAST_FILES %WAYMARK_IDENTITY_CL% /I build\FastPacked /Fo"build\FastPacked\files.obj" /Fe"build\FastPacked\File Manager.exe" src\fast_bootstrap.cpp build\FastPacked\files.res build\FastPacked\files-payload.res /link /subsystem:windows /manifest:no
if errorlevel 1 exit /b 1
rc /nologo /I resources %WAYMARK_IDENTITY_RC% /D WAYMARK_APP_ICON=\"icons/files.ico\" /fo build\FastPacked\companion.res resources\root.rc
if errorlevel 1 exit /b 1
link /nologo build\FastPacked\files.obj build\FastPacked\companion.res build\FastPacked\files-payload.res /subsystem:windows /manifest:no /out:"build\FastPacked\Suite Files.exe"
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /W4 /wd4191 /DCOMPACT_TEST /DFAST_FILES %WAYMARK_IDENTITY_CL% /I build\FastPacked /Fo"build\FastPacked\files-test.obj" /Fe"build\FastPacked\files-extract-test.exe" src\fast_bootstrap.cpp build\FastPacked\files-payload.res /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
if errorlevel 1 exit /b 1
:build-pe
call tools\vcvars.cmd amd64 >nul
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /W4 /wd4191 /DCOMPACT_EXTERNAL_PAYLOAD %WAYMARK_IDENTITY_CL% /I build\FastPacked /Fo"build\FastPacked\pe.obj" /Fe"build\FastPacked\Waymark-PE-x64.exe" src\fast_bootstrap.cpp build\FastPacked\pe.res /link /subsystem:windows /manifest:no /dynamicbase /nxcompat
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /W4 /wd4191 /DCOMPACT_EXTERNAL_PAYLOAD /DCOMPACT_TEST %WAYMARK_IDENTITY_CL% /I build\FastPacked /Fo"build\FastPacked\pe-test.obj" /Fe"build\FastPacked\pe-extract-test.exe" src\fast_bootstrap.cpp /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
exit /b %errorlevel%
'''
 if '--main-only' in sys.argv:
  cmd=cmd.split('\n:build-pe\n', 1)[0]+'\nexit /b 0\n'
 cmd=cmd.replace(r'build\FastPacked', 'build'+chr(92)+OUT.name)
 (OUT/'build.cmd').write_text(cmd);subprocess.run(['cmd.exe','/d','/c',str(OUT/'build.cmd')],cwd=HERE,check=True)
 from launch_catalog import seal_bootstrap
 seal_bootstrap(OUT/'Waymark.exe')
 report={'runtime_files':len(records),'bytes':sum(r['bytes'] for r in records),'identity':identity}
 report['groups']=[{'name':n,'files':len(part),'bytes':sum(p.stat().st_size for p in part),'cabinet_bytes':cab.stat().st_size} for n,part,cab in zip(names,sets,cabs)]
 (OUT/'build-report.json').write_text(json.dumps(report,indent=2));print(json.dumps(report,indent=2))
if __name__=='__main__':main()
