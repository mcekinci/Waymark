"""Run isolated copies of WayFile with the asInvoker test manifest."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import subprocess
from release_env import suite, work

here = Path(__file__).resolve().parent
manifest = work / 'as-invoker.manifest'
source = suite / 'WaymarkFiles/resources/waymark.manifest'
manifest.write_text(source.read_text().replace('requireAdministrator', 'asInvoker'), encoding='utf-8')

def self_test(arch):
    folder = work / f'WayFile-SelfTest-{arch}'
    folder.mkdir()
    test = folder / 'WaymarkFileManager-test.exe'
    shutil.copy2(work / 'Files' / arch / 'WaymarkFileManager.exe', test)
    subprocess.run([str(here / 'apply-test-manifest.cmd'), str(manifest), str(test)], check=True)
    subprocess.run([str(test), '--self-test'], cwd=folder, check=True, timeout=120)
    lines = (folder / 'Waymark-self-test.txt').read_text(encoding='utf-8-sig', errors='replace').splitlines()
    print(arch, next(line for line in lines if 'passed, 0 failed' in line), flush=True)

with ThreadPoolExecutor(max_workers=2) as pool:
    tuple(pool.map(self_test, ('X64', 'X86')))
