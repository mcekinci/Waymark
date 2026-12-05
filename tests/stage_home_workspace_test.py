import os,subprocess,sys,tempfile
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from stage_home_workspace import included,launcher,utility_overlays
for path in ('Apps/Revo/x64/RevoUn.exe', 'Apps/Recovery/PhotoRec/testdisk_win.exe',
             'apps/support/bluescreenview/X64/BlueScreenView.exe', 'Apps/Support/HWMonitor/HWMonitor_x64.exe',
             'Apps/Support/ENRICHMENT.json'):
 assert not included(Path(path)), path
assert included(Path('Apps/Support/X64/WaymarkSupport.exe'))
assert included(Path('Apps/Support/HWMonitorNotes/report.txt'))
with tempfile.TemporaryDirectory(prefix='waymark-ui-stage-') as folder:
 root=Path(folder)
 try:utility_overlays(root,'X64')
 except ValueError:pass
 else:raise AssertionError('Missing utility must be rejected')
 for name in ('WaymarkSupport.exe','WaymarkWindowsRecovery.exe','WaymarkDiskImageClone.exe','WaymarkNetworkRescue.exe','WaymarkWdiag.exe'):(root/name).write_bytes(b'fixture')
 for arch in ('X64','X86'):
  result=utility_overlays(root,arch)
  assert len(result)==5 and f'Apps/Legacy/{arch}/WaymarkWdiag.exe' in result
  assert sum('/Support/' in path for path in result)==4
 if os.name=='nt':
  fixture=root/'launch-fixture.cmd'
  def selected(process,emulated,preview=False,processes=False):
   text=launcher(preview,arm64=True,processes=processes).replace('setlocal\n',
       f'setlocal\nset "PROCESSOR_ARCHITECTURE={process}"\nset "PROCESSOR_ARCHITEW6432={emulated}"\n',1)
   fixture.write_text('\n'.join(line.replace('start "" /D ','echo ',1) if line.startswith('start ') else line
                               for line in text.splitlines()),encoding='ascii')
   return subprocess.run(['cmd.exe','/d','/c',str(fixture)],capture_output=True,text=True)
  for process,emulated,name in (('AMD64','','Legacy\\X64'),('x86','AMD64','Legacy\\X64'),
                                ('x86','','Legacy\\X86'),('ARM64','','Waymark-ARM64.exe'),
                                ('x86','ARM64','Waymark-ARM64.exe'),('AMD64','ARM64','Waymark-ARM64.exe')):
   result=selected(process,emulated)
   assert result.returncode==0 and name in result.stdout,(process,emulated,result)
  assert selected('x86','ARM64',True).returncode==1
  for process,emulated,arch in (('AMD64','','X64'),('x86','AMD64','X64'),('x86','','X86')):
   result=selected(process,emulated,True,True)
   assert result.returncode==0 and f'Legacy\\{arch}\\Processes\\WaymarkProcesses-preview.exe' in result.stdout
  result=selected('AMD64','',False,True)
  assert result.returncode==0 and 'Legacy\\X64\\Processes\\WaymarkProcesses.exe' in result.stdout
  result=selected('AMD64','ARM64',True,True)
  assert result.returncode==0 and 'Legacy\\ARM64\\Processes\\WaymarkProcesses-preview.exe' in result.stdout
print('PASS: explicit owned utility routes and missing-input guard')
