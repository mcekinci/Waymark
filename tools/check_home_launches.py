"""Exercise the production launch code against new inert executables, never real tools."""
import argparse,shutil,subprocess
from pathlib import Path
from launch_catalog import seal
def main():
 parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--bin',type=Path,required=True);parser.add_argument('--arch',choices=('X64','X86'),required=True);args=parser.parse_args();binary=args.bin.resolve();runner=prepare(binary,args.arch)
 stub=binary/'home-launch-fixture.exe'
 subprocess.run([str(runner),str(stub),'--prepare'],check=True,timeout=120)
 seal(runner.parents[3])
 subprocess.run([str(runner),str(stub)],check=True,timeout=120)
def prepare(binary,arch):
 binary=Path(binary).resolve();stage=binary/'LaunchFixture'
 if (stage/'fixture-only.txt').is_file():shutil.rmtree(stage) # left over from an aborted run; only our own marked fixture is removed
 stage.mkdir();(stage/'fixture-only.txt').write_bytes(b'inert tools only\n');target=stage/'Apps/Legacy'/arch;target.mkdir(parents=True);runner=target/'home-launch-tests.exe';shutil.copy2(binary/'home_launch-tests.exe',runner);return runner
if __name__=='__main__':main()
