"""Run every native test and fixture of one architecture; exit 1 if any result differs from the expected exit code."""
import argparse
import os
import shutil
import tempfile
from pathlib import Path
import subprocess
import sys

import release_guard

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tools'))
from face_status_route import payload
from pe_binary import PE, Editor

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('arch', choices=('X64', 'X86'))
parser.add_argument('--review', type=Path, help='run a standalone native review build')
parser.add_argument('--pin-fixture-temp', type=Path, help='temporary parent with pinnable ancestors for launch-trust fixtures')
args = parser.parse_args()
arch = args.arch
if args.review is None:
    from release_env import work, version
    review = work / 'Review'
else:
    review = args.review.resolve()
    work = review
    version = 'PublicReview'
native = review / 'Native' / arch
if not native.is_dir():
    parser.error(f'no native build directory: {native}')
required_fixtures = (
    'app_preferences-tests.exe',
    'app_preferences_provider-tests.exe',
    'atomic_bytes-tests.exe',
    'bootstrap_ui-tests.exe',
    'checksum_list-test.exe',
    'production_report-test.exe',
    'clone_discovery_lock-tests.exe',
    'compact-bootstrap-tests.exe',
    'computer_location-test.exe',
    'desktop_info-tests.exe',
    'desktop_info_ui-tests.exe',
    'desktop_preferences_schema-tests.exe',
    'disk_image_clone-tests.exe',
    'distribution-tests.exe',
    'drive_health-hc-tests.exe',
    'drive_health-tests.exe',
    'face-engine-tests.exe',
    'face-guard-test.exe',
    'face-launch-tests.exe',
    'face-restore-status.exe',
    'face-storage-tests.exe',
    'face-ui-tests.exe',
    'face-xml-tests.exe',
    'face_status_route-tests.exe',
    'folder_compare-test.exe',
    'guide-tests.exe',
    'home_desktop-tests.exe',
    'home_entry-tests.exe',
    'home_launch-tests.exe',
    'home_model-tests.exe',
    'home_preferences-tests.exe',
    'home_scroll-tests.exe',
    'home_theme-tests.exe',
    'home_updates-tests.exe',
    'image_naming-tests.exe',
    'image_worker_startup-tests.exe',
    'imaging_scroll_paint-tests.exe',
    'imaging_small_screen-tests.exe',
    'inspection_filter-test.exe',
    'job_findings-tests.exe',
    'name_patterns-test.exe',
    'native_diagnostics-tests.exe',
    'native_layout-tests.exe',
    'navigation_model-test.exe',
    'network-tests.exe',
    'network_filter-tests.exe',
    'network_import_ui-tests.exe',
    'pe_builder-tests.exe',
    'pe_hub_dpi-tests.exe',
    'physical_clone-tests.exe',
    'physical_clone_ui-tests.exe',
    'progress_card-tests.exe',
    'progress_math-test.exe',
    'recovery_async_ui-tests.exe',
    'recovery_dpi-tests.exe',
    'recovery_metadata-tests.exe',
    'rename_pattern-test.exe',
    'report_io-tests.exe',
    'session_codec-test.exe',
    'shared_theme-tests.exe',
    'storage_model-test.exe',
    'suite_model-test.exe',
    'support-test.exe',
    'support_compact_layout-tests.exe',
    'temp_cleaner-tests.exe',
    'temp_cleaner_ui-tests.exe',
    'ui_layout-test.exe',
    'view_layout-test.exe',
    'waybsod_core-tests.exe',
    'waylate_analysis-tests.exe',
    'waylate_core-tests.exe',
    'waylate_ui-tests.exe',
    'waymark_job-tests.exe',
    'waymark_preferences-tests.exe',
    'waymark_session-tests.exe',
    'waymon-window-tests.exe',
    'wayprivacy-tests.exe',
    'wayremove_core-tests.exe',
    'waysense_core-tests.exe',
    'window_bounds-tests.exe',
    'knowledge_base-tests.exe',
    'windows_events-tests.exe',
    'windows_fixes-tests.exe',
    'windows_fixes_ui-tests.exe',
    'windows_recovery-tests.exe',
    'workspace_model-tests.exe',
    'workspace_routes-tests.exe',
)
for name in required_fixtures:
    if not (native / name).is_file():
        parser.error(f'required fixture missing: {native / name}')
scratch = work / 'SuiteFixtures' / arch
scratch.mkdir(parents=True, exist_ok=True)

# Generate the historical status payload in a synthetic copy of the test executable.
# The test maps only its own status bytes and supplies both Win32 API stubs.
status_test = native / 'face_status_route-tests.exe'
status_image = scratch / 'synthetic-status.pe'
editor = Editor(PE(status_test))
rva = editor.next_rva
resolve, module = rva + 0x800, rva + 0x808
code, _, _ = payload(arch == 'X64', rva, {'GetProcAddress': resolve, 'GetModuleHandleW': module})
if len(code) >= 0x800:
    raise ValueError("Synthetic status payload overlaps its API stubs")
editor.section('.wffstat', code.ljust(0x810, b'\0'), 0x60000020)
editor.save(status_image)

special = {
    'compact-bootstrap-tests': (['--self-test'], 0),
    'disk_image_clone-tests': ([str(root / 'build' / f'ImageEngineTests-Release-{version}-{arch}')], 0),
    'face_status_route-tests': ([str(status_image), hex(resolve), hex(module)], 0),
    'face-guard-test': (['--capability-check'], 50),
    'support-test': (['--self-test', str(scratch / 'support-results.txt')], 0),
    'home_launch-tests': (['--bin', str(native), '--arch', arch], 0),
}
env = os.environ.copy()
env.pop('WAYMARK_RUNTIME_ROOT', None)
env.pop('WAYMARK_OWNER_EXE', None)
# These exercise private hive copies and must never write to the host profile.
hive_env = env.copy()
local_appdata = scratch / 'LocalAppData'
local_appdata.mkdir(exist_ok=True)
hive_env['LOCALAPPDATA'] = str(local_appdata)
hive_fixtures = {'native_diagnostics-tests', 'recovery_async_ui-tests'}
# These two fixtures need their own executable and test tree under pinnable ancestors.
# Keep TEMP/TMP for the rest of the suite as supplied by the caller.
pin_dir = tempfile.TemporaryDirectory(prefix=f'Waymark-{arch}-pin-', dir=args.pin_fixture_temp) if args.pin_fixture_temp else None
if pin_dir:
    for fixture in ('distribution-tests.exe', 'home_launch-tests.exe', 'home-launch-fixture.exe'):
        shutil.copy2(native / fixture, Path(pin_dir.name) / fixture)
failed = 0
count = 0
for filename in required_fixtures:
    exe = native / filename
    name = exe.stem
    command_args, expected = special.get(name, ([], 0))
    cmd = [str(exe), *command_args]
    if pin_dir and name == 'distribution-tests':
        cmd = [str(Path(pin_dir.name) / filename), pin_dir.name]
    if pin_dir and name == 'face-engine-tests':
        cmd = [str(exe), str(Path(pin_dir.name) / 'FaceEngine')]
    if name == 'home_launch-tests':
        if pin_dir:
            command_args = ['--bin', pin_dir.name, '--arch', arch]
        cmd = [sys.executable, str(root / 'tools' / 'check_home_launches.py'), *command_args]
    count += 1
    try:
        result = subprocess.run(cmd, cwd=root, env=hive_env if name in hive_fixtures else env,
                                encoding='utf-8', errors='replace',
                                capture_output=True, timeout=90)
        actual = result.returncode
        result_text = (result.stdout + result.stderr).strip().splitlines()
    except subprocess.TimeoutExpired:
        actual, result_text = 'timeout', []
    ok = actual == expected
    known = args.review is not None and name == 'physical_clone-tests' and actual == 77
    failed += not (ok or known)
    print(f'{arch} {"PASS" if ok else "KNOWN" if known else "FAIL"} {name} exit={actual}, expected={expected}', flush=True)
    if result_text:
        (scratch / f'{name}.log').write_text('\n'.join(result_text), encoding='utf-8')
        if not ok:
            print('\n'.join(result_text[-8:]), flush=True)
if pin_dir:
    pin_dir.cleanup()
pe_env = env.copy()
pe_env.update(TEMP=str(scratch), TMP=str(scratch))
count += 1
try:
    pe_fixture = subprocess.run([sys.executable, '-B', str(root / 'tests/test_pe_payload.py')],
                                cwd=root, env=pe_env, encoding='utf-8', errors='replace',
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
    pe_result = pe_fixture.returncode
    (scratch / 'pe-payload-fixture.log').write_text(pe_fixture.stdout, encoding='utf-8')
except subprocess.TimeoutExpired:
    pe_result = 'timeout'
failed += pe_result != 0
print(f'{arch} {"PASS" if pe_result == 0 else "FAIL"} pe-payload-fixture exit={pe_result}, expected=0', flush=True)
print(f'{arch} {count-failed}/{count} fixture invocations met expectations', flush=True)
sys.exit(bool(failed))

