"""Copy the previous release workspace, replace the rebuilt programs and the guide's version line and corrections, and prove nothing else changed."""
from pathlib import Path
import hashlib
import json
import re
import shutil
import subprocess
import sys
from release_env import suite, work, version, stage, previous_stage as previous

sys.path.insert(0, str(suite / 'tools'))
from build_fast_payload import group, arch
from launch_catalog import SIZE, seal, slot, windows_launchers, windows_targets
from pe_binary import PE, validate_layout
from public_drivers import APPROVED_PACKAGES, filter_network, public_release
from vendor_payloads import retired_vendor_path
from stage_archive_engine import stage as stage_archive_engines
import public_seed
import pe_payload

def stage_pe_payload(runtime, version):
    # Hash the launchers outside their catalog slots. The Builder checks the slot bytes separately.
    path = runtime / pe_payload.write(runtime, version)
    manifest = json.loads(path.read_bytes())
    for name in manifest['files']:
        source = runtime / pe_payload.source(name)
        if source.suffix.lower() not in ('.exe', '.dll'):
            continue
        data = source.read_bytes()
        if offset := slot(data):
            manifest['files'][name] = hashlib.sha256(data[:offset] + data[offset + SIZE:]).hexdigest()
    path.write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    builder = runtime / pe_payload.BUILDER
    marker = b'WAYMARK-PE-MANIFEST-SHA256\n'
    reserved = marker + b'0' * 64
    data = builder.read_bytes()
    if not slot(data) or data.count(reserved) != 1:
        raise ValueError(f'Expected a reserved PE manifest pin: {builder}')
    pin = hashlib.sha256(path.read_bytes()).hexdigest().encode('ascii')
    builder.write_bytes(data.replace(reserved, marker + pin))
    return pe_payload.MANIFEST


# A clean public build has no previous release: it starts from the text below and the verified public seed.
clean = previous is None
BASE = {'Apps/Legacy/X64/Waymark-Help.html': 'resources/runtime/Waymark-Help.html',
        'Apps/Legacy/X86/Waymark-Help.html': 'resources/runtime/Waymark-Help.html',
        'Apps/Support/DISK-IMAGE-CLONE.md': 'resources/runtime/DISK-IMAGE-CLONE.md',
        'Apps/Support/WINDOWS-RECOVERY.md': 'resources/runtime/WINDOWS-RECOVERY.md'}
if clean:
    pinned = public_seed.load()
    seed = public_seed.verify(suite / 'build' / public_seed.asset(pinned), pinned, public_seed.folder(pinned))

def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()

replacements = {}
for platform in ('X64', 'X86'):
    native = work / 'Review/Native' / platform
    files = work / 'Files' / platform
    for name in ('WaymarkHome.exe', 'WaymarkWdiag.exe'):
        replacements[f'Apps/Legacy/{platform}/{name}'] = native / name
    for name in ('WaymarkSupport.exe', 'WaymarkWindowsRecovery.exe', 'WaymarkDiskImageClone.exe', 'WaymarkNetworkRescue.exe'):
        replacements[f'Apps/Support/{platform}/{name}'] = native / name
    replacements[f'Apps/Workspace/{platform}/WaymarkJob.exe'] = native / 'WaymarkJob.exe'
    replacements[f'Apps/Files/{platform}/Waymark.exe'] = native / 'files-home.exe'
    replacements[f'Apps/Files/{platform}/WaymarkFileManager.exe'] = files / 'WaymarkFileManager.exe'

# Added files, pinned by hash: PawnIO for WDIAG's and WaySense's sensors (resources/pawnio/README.txt).
added = {}
public = public_release()
if not public and not (suite / 'THIRD-PARTY-NOTICES.txt').is_file():
    raise SystemExit('Set WAYMARK_PUBLIC_RELEASE=1 to stage from a public checkout')
for name, sha in (('PawnIO_setup.exe', '1f519a22e47187f70a1379a48ca604981c4fcf694f4e65b734aaa74a9fba3032'),
                  ('IntelMSR.bin', '30a5a302283de1e080dfee99e686eca91d7e53e911095cb91a320fb961f1ce12'),
                  ('AMDFamily17.bin', 'dae74615761b78bdf064dfb3e136252ddcc6fc727d88f14738d0e5800d427a91'),
                  ('LpcIO.bin', 'b3896a1cab0d808fca31fe2ebcae045d59dac690da87b17c858bb8da357eb45e'),
                  ('SmbusI801.bin', 'a0f7d066e7efda28c0e754c1f52dbd8dc280d388ba8575b514a80cb67490530c'),
                  ('SmbusPIIX4.bin', '91f9b4b1c39e3d399ce48477a89d8f6bd3e58a2241064a4daec3a1513dff56e5'),
                  ('COPYING-modules.txt', '1e7e6bae5a5bde32f1ae5a7c37a082d1ab03cf89354f7f936ac40be9e39a6531')):
    source = suite / 'resources' / 'pawnio' / name
    if public and not source.is_file() and name != 'COPYING-modules.txt':
        source = seed / 'PawnIO' / name if clean else suite / 'build' / 'PawnIO' / name
    if not (digest(source) == sha):
        raise ValueError(source)
    added[f'Apps/Legacy/X64/PawnIO/{name}'] = source
if public:
    added['Apps/Legacy/X64/PawnIO/COPYING-driver.txt'] = suite / 'resources/pawnio/COPYING-driver.txt'
    added['LICENSE'] = suite / 'LICENSE'
archive_inputs = work / 'ArchiveEngine'
stage_archive_engines(archive_inputs, seed / 'ArchiveEngine' if clean else None)
for file in archive_inputs.rglob('*'):
    if file.is_file():
        added[file.relative_to(archive_inputs).as_posix()] = file
# New programs (not in the previous release): WayPrivacy (the OFGB switches), WayLate (latency checker), WayBSOD
# (crash dumps), WaySense (sensors) and WayRemove (program removal).
for platform in ('X64', 'X86'):
    for name in ('WaymarkWayPrivacy.exe', 'WaymarkWayLate.exe', 'WaymarkWayBSOD.exe', 'WaymarkWaySense.exe', 'WaymarkWayRemove.exe'):
        source = work / 'Review/Native' / platform / name
        if not (source.is_file()):
            raise ValueError(source)
        validate_layout(PE(source))
        added[f'Apps/Support/{platform}/{name}'] = source
# Waymark PE (0.9.8.5): the PE Builder and the PE hub ship inside Waymark (x64 only); release.ps1 builds both before staging.
for name in ('WaymarkPEBuilder.exe', 'WaymarkPE.exe'):
    source = work / name
    if not source.is_file():
        raise ValueError(source)
    validate_layout(PE(source))
    added[f'Apps/Support/X64/{name}'] = source
# Renamed in 0.9.8: Windows Fixes -> WayFix, Temp Cleaner -> WayClean, Startup Manager -> WayStart (built from source by
# build-startup.cmd). The new names are added here; the old files are retired below.
for platform in ('X64', 'X86'):
    for name, source in (('Apps/Support/{}/WaymarkWayFix.exe', work / 'Review/Native' / platform / 'WaymarkWayFix.exe'),
                         ('Apps/Support/{}/WaymarkWayClean.exe', work / 'Review/Native' / platform / 'WaymarkWayClean.exe'),
                         ('Apps/Legacy/{}/WaymarkWayStart.exe', work / 'Startup' / platform / 'WaymarkWayStart.exe')):
        if not (source.is_file()):
            raise ValueError(source)
        validate_layout(PE(source))
        added[name.format(platform)] = source
# WayMon (shipped as Processes/WaymarkProcesses-dev.exe until 0.9.4.1) and its two environment workers, built by
# process-ui/run.cmd. WayMon checks the workers by hash and loads them from its own folder, so all three ship together.
processes = suite / 'Apps/startup-process/process-ui'
for platform, build in (('X64', 'build-amd64'), ('X86', 'build-x86')):
    for name in ('WaymarkProcesses.exe', 'WaymarkProcessEnv-x64.exe', 'WaymarkProcessEnv-x86.exe'):
        source = processes / build / name
        if not (source.is_file()):
            raise ValueError(source)
        validate_layout(PE(source))
        added[f'Apps/Legacy/{platform}/Processes/{name}'] = source
# Network driver packages added after the catalog build (resources/driver-packages/*.json, files in build/DriverPackages).
driver_packages = []
snapshot = 'resources/driver-packages/microsoft-update-catalog.json'
added[snapshot] = suite / snapshot
for platform in ('X64', 'X86'):
    added[f'Apps/Support/{platform}/WaymarkNetworkCatalog.exe'] = work / 'Review/Native' / platform / 'WaymarkNetworkCatalog.exe'
for manifest_path in sorted((suite / 'resources' / 'driver-packages').glob('*.json')):
    if manifest_path.name == 'microsoft-update-catalog.json':
        continue
    package = json.loads(manifest_path.read_text(encoding='utf-8'))
    if public and package['folder'] not in APPROVED_PACKAGES:
        continue
    if public and {item['file']: item['sha256'] for item in package['files']} != APPROVED_PACKAGES[package['folder']]:
        raise ValueError(f"Network manifest differs from approved file digests: {package['folder']}")
    for item in package['files']:
        source = suite / 'build' / 'DriverPackages' / package['folder'] / item['file']
        if not (source.is_file() and digest(source) == item['sha256']):
            raise ValueError(source)
        added[f"Drivers/Network/{package['folder']}/{item['file']}"] = source
    driver_packages.append(package)

# Retired in 0.9.2: ARM64 (not shipped), the original Waymark program and Process Analyzer with their VC90/MFC runtime,
# wm-*.dll and driver, the old wdiag.exe, interface-preview copies, OFGB (now a WayFix repair), the separate Toolkit
# build of WayFile (WaymarkFileManager.exe --toolkit).
RETIRED_LEGACY = {'startup-manager.exe', 'waymark.exe', 'wdiag.exe', 'process-analyzer.exe', 'gsproc.sys', 'waymarkhome-preview.exe', 'waymarkstartup-preview.exe',
                  'waymarkprocessenv-x64.exe', 'waymarkprocessenv-x86.exe',
                  'microsoft.vc90.crt.manifest', 'microsoft.vc90.mfc.manifest'}
def retired(name):
    low = name.lower()
    parts = low.split('/')
    if low == 'tools/prepare_network_driver_catalog.py' or retired_vendor_path(name):
        return True
    if 'arm64' in parts or low in ('waymark-arm64.exe', 'waymarkpe-arm64.exe'):
        return True
    if low.startswith(('apps/legacy/x64/', 'apps/legacy/x86/')):
        leaf = parts[-1]
        return (len(parts) == 4 and (leaf in RETIRED_LEGACY or leaf.startswith(('mfc', 'msvc', 'wm-')))) or leaf in ('waymarkprocesses-preview.exe', 'waymarkprocesses-dev.exe')
    if len(parts) == 4 and parts[:2] == ['apps', 'support'] and parts[3] in ('waymarkfixes.exe', 'waymarktempcleaner.exe'):
        return True
    return low.startswith('apps/support/ofgb/') or low in ('apps/files/x64/waymarktoolkit.exe', 'apps/files/x86/waymarktoolkit.exe')
for rel, source in replacements.items():
    if not ((clean or (previous / 'Runtime' / rel).is_file()) and source.is_file()):
        raise ValueError((rel, source))
    validate_layout(PE(source))
if not (not stage.exists()):
    raise ValueError(stage)
runtime = stage / 'Runtime'
created = set()
if clean:
    for rel, source in BASE.items():
        if str(source).lower().endswith('.private') or rel.lower().endswith('.private'):
            raise ValueError('Private file in base')
        (runtime / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(suite / source, runtime / rel)
    created = set(BASE) | set(replacements)
else:
    if any(p.suffix.lower() == '.private' for p in (previous / 'Runtime').rglob('*')):
        raise ValueError('Private file in prior stage')
    shutil.copytree(previous / 'Runtime', runtime)
removed = set()
for file in sorted(runtime.rglob('*')):
    name = file.relative_to(runtime).as_posix()
    if file.is_file() and retired(name):
        file.unlink()
        removed.add(name)
for folder in sorted((p for p in runtime.rglob('*') if p.is_dir()), key=lambda p: len(p.parts), reverse=True):
    if not any(folder.iterdir()):
        folder.rmdir()
replacement_digests = {}
for rel, source in replacements.items():
    (runtime / rel).parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, runtime / rel)
    replacement_digests[rel] = digest(source)
modified = set(replacements) | created
for package in driver_packages:  # provenance and coverage name every package that ships
    provenance_path = runtime / 'Drivers/Network/PROVENANCE.json'
    provenance = (json.loads(provenance_path.read_text(encoding='utf-8-sig')) if provenance_path.is_file()
                  else {'schema': 2, 'packages': []})
    provenance_path.parent.mkdir(parents=True, exist_ok=True)
    if not any(p['folder'] == package['folder'] for p in provenance['packages']):
        provenance['packages'].append(package)
        provenance_path.write_text(json.dumps(provenance, indent=2), encoding='utf-8')
        modified.add('Drivers/Network/PROVENANCE.json')
    coverage_path = runtime / 'Drivers/Network/COVERAGE.md'
    coverage = coverage_path.read_text(encoding='utf-8-sig') if coverage_path.is_file() else '# Bundled network packages\n'
    name = package['folder'].split('/')[-1]
    if f'| {name} |' not in coverage:
        row = f"| AMD64 | {name} | {package['distinct_model_hardware_ids']} | [Intel (IT administrators)]({package['source_page']}) |"
        sep = '\r\n' if '\r\n' in coverage else '\n'
        lines = coverage.split(sep)
        at = next((i + 1 for i, line in enumerate(lines) if line.startswith('| AMD64 | Intel-WiFi-')), len(lines))
        lines.insert(at - 1, row)
        coverage_path.write_bytes(sep.join(lines).encode('utf-8'))
        modified.add('Drivers/Network/COVERAGE.md')
for rel, source in added.items():
    (runtime / rel).parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, runtime / rel)
    before = None if clean else previous / 'Runtime' / rel
    if before is None or not before.is_file() or digest(before) != digest(source):
        modified.add(rel)
# Match the former dated build label and the current version label.
line = re.compile(rb'Find the way\. / (?:[^/\r\n]+ Build \d{4}\.\d+\.\d+\.\d+|Version \d+\.\d+\.\d+(?:\.\d+)?)')
# The guide ships from the previous release, so wrong statements in it are corrected here; later releases inherit them.
corrections = (
    ('Choose a preset (Fastest, Balanced, Thorough or Custom), review the CPU, memory and storage batches, then start;',
     'Choose Quick check, Full check, Thermal check, Stability or Custom, then start; Thermal check and Stability load the processor and do not read temperatures;'),
    ('Thermal check and Stability load the processor and do not read temperatures;',
     'Thermal check and Stability load the processor and show temperatures: drives and graphics cards that report one, and the processor through PawnIO when you let WDIAG install it;'),
    ('Support Tools contains Network Rescue, Data Recovery, Disk Image and Windows Recovery, plus vendor tools where supported.',
     'Waymark Home opens Windows Recovery, WayDisk, WayNet and the other tools.'),
    ('Waymark Home opens Windows Recovery, WayDisk, Network Rescue, Data Recovery and the other tools, plus vendor tools where supported.',
     'Waymark Home opens Windows Recovery, WayDisk, WayNet and the other tools.'),
    ('Waymark Home opens Windows Recovery, WayDisk, Network Rescue and the other tools.',
     'Waymark Home opens Windows Recovery, WayDisk, WayNet and the other tools.'),
    ('a line in Waymark-bench-log.csv.', 'a line in Waymark-activity-log.csv.'),
    ('a customer summary and an optional job number.', 'a customer summary.'),
    ('Repair Waymark files in Support Tools', 'Repair Waymark files in Preferences'),
    ('Network drivers and Data Recovery unpack on first use.', 'Network drivers unpack on first use.'),
)
for platform in ('X64', 'X86'):
    name = f'Apps/Legacy/{platform}/Waymark-Help.html'
    path = runtime / name
    original = path.read_bytes()
    updated, count = line.subn(b'Find the way. / Version ' + version.encode(), original)
    if not (count == 1):
        raise ValueError(name)
    for old_words, new_words in corrections:
        updated = updated.replace(old_words.encode(), new_words.encode())
    # Match the historical ARM64 sentence by its stable lead-in and conclusion.
    updated = re.sub(
        rb'ARM64 retains the previous limited File Manager/Toolkit payload; [^<\r\n]+?'
        rb'and the new native recovery/network tools are unavailable on ARM64\. '
        rb'OFGB requires Windows 11 x64 and the \.NET 8 Desktop Runtime; it is not installed automatically\.',
        b'ARM64 is not supported.', updated)
    if not (b'ARM64 is not supported.' in updated):
        raise ValueError(name)
    for old_words, new_words in corrections:  # a correction that a later one rewrites need not survive
        superseded = any(later in new_words for later, _ in corrections if later != old_words)
        if not (superseded or new_words.encode() in updated):
            raise ValueError((name, new_words))
    if updated != original:
        path.write_bytes(updated)
        modified.add(name)
for name in ('THIRD-PARTY-NOTICES.txt', 'Apps/Support/README.txt'):
    path = runtime / name
    if public and name == 'THIRD-PARTY-NOTICES.txt':
        notice_sources = (
            'NOTICE',
            'WaymarkFiles/third_party/7zip-26.06/License.txt',
            'resources/licenses/DejaVu.txt',
        )
        updated = b'\n\n'.join((suite / source).read_bytes() for source in notice_sources)
    else:
        updated = (suite / name).read_bytes()
    if not path.is_file() or path.read_bytes() != updated:
        path.write_bytes(updated)
        modified.add(name)
driver_removed, driver_modified = filter_network(runtime, enabled=public)
removed.update(driver_removed)
modified = (modified | driver_modified) - removed
scan_args = ['--public'] if public else []
subprocess.run([sys.executable, str(Path(__file__).with_name('legacy-scan.py')), str(runtime), *scan_args],
               check=True)
for name, expected_digest in replacement_digests.items():
    if digest(runtime / name) != expected_digest:
        raise ValueError(name)
# Put the manifest pin into the Builder before the shared launch catalog hashes it.
pe_list = stage_pe_payload(runtime, version)
modified.update(seal(runtime, required=windows_targets(), launchers=windows_launchers()))
created.add(pe_list)
modified.add(pe_list)
records = []
for file in sorted(runtime.rglob('*')):
    if not file.is_file():
        continue
    name = file.relative_to(runtime).as_posix()
    sha = digest(file)
    records.append({'path': name, 'sha256': sha, 'bytes': file.stat().st_size, 'group': group(name, public_notices=public), 'arch': arch(name)})
old = {} if clean else {r['path']: r for r in json.loads((previous / 'payload-manifest.json').read_text(encoding='utf-8-sig'))}
notices = {'THIRD-PARTY-NOTICES.txt', 'Apps/Support/README.txt'} if clean else set()
expected = (set(old) | set(added) | driver_modified | created | notices) - removed
if not (removed <= (set(old) | set(added)) and expected == {r['path'] for r in records}):
    raise ValueError(sorted(expected ^ {r['path'] for r in records}))
changed = {r['path'] for r in records if r['path'] not in old or r['sha256'] != old[r['path']]['sha256']}
if not (changed == modified):
    raise ValueError((sorted(changed - modified), sorted(modified - changed)))
(stage / 'payload-manifest.json').write_text(json.dumps(records, indent=2), encoding='utf-8')
print(len(records), 'runtime files;', len(changed), 'validated updates;', len(set(added) - set(old) - removed), 'added;', len(removed), 'retired files removed; unchanged entries match previous release.')
