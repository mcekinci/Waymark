"""Repack the Waymark PhoenixPE ISO with a release's x64 programs. Preserve the boot WIM and rebuild the ISO boot catalog.

Usage: python tools/pe/repack-pe.py <version> <base.iso>
Requires the staged Runtime under build/NativeUnifiedArchiveWorkspace-<version>,
the base ISO's boot/etfsboot.com and efi/microsoft/boot/efisys.bin, and 7-Zip
and the ADK's oscdimg.exe. Set WAYMARK_7ZIP and WAYMARK_OSCDIMG to override
tool discovery. No administrator rights are needed.
Writes build/Waymark-PE-<version>/WaymarkPE-x64-<version>.iso, SHA256SUMS.txt and repack.log.
"""
import hashlib
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

here = Path(__file__).resolve().parent
suite = here.parents[1]
sys.path.insert(0, str(suite / 'tools'))
from vendor_payloads import VENDOR_FOLDERS, VENDOR_METADATA, retired_vendor_path
sys.path.insert(0, str(suite / 'tools/release'))
from pe_payload import optional as pe_optional, required as pe_required

version, base_iso = sys.argv[1], Path(sys.argv[2])
runtime = suite / f'build/NativeUnifiedArchiveWorkspace-{version}/Runtime'
out = suite / f'build/Waymark-PE-{version}'
media = out / 'Media'
payload = media / 'Programs/Waymark'
iso = out / f'WaymarkPE-x64-{version}.iso'
seven = Path(os.environ.get('WAYMARK_7ZIP') or shutil.which('7z.exe') or r'C:\Program Files\7-Zip\7z.exe')
oscdimg = Path(os.environ.get('WAYMARK_OSCDIMG') or shutil.which('oscdimg.exe') or 'oscdimg.exe')
if not runtime.is_dir():
    raise SystemExit(f'Missing staged runtime: {runtime}')
for required, hint in ((base_iso, 'base ISO'), (seven, '7-Zip (WAYMARK_7ZIP)'),
                       (oscdimg, 'ADK Oscdimg (WAYMARK_OSCDIMG)')):
    if not required.is_file():
        raise SystemExit(f'Missing {hint}: {required}')
out.mkdir(parents=True)  # refuses to reuse an earlier output
log = (out / 'repack.log').open('w', encoding='utf-8')

def say(*parts):
    print(*parts, flush=True)
    print(*parts, file=log, flush=True)

def remove(folder):
    # A virus scanner can hold a just-extracted file for a moment.
    for wait in (1, 2, 4, 8, 15, 30):
        try:
            return shutil.rmtree(folder)
        except PermissionError:
            time.sleep(wait)
    shutil.rmtree(folder)

def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()

def extract(source, target):
    subprocess.run([str(seven), 'x', '-y', '-bso0', '-bsp0', f'-o{target}', str(source), '-x![BOOT]'], check=True)
    return {p.relative_to(target).as_posix(): sha(p) for p in target.rglob('*') if p.is_file()}

say(f'Base {base_iso.name} SHA-256 {sha(base_iso)}')
before = extract(base_iso, media)
say(f'Base holds {len(before)} files')
for image in ('boot/etfsboot.com', 'efi/microsoft/boot/efisys.bin', 'sources/boot.wim'):
    if not (media / image).is_file():
        raise SystemExit(f'Base ISO is missing {image}')

# Retire these folders only from the freshly extracted PE working copy.
removed = {name for name in before
           if name.lower().startswith('programs/waymark/') and retired_vendor_path(name.split('/', 2)[2])}
for folder in sorted((p for p in payload.rglob('*') if p.is_dir()), key=lambda p: len(p.parts)):
    if folder.relative_to(payload).as_posix().lower() in {name.lower() for name in VENDOR_FOLDERS}:
        if not folder.resolve().is_relative_to(payload.resolve()):
            raise ValueError(f'Retired PE directory escapes its payload: {folder}')
        say(f'removed {folder.relative_to(media).as_posix()}')
        remove(folder)

metadata = payload / VENDOR_METADATA
if metadata.is_file():
    metadata.unlink()
    say(f'removed {metadata.relative_to(media).as_posix()}')

# Apply the same retirement policy to loose files outside retired directories.
for name in sorted(removed):
    file = media / name
    if file.is_file():
        file.unlink()
        say(f'removed {name}')

# Every Waymark program and companion the PE carries is refreshed from the release runtime when the release has it.
changed = []
for file in sorted(p for p in payload.rglob('*') if p.is_file()):
    name = file.relative_to(payload).as_posix()
    source = runtime / name
    if name != 'WaymarkPE.exe' and source.is_file() and sha(source) != sha(file):
        shutil.copy2(source, file)
        changed.append(name)
# Programs the hub opens that an older base ISO does not carry yet.
added = []
# New x64 network driver packages too: the refreshed PROVENANCE.json and COVERAGE.md list them.
drivers = sorted(p.relative_to(runtime).as_posix() for p in (runtime / 'Drivers/Network/X64').rglob('*') if p.is_file())
pe_tools = {name for name in (*pe_required(), *pe_optional()) if name.startswith('Apps/') and name.endswith('.exe')}
for name in sorted(pe_tools) + drivers:
    if not (payload / name).is_file():
        (payload / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(runtime / name, payload / name)
        added.append(name)
        say(f'added Programs/Waymark/{name}')
hub = payload / 'WaymarkPE.exe'
subprocess.run([str(here / 'build-hub.cmd'), str(out), str(hub)], check=True, stdout=log, stderr=log)
sys.path.insert(0, str(here.parent))
from launch_catalog import seal, windows_launchers
launchers = pe_tools & windows_launchers()
changed.extend(name for name in seal(payload, [hub], required=pe_tools, launchers=launchers)
               if name not in changed)
seal(payload, [hub], required=pe_tools, launchers=launchers, verify=True)
if 'WaymarkPE.exe' not in changed:
    changed.append('WaymarkPE.exe')
for name in changed:
    say(f'updated Programs/Waymark/{name}')

routes = out / 'hub-routes.txt'
subprocess.run([str(hub), '--self-test', str(routes)], check=True, timeout=30)
say(routes.read_text().strip())

boot = f'-bootdata:2#p0,e,b{media / "boot/etfsboot.com"}#pEF,e,b{media / "efi/microsoft/boot/efisys.bin"}'
subprocess.run([str(oscdimg), '-lPhoenixPE', '-m', '-o', '-u2', '-udfver102', boot, str(media), str(iso)], check=True, stdout=log, stderr=subprocess.STDOUT)
subprocess.run([str(seven), 't', '-bso0', '-bsp0', str(iso)], check=True)

# Confirm the retired files are absent and every other difference was declared.
after = extract(iso, out / 'check')
expected_paths = (before.keys() - removed) | {f'Programs/Waymark/{n}' for n in added}
assert after.keys() == expected_paths, sorted(after.keys() ^ expected_paths)
differs = sorted(k for k in after if after[k] != before.get(k))
expected = sorted(f'Programs/Waymark/{n}' for n in changed + added)
assert differs == expected, (differs, expected)
for name in expected:
    assert after[name] == sha(media / name), name
remove(out / 'check')
remove(media)
digest = sha(iso)
(out / 'SHA256SUMS.txt').write_text(f'{digest}  {iso.name}\n', encoding='utf-8', newline='\n')
say(f'{iso.name} {iso.stat().st_size} bytes, SHA-256 {digest}')
say(f'PE REPACK PASS: {len(before)} files, {len(changed)} updated, {len(added)} added, everything else identical to the base ISO')
