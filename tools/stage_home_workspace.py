"""Create a new functional workspace with complete relative tool paths; never launch repair tools."""
import argparse,hashlib,json,shutil,struct,subprocess,tempfile
from pathlib import Path
from pe_binary import PE
from vendor_payloads import retired_vendor_path
from stage_archive_engine import stage as stage_archive_engines

def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def included(relative):
 return not retired_vendor_path(relative)

def launcher(preview,startup=False,arm64=False,processes=False,arm64_entry=False):
 target=('WaymarkProcesses-preview.exe' if preview else 'WaymarkProcesses.exe') if processes else 'WaymarkStartup-preview.exe' if startup else 'WaymarkHome-preview.exe' if preview else 'WaymarkHome.exe'
 arguments=' --preview' if preview and not startup and not processes else ''
 lines=['@echo off','setlocal',
        'if /i "%PROCESSOR_ARCHITEW6432%"=="ARM64" goto ARM64',
        'if /i "%PROCESSOR_ARCHITECTURE%"=="ARM64" goto ARM64',
        'if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" goto X64',
        'if /i "%PROCESSOR_ARCHITEW6432%"=="AMD64" goto X64',
        'if /i "%PROCESSOR_ARCHITECTURE%"=="x86" goto X86',
        'echo No matching Waymark build is available for this Windows architecture.',
        'exit /b 1']
 architectures=('X64','X86','ARM64') if arm64_entry or (processes and arm64) else ('X64','X86')
 for arch in architectures:
  path=f'%~dp0Runtime\\Apps\\Legacy\\{arch}'
  if processes:path+='\\Processes'
  lines.extend([f':{arch}',f'start "" /D "{path}" "{path}\\{target}"{arguments}','exit /b'])
 if 'ARM64' in architectures:return '\n'.join(lines+[''])
 lines.append(':ARM64')
 if arm64 and not preview:
  lines.extend(['start "" /D "%~dp0Runtime" "%~dp0Runtime\\Waymark-ARM64.exe"','exit /b'])
 else:
  lines.extend(['echo This entry is unavailable on ARM64.','exit /b 1'])
 return '\n'.join(lines+[''])

def utility_overlays(binary,arch):
 targets={f'Apps/Support/{arch}/{name}':binary/name for name in ('WaymarkSupport.exe','WaymarkWindowsRecovery.exe','WaymarkDiskImageClone.exe','WaymarkNetworkRescue.exe')}
 targets[f'Apps/Legacy/{arch}/WaymarkWdiag.exe']=binary/'WaymarkWdiag.exe'
 for relative,source in targets.items():
  if not source.is_file():raise ValueError(f'Missing owned utility {arch}/{source.name}')
 return targets

def checked_image(path,machine,level=b'asInvoker'):
 data=path.read_bytes()
 if len(data)<64 or data[:2]!=b'MZ':
  raise ValueError(f'Invalid executable: {path.name}')
 offset=struct.unpack_from('<I',data,60)[0]
 if offset>len(data)-6 or data[offset:offset+4]!=b'PE\0\0' or struct.unpack_from('<H',data,offset+4)[0]!=machine:
  raise ValueError(f'Wrong executable architecture: {path.name}')
 pe=PE(path)
 if not any(r['path'][0]==24 and level in r['data'] for r in pe.resources()):
  raise ValueError(f'Wrong elevation manifest: {path.name}')
 return data

def startup_overlays(prototype):
 root=Path(prototype).resolve()
 checks=json.loads((root/'integration/startup-service-checkpoint.json').read_text(encoding='utf-8'))['checks']
 workers={}
 for build,suffix,machine in (('amd64','x64',0x8664),('x86','x86',0x014c)):
  directory=root/'process-ui'/f'build-{build}'
  path=directory/f'WaymarkProcessEnv-{suffix}.exe'
  record=json.loads((directory/'environment-worker-build.json').read_text(encoding='utf-8'))
  digest=hashlib.sha256(checked_image(path,machine)).digest()
  if digest.hex()!=record['sha256'] or path.stat().st_size!=record['bytes']:
   raise ValueError(f'Worker bytes differ from build evidence: {path.name}')
  workers[path]=digest
 overlays={}
 for arch,build,machine in (('X64','amd64',0x8664),('X86','x86',0x014c)):
  directory=root/'integration'/f'build-{build}'
  expected={key.replace('\\','/'):value for key,value in checks[build]['executables'].items()}
  for artifact,target in (('WaymarkStartup-dev.exe','startup-manager.exe'),('WaymarkStartup-preview.exe','WaymarkStartup-preview.exe')):
   source=directory/artifact
   data=checked_image(source,machine)
   if hashlib.sha256(data).hexdigest()!=expected.get(source.relative_to(root).as_posix()):
    raise ValueError(f'Startup binary differs from integration evidence: {arch}/{artifact}')
   if any(digest not in data for digest in workers.values()):
    raise ValueError(f'Startup binary does not pin both staged workers: {arch}/{artifact}')
   overlays[f'Apps/Legacy/{arch}/{target}']=source
  for worker in workers:
   overlays[f'Apps/Legacy/{arch}/{worker.name}']=worker
 return overlays

def startup_build_overlays(package):
 return verified_app_overlays(package,{'WaymarkStartup-dev.exe':'startup-manager.exe',
                                      'WaymarkStartup-preview.exe':'WaymarkStartup-preview.exe'})

def processes_build_overlays(package):
 return verified_app_overlays(package,{name:name for name in (
     'WaymarkProcesses.exe','WaymarkProcesses-preview.exe')},'/Processes',allow_arm64=True)

def verified_app_overlays(package,applications,subdirectory='',allow_arm64=False):
 root=Path(package).resolve()
 records=json.loads((root/'BUILD-VERIFY.json').read_text(encoding='utf-8'))['files']
 architectures={'X64':0x8664,'X86':0x014c}
 workers={f'WaymarkProcessEnv-{arch.lower()}.exe':machine for arch,machine in architectures.items()}
 if allow_arm64 and any(name.startswith('ARM64/') for name in records):
  architectures['ARM64']=0xaa64
 expected={f'{arch}/{name}' for arch in architectures for name in applications.keys()|workers.keys()}
 if set(records)!=expected:
  raise ValueError('Build evidence must cover both applications and both workers per architecture')
 overlays={}
 digests={}
 worker_hashes={}
 def add(arch,name,target,machine):
  relative=f'{arch}/{name}'
  path=root/relative
  data=checked_image(path,machine)
  record=records[relative]
  digest=hashlib.sha256(data).digest()
  if len(data)!=record['bytes'] or digest.hex()!=record['sha256']:
   raise ValueError(f'Build file differs from verified evidence: {relative}')
  route=f'Apps/Legacy/{arch}{subdirectory}/{target}'
  overlays[route]=path
  digests[route]=digest.hex()
  return data,digest
 for arch,machine in architectures.items():
  pins=[]
  for name,worker_machine in workers.items():
   _,digest=add(arch,name,name,worker_machine)
   if worker_hashes.setdefault(name,digest)!=digest:
    raise ValueError(f'Worker differs between architecture folders: {name}')
   pins.append(digest)
  for name,target in applications.items():
   data,_=add(arch,name,target,machine)
   if any(pin not in data for pin in pins):
    raise ValueError(f'Application does not pin both workers: {arch}/{name}')
 return overlays,digests

def clone_overlays(hotfix):
 root=Path(hotfix).resolve()
 evidence=json.loads((root/'BUILD-INFO.json').read_text(encoding='utf-8'))
 records={record['path']:record for record in evidence['files']}
 overlays={}
 for arch,machine in (('X64',0x8664),('X86',0x014c)):
  relative=f'{arch}/WaymarkImage.exe'
  path=root/relative
  image=checked_image(path,machine,b'requireAdministrator')
  record=records.get(relative,{})
  if len(image)!=record.get('bytes') or hashlib.sha256(image).hexdigest()!=record.get('sha256'):
   raise ValueError(f'Clone binary differs from hotfix evidence: {arch}')
  overlays[f'Apps/Support/{arch}/WaymarkDiskImageClone.exe']=path
 return overlays

def arm64_overlays(payload):
 root=Path(payload).resolve()
 evidence=json.loads((root/'BUILD-VERIFY.json').read_text(encoding='utf-8'))
 owned={f'Apps/Files/ARM64/{name}':f'Apps/Files/ARM64/{name}' for name in ('WaymarkFileManager.exe','WaymarkToolkit.exe')}
 owned.update({f'Apps/Support/ARM64/{name}':f'Apps/Support/ARM64/{name}' for name in (
  'WaymarkNetworkRescue.exe','WaymarkDiskImageClone.exe','WaymarkWindowsRecovery.exe')})
 owned.update({'Waymark.exe':'Waymark-ARM64.exe','WaymarkPE.exe':'WaymarkPE-ARM64.exe'})
 dashboard={
  'Apps/Legacy/ARM64/WaymarkHome.exe':b'requireAdministrator',
  'Apps/Legacy/ARM64/WaymarkHome-preview.exe':b'asInvoker',
  'Apps/Workspace/ARM64/WaymarkJob.exe':b'asInvoker',
  'Apps/Support/ARM64/WaymarkSupport.exe':b'requireAdministrator',
 }
 utilities={
  'Apps/Legacy/ARM64/startup-manager.exe':b'asInvoker',
  'Apps/Legacy/ARM64/WaymarkStartup-preview.exe':b'asInvoker',
  'Apps/Support/ARM64/WaymarkTempCleaner.exe':b'requireAdministrator',
  'Apps/Support/ARM64/WaymarkFixes.exe':b'requireAdministrator',
 }
 records=evidence.get('files',{})
 for group in (dashboard,utilities):
  if any(path in records for path in group):
   owned.update({path:path for path in group})
 if evidence.get('architecture')!='ARM64' or set(evidence.get('files',{}))!=set(owned):
  raise ValueError('Expected a complete native Waymark ARM64 payload')
 overlays={}
 for relative,target in owned.items():
  path=root/relative
  data=checked_image(path,0xaa64,(dashboard|utilities).get(relative,b'asInvoker' if relative=='WaymarkPE.exe' else b'requireAdministrator'))
  record=evidence['files'][relative]
  if len(data)!=record['bytes'] or hashlib.sha256(data).hexdigest()!=record['sha256']:
   raise ValueError(f'ARM64 file differs from build evidence: {relative}')
  overlays[target]=path
 return overlays

def stage(base,native,files,out,utilities=None,startup=None,clone=None,arm64=None,startup_build=None,processes_build=None):
 base,out=Path(base).resolve(),Path(out).resolve()
 if out.exists() or out.is_relative_to(base):
  raise ValueError('Choose a new output directory outside the preserved baseline')
 with tempfile.TemporaryDirectory(prefix='.waymark-stage-',dir=out.parent) as folder:
  staged=Path(folder)/'workspace'
  report=_stage(base,native,files,staged,utilities,startup,clone,arm64,startup_build,processes_build)
  staged.rename(out)
 print(f"PASS: working workspace {out}; {report['unchanged_baseline_files']} baseline files verified unchanged; {len(report['overlays'])} owned files overlaid")
 return report

def _stage(base,native,files,out,utilities,startup,clone,arm64,startup_build,processes_build):
 base,files,out=map(lambda path:Path(path).resolve(),(base,files,out))
 if not (base/'Apps/Legacy/X64/Waymark.exe').is_file():raise ValueError('Complete preserved baseline required')
 for arch,binary in native.items():
  for name in ('WaymarkHome.exe','WaymarkHome-preview.exe','files-home.exe'):
   if not (binary/name).is_file():raise ValueError(f'Missing component {arch}/{name}')
  for name in ('WaymarkFileManager.exe','WaymarkToolkit.exe'):
   if not (files/arch/name).is_file():raise ValueError(f'Missing current WayFile {arch}/{name}')
 utility_targets={arch:utility_overlays(Path(utilities).resolve()/arch,arch) for arch in native} if utilities else {}
 if startup and startup_build:
  raise ValueError('Supply one Startup input')
 startup_targets,startup_pins=startup_build_overlays(startup_build) if startup_build else (startup_overlays(startup) if startup else {},{})
 processes_targets,processes_pins=processes_build_overlays(processes_build) if processes_build else ({},{})
 clone_targets=clone_overlays(clone) if clone else {}
 arm_targets=arm64_overlays(arm64) if arm64 else {}
 arm_home='Apps/Legacy/ARM64/WaymarkHome.exe' in arm_targets
 if arm_home and not any(name.startswith('Apps/Legacy/ARM64/Processes/') for name in processes_targets):
  raise ValueError('ARM64 Home requires the native Processes payload')
 out.mkdir();runtime=out/'Runtime'
 def ignore(folder,names):return [name for name in names if not included((Path(folder)/name).relative_to(base))]
 shutil.copytree(base,runtime,ignore=ignore)
 overlays={}
 for arch,binary in native.items():
  targets={f'Apps/Legacy/{arch}/WaymarkHome.exe':binary/'WaymarkHome.exe',f'Apps/Legacy/{arch}/WaymarkHome-preview.exe':binary/'WaymarkHome-preview.exe',f'Apps/Files/{arch}/Waymark.exe':binary/'files-home.exe'}
  targets.update({f'Apps/Files/{arch}/{name}':files/arch/name for name in ('WaymarkFileManager.exe','WaymarkToolkit.exe')})
  targets.update(utility_targets.get(arch,{}))
  targets.update({name:path for name,path in (startup_targets|processes_targets).items() if name.startswith(f'Apps/Legacy/{arch}/')})
  targets.update({name:path for name,path in clone_targets.items() if name.startswith(f'Apps/Support/{arch}/')})
  for relative,source in targets.items():
   destination=runtime/relative
   destination.parent.mkdir(parents=True,exist_ok=True)
   shutil.copy2(source,destination)
   overlays[relative]=sha(source)
  production,preview=PE(binary/'WaymarkHome.exe'),PE(binary/'WaymarkHome-preview.exe')
  processes_route='Processes\\WaymarkProcesses.exe'.encode('utf-16le')
  if (processes_route in production.b)!=bool(processes_build):
   raise ValueError(f'{arch} Home and the Processes payload must be staged together')
  code=lambda pe:[pe.b[s['offset']:s['offset']+s['size']] for s in pe.sections if s['name']=='.text']
  if code(production)!=code(preview):raise ValueError('Production and preview code differ')
  for pe,level in ((production,b'requireAdministrator'),(preview,b'asInvoker')):
   if not any(r['path'][0]==24 and level in r['data'] for r in pe.resources()):raise ValueError('Wrong elevation manifest')
  home_tests=next((binary/name for name in ('home-model-tests.exe','home_model-tests.exe') if (binary/name).is_file()),None)
  if home_tests is None:raise ValueError(f'Missing Home route fixture: {arch}')
  subprocess.run([str(home_tests),str(runtime/'Apps/Legacy'/arch)],check=True)
 arm_processes={name:path for name,path in processes_targets.items() if name.startswith('Apps/Legacy/ARM64/')}
 for relative,source in (arm_targets|arm_processes).items():
  path=runtime/relative
  path.parent.mkdir(parents=True,exist_ok=True)
  shutil.copy2(source,path)
  overlays[relative]=sha(source)
 archive_evidence=stage_archive_engines(runtime,architectures=tuple(native)+(('ARM64',) if arm_targets else ()))
 for entry in archive_evidence:
  path=runtime/entry['path']
  archive_pin=entry['engine_sha256'].encode('utf-16le')
  for name in ('WaymarkFileManager.exe','WaymarkToolkit.exe'):
   if archive_pin not in (path.parent/name).read_bytes():
    raise ValueError(f'{path.parent.name}/{name} does not pin the staged archive engine')
  for file in path.iterdir():
   overlays[file.relative_to(runtime).as_posix()]=sha(file)
 unchanged=0
 for source in base.rglob('*'):
  if not source.is_file():continue
  relative=source.relative_to(base)
  if included(relative) and relative.as_posix() not in overlays:
   if sha(source)!=sha(runtime/relative):raise ValueError(f'Baseline file changed: {relative}')
   unchanged+=1
 for relative,digest in overlays.items():
  if sha(runtime/relative)!=digest:raise ValueError(f'Overlay verification failed: {relative}')
 for relative,digest in (startup_pins|processes_pins).items():
  if overlays.get(relative)!=digest:raise ValueError(f'Staged build differs from verified evidence: {relative}')
 (out/'Open Waymark.cmd').write_text(launcher(False,arm64=bool(arm_targets),arm64_entry=arm_home),encoding='utf-8')
 (out/'Open interface preview.cmd').write_text(launcher(True,arm64_entry=arm_home),encoding='utf-8')
 if startup_targets:
  arm_startup='Apps/Legacy/ARM64/WaymarkStartup-preview.exe' in arm_targets
  (out/'Open Startup Manager preview.cmd').write_text(launcher(True,startup=True,arm64_entry=arm_startup),encoding='utf-8')
 startup_note=('\nStartup Manager on the dashboard opens the native development build. '
               'Open Startup Manager preview.cmd uses synthetic entries and requires no administrator access.\n') if startup_targets else ''
 if processes_targets:
  (out/'Open Processes.cmd').write_text(launcher(False,arm64=bool(arm_processes),processes=True),encoding='utf-8')
  (out/'Open Processes preview.cmd').write_text(launcher(True,arm64=bool(arm_processes),processes=True),encoding='utf-8')
  startup_note+='\nTools > Processes opens the native development build on x64 or x86. Open Processes.cmd also provides direct access. Open Processes preview.cmd uses synthetic entries. The legacy analyzer is available in All tools.\n'
  if arm_processes:
   startup_note+='Open Processes.cmd and its preview select the native ARM64 build on ARM64. Environment and working directory are unavailable for native ARM64 processes. ARM64 runtime testing is pending.\n'
 if clone_targets:
  startup_note+='\nSupport Tools includes the updated WayDisk build. Its disk checks were tested with simulated devices.\n'
 if arm_targets:
  startup_note+=('\nOn ARM64, Open Waymark.cmd opens the native dashboard. Tools without an ARM64 build show as unavailable.\n' if arm_home else '\nOn ARM64, Open Waymark.cmd opens the native Toolkit.\n')
  startup_note+='ARM64 builds are experimental. Hardware and boot testing are pending. The ARM64 Recovery Hub is Runtime\\WaymarkPE-ARM64.exe and its tools require a booted Windows PE session.\n'
 (out/'README.txt').write_text('Waymark working workspace\n\nOpen Waymark.cmd opens the functional app with all required tool folders. Windows will request administrator access for the production workspace, as before. The app itself does not start repairs automatically.\n\nOpen interface preview.cmd is only for inspecting the interface: its title and subtitle say that tools are disabled. It does not request elevation.\n'+startup_note+'\nKeep the Runtime folder together. Missing legacy packages and unconfigured Waymark PE functionality remain unavailable. This is a development workspace, not an installer or a new full-suite release.\n',encoding='utf-8')
 report={'status':'PASS','baseline':str(base),'native':{arch:str(path) for arch,path in native.items()},'current_files':str(files),'current_utilities':str(Path(utilities).resolve()) if utilities else None,'unchanged_baseline_files':unchanged,'overlays':overlays,'archive_engine':archive_evidence,'runtime_files':sum(p.is_file() for p in runtime.rglob('*')),'production_code_matches_preview':True,'route_files_checked':['X64','X86'],'tools_launched':False,'production_entry':'Open Waymark.cmd','interface_only_entry':'Open interface preview.cmd'}
 if startup_targets:
  report['native_startup_routes']=sorted(startup_targets)
  report['startup_preview_entry']='Open Startup Manager preview.cmd'
 if startup_build:
  report['startup_build']=str(Path(startup_build).resolve())
 if processes_build:
  report['processes_build']=str(Path(processes_build).resolve())
  report['native_processes_routes']=sorted(processes_targets)
  report['processes_preview_entry']='Open Processes preview.cmd'
 if clone_targets:
  report['clone_hotfix_routes']=sorted(clone_targets)
 if arm_targets:
  report['arm64_routes']=sorted(arm_targets)
  report['arm64_archive_engine']=[entry for entry in archive_evidence if entry['architecture']=='ARM64']
 (out/'WORKSPACE-VERIFY.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
 return report

def main():
 parser=argparse.ArgumentParser(description=__doc__)
 for name in ('baseline','native-x64','native-x86','files','out'):parser.add_argument('--'+name,type=Path,required=True)
 parser.add_argument('--utilities',type=Path)
 startup_input=parser.add_mutually_exclusive_group()
 startup_input.add_argument('--startup-prototype',type=Path)
 startup_input.add_argument('--startup-build',type=Path)
 parser.add_argument('--processes-build',type=Path)
 parser.add_argument('--clone-hotfix',type=Path)
 parser.add_argument('--arm64-payload',type=Path)
 args=parser.parse_args();stage(args.baseline,{'X64':args.native_x64.resolve(),'X86':args.native_x86.resolve()},args.files,args.out,args.utilities,args.startup_prototype,args.clone_hotfix,args.arm64_payload,args.startup_build,args.processes_build)
if __name__=='__main__':main()
