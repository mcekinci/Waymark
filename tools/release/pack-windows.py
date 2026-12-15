"""Pack the staged runtime, reusing the previous network cabinet when its inputs still match."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from types import SimpleNamespace
from release_env import suite, stage, packed, previous_packed

if any(p.suffix.lower() == '.private' for p in (stage / 'Runtime').rglob('*')):
    raise ValueError('Private file in stage')
os.environ['WAYMARK_RUNTIME_STAGE'] = str(stage / 'Runtime')
os.environ['WAYMARK_PACKED_STAGE'] = str(packed)
sys.path.insert(0, str(suite / 'tools'))
import build_fast_payload as pack
from sign_files import sign
from launch_catalog import seal, windows_launchers, windows_targets

def run(command, **options):
    if Path(command[0]).name.lower() == 'cmd.exe':
        generated = Path(command[-1])
        lines = generated.read_text().splitlines()
        start = next(i for i, line in enumerate(lines) if line == r'call tools\vcvars.cmd amd64 >nul')
        if 'COMPACT_EXTERNAL_PAYLOAD' not in '\n'.join(lines[start:]):
            raise ValueError('Cannot isolate the external payload build')
        generated.write_text('\n'.join(lines[:start] + ['exit /b %errorlevel%', '']))
    return subprocess.run(command, **options)

pack.subprocess = SimpleNamespace(run=run, STDOUT=subprocess.STDOUT)
# Version 0.9.7 used group 3 for network. Group 3 now carries Home. A clean public build has no previous cabinet.
if previous_packed:
    previous_network = next(
        folder for folder in (previous_packed / 'group-2', previous_packed / 'group-3')
        if (folder / 'inputs.json').is_file()
        and any(path.startswith('Drivers/') for path in json.loads((folder / 'inputs.json').read_text()))
    )
    shutil.copytree(previous_network, packed / 'group-2', dirs_exist_ok=True)
    sys.argv.append('--incremental')
seal(stage / 'Runtime', required=windows_targets(), launchers=windows_launchers(), verify=True)
pack.main()
expected = json.loads((stage / 'payload-manifest.json').read_text(encoding='utf-8'))
actual = json.loads((packed / 'payload-manifest.json').read_text(encoding='utf-8'))
if actual != expected:
    raise ValueError('Packed payload does not match the verified staged runtime')
sign([packed / 'Waymark.exe', packed / 'Suite Files.exe'])
