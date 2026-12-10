import ctypes
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from xml.etree import ElementTree
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/pe'))
import build_waymark_pe as pe


class BuilderTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.release = self.root / 'release'
        self.payload = self.release / 'PE' / 'payload'
        self.output = self.root / 'ISO output'
        self.files = {name: name.encode() for name in pe.REQUIRED}
        for name, data in self.files.items():
            dest = self.payload / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
        self.manifest = self.payload.parent / 'payload.json'
        self.manifest.write_text(json.dumps({
            'version': '0.9.7.5',
            'files': {name: hashlib.sha256(data).hexdigest() for name, data in self.files.items()},
        }))
        self.kit = self.root / 'Windows ADK'
        self.adk = pe.Adk(self.kit)
        for _, path in self.adk.requirements():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        self.adk.media.write_text('MakeWinPEMedia /ISO /bootex')

    def test_release_folder_and_zip(self):
        archive = self.root / 'Waymark-Suite-0.9.7.5.zip'
        with ZipFile(archive, 'w') as zipped:
            zipped.write(self.manifest, 'PE/payload.json')
            for name in self.files:
                zipped.write(self.payload / name, 'PE/payload/' + name)
            zipped.writestr('../ignored.txt', 'must never be extracted')
        for release in (self.release, archive, self.root):
            with self.subTest(release=release), pe.open_release(release) as reader:
                version, files = pe.verify_payload(reader)
                self.assertEqual(version, '0.9.7.5')
                self.assertEqual(set(files), set(self.files))
        self.assertFalse((self.root.parent / 'ignored.txt').exists())

    def test_split_payload_from_extracted_builder(self):
        builder = self.release / 'PE' / 'build_waymark_pe.py'
        archive = self.root / 'Waymark-Suite-0.9.7.5.zip'
        with ZipFile(archive, 'w') as zipped:
            zipped.writestr('Waymark.exe', b'portable launcher fixture')
        with patch.object(pe, '__file__', str(builder)):
            for release in (archive, self.root):
                with self.subTest(release=release), pe.open_release(release) as reader:
                    self.assertEqual(pe.verify_payload(reader), ('0.9.7.5', self.files))
            wrong_version = archive.with_name('Waymark-Suite-0.9.7.4.zip')
            shutil.copyfile(archive, wrong_version)
            with self.assertRaisesRegex(ValueError, 'does not match'):
                with pe.open_release(wrong_version) as reader:
                    pe.verify_payload(reader)

    def test_split_payload_verifies_waysense(self):
        manifest = json.loads(self.manifest.read_text())
        way_sense = self.payload / pe.WAYSENSE
        way_sense.write_bytes(b'WaySense fixture')
        manifest['files'][pe.WAYSENSE] = hashlib.sha256(way_sense.read_bytes()).hexdigest()
        self.manifest.write_text(json.dumps(manifest))
        with pe.open_release(self.release) as reader:
            _, files = pe.verify_payload(reader)
            self.assertEqual(files[pe.WAYSENSE], b'WaySense fixture')
            way_sense.write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError, 'SHA-256'):
                pe.verify_payload(reader)

    def test_modified_or_extra_payload_rejected(self):
        with pe.open_release(self.release) as reader:
            (self.payload / pe.REQUIRED[0]).write_bytes(b'modified')
            with self.assertRaisesRegex(ValueError, 'SHA-256'):
                pe.verify_payload(reader)
            manifest = json.loads(self.manifest.read_text())
            manifest['files']['../extra'] = '0' * 64
            self.manifest.write_text(json.dumps(manifest))
            with self.assertRaisesRegex(ValueError, 'Unexpected'):
                pe.verify_payload(reader)

    def test_prerequisite_detection_and_elevation(self):
        def run(*options):
            with patch.object(pe, 'is_admin', return_value=False), patch.object(
                pe, 'output_volume', return_value=('NTFS', 20 << 30)
            ), patch('sys.stdout', new_callable=io.StringIO) as output:
                result = pe.main([str(self.release), str(self.output),
                                  '--adk-root', str(self.kit), *options])
            return result, output.getvalue()

        self.assertEqual(run('--check')[0], 0)
        result, output = run('--dry-run', '--bootex')
        self.assertEqual(result, 0)
        self.assertIn('/bootex', output)
        self.assertIn('WinPE-SecureStartup.cab', output)
        self.assertFalse(self.output.exists())
        result, output = run()
        self.assertEqual(result, 1)
        self.assertIn('Run as administrator', output)
        self.adk.wim.unlink()
        result, output = run('--check')
        self.assertEqual(result, 1)
        self.assertIn('Missing x64 WinPE boot image', output)

    def test_unavailable_output_drive_fails_preflight(self):
        drives = ctypes.windll.kernel32.GetLogicalDrives()
        self.assertNotEqual(drives, 0)
        drive = next((f'{letter}:/' for index, letter in enumerate('ABCDEFGHIJKLMNOPQRSTUVWXYZ')
                      if not drives & (1 << index)), None)
        if drive is None:
            self.skipTest('All drive letters are in use')
        output = Path(drive) / 'missing' / 'ISO output'
        result = subprocess.run(
            [sys.executable, '-B', str(Path(pe.__file__)), str(self.release), str(output),
             '--adk-root', str(self.kit), '--check'],
            capture_output=True, text=True, timeout=10,
        )
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn(f'Output drive is unavailable: {output.anchor}', result.stderr)

    def preview(self, *options):
        with patch.object(pe, 'is_admin', return_value=False), patch.object(
            pe, 'output_volume', return_value=('NTFS', 20 << 30)
        ), patch('sys.stdout', new_callable=io.StringIO) as stdout, patch(
            'sys.stderr', new_callable=io.StringIO
        ) as stderr:
            code = pe.main([str(self.release), str(self.output), '--adk-root',
                            str(self.kit), *options])
        self.assertFalse(self.output.exists())
        return code, stdout.getvalue() + stderr.getvalue()

    def test_driver_preview_filters_and_finds_waynet_imports(self):
        local = self.root / 'local'
        imported = local / 'Waymark/Runtime-fixture/Drivers/Network/X64'
        folder = self.root / 'technician drivers'
        for path in (folder, imported):
            path.mkdir(parents=True)
        for name, arch in (('good', 'amd64'), ('unsigned', 'amd64'), ('arm', 'arm64')):
            (folder / f'{name}.inf').write_text(f'[Manufacturer]\nMaker=Models,NT{arch}\n'
                                               f'[Models.NT{arch}]\nModel=Install, PCI\\Fixture\n')
        (imported / 'network.inf').write_text('[DefaultInstall.NTamd64]\n')
        with patch.dict(pe.os.environ, {'LOCALAPPDATA': str(local)}), patch.object(
            pe, 'verify_driver_signature', side_effect=lambda path: path.stem != 'unsigned'
        ):
            code, output = self.preview('--dry-run', '--drivers', str(folder), '--drivers', 'waymark')
        self.assertEqual(code, 0)
        self.assertIn('1 of 3 INFs', output)
        self.assertIn('1 of 1 INFs', output)
        self.assertIn('arm.inf (no x64', output)
        self.assertIn('unsigned.inf (unsigned', output)
        self.assertIn('network.inf', output)

    def test_explicit_driver_folder_requires_an_eligible_inf(self):
        folder = self.root / 'x86 drivers'
        folder.mkdir()
        (folder / 'network.inf').write_text('[DefaultInstall.NTx86]\n')
        with patch.object(pe, 'verify_driver_signature') as verify:
            code, output = self.preview('--dry-run', '--drivers', str(folder))
        self.assertEqual(code, 1)
        self.assertIn('network.inf (no x64 target)', output)
        self.assertIn(f'Driver folder has no eligible x64 drivers: {folder}', output)
        verify.assert_not_called()

    def test_automatic_catalog_folders_can_have_no_eligible_infs(self):
        cache = self.release / 'Waymark-Data/Drivers/Network/X64'
        for name in ('Catalog-empty', 'Catalog-x86'):
            folder = cache / name
            folder.mkdir(parents=True)
            (folder / 'PROVENANCE.json').write_text('{"origin": "catalog"}')
        (cache / 'Catalog-x86/network.inf').write_text('[DefaultInstall.NTx86]\n')
        with patch.dict(pe.os.environ, {'LOCALAPPDATA': str(self.root), 'WAYMARK_OWNER_EXE': ''}):
            code, output = self.preview('--dry-run')
        self.assertEqual(code, 0, output)
        self.assertIn('Catalog-empty (0 of 0 INFs eligible for x64)', output)
        self.assertIn('Catalog-x86 (0 of 1 INFs eligible for x64)', output)
        self.assertNotIn('/Add-Driver', output)

    def test_invalid_option_sources_fail_before_servicing(self):
        invalid_wim = self.root / 'bad.wim'
        invalid_wim.write_text('not a WIM')
        with patch.object(pe, 'run_step') as servicing:
            for options, expected in (
                (('--drivers', str(self.root / 'missing')), 'Driver folder'),
                (('--pawnio',), 'release is missing PawnIO'),
                (('--base', 'winre', '--winre', str(invalid_wim)), 'not a readable WIM'),
            ):
                with self.subTest(options=options):
                    code, output = self.preview('--check', *options)
                    self.assertEqual(code, 1)
                    self.assertIn(expected, output)
            servicing.assert_not_called()

    def test_pawnio_is_verified_and_staged_only_by_request(self):
        manifest = json.loads(self.manifest.read_text())
        pawnio = {'Apps/Legacy/X64/PawnIO/' + name: name.encode() for name in (
            'PawnIO_setup.exe', 'IntelMSR.bin', 'AMDFamily17.bin',
            'COPYING-driver.txt', 'COPYING-modules.txt')}
        for name, data in pawnio.items():
            path = self.payload / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            manifest['files'][name] = hashlib.sha256(data).hexdigest()
        self.manifest.write_text(json.dumps(manifest))
        with patch.dict(pe.PAWNIO_PINS, {Path(name).name: hashlib.sha256(data).hexdigest()
                                        for name, data in pawnio.items()}):
            with pe.open_release(self.release) as read:
                self.assertFalse(pawnio.keys() & pe.verify_payload(read)[1].keys())
                self.assertEqual(pawnio, pe.read_pawnio(read, None))
            self.assertEqual(self.preview('--dry-run', '--pawnio')[0], 0)

        def assert_boot(mount):
            startup = (mount / 'Windows/System32/winpeshl.ini').read_text()
            self.assertLess(startup.index('wpeinit.exe'), startup.index('prepare-pe.cmd'))
            self.assertLess(startup.index('prepare-pe.cmd'), startup.index('Waymark-PE-x64.exe'))
            script = (mount / 'Waymark/prepare-pe.cmd').read_text()
            self.assertIn('PawnIO_setup.exe" -install -silent', script)
            for name, data in pawnio.items():
                self.assertEqual((mount / 'Waymark' / name).read_bytes(), data)

        self.exercise_build(pawnio=pawnio, assert_boot=assert_boot)

    def test_winre_discovery_uses_device_path(self):
        location = r'\\?\GLOBALROOT\device\harddisk0\partition9\Recovery\WindowsRE'
        with patch.object(pe.subprocess, 'check_output', return_value=f'Localized: {location}\n'):
            self.assertEqual(str(pe.find_winre()), location + r'\Winre.wim')

    def test_winre_preview_reports_kit_mismatch_without_adk_base(self):
        source = self.root / 'Winre.wim'
        source.touch()
        for _, path in pe.Adk(self.kit, winre=True).requirements():
            if path == pe.system_tool('dism.exe'):
                continue
            path.parent.mkdir(parents=True, exist_ok=True)
            if not path.exists():
                path.touch()
        self.adk.copy.unlink()
        self.adk.wim.unlink()
        image = ElementTree.fromstring(
            '<WINDOWS><ARCH>9</ARCH><VERSION><BUILD>26100</BUILD></VERSION></WINDOWS>')
        with patch.object(pe, 'wim_info', return_value=image), patch.object(
            pe, 'boot_file_build', return_value='28000'
        ):
            code, output = self.preview('--dry-run', '--base', 'winre', '--winre', str(source))
        self.assertEqual(code, 0)
        self.assertIn('WinRE build 26100 differs from ADK boot media build 28000', output)
        self.assertIn('/Export-Image /Bootable', output)
        self.assertNotIn('WinPE-WMI.cab', output)

    def test_winre_uses_copy_and_retains_only_existing_wlan_support(self):
        source = self.root / 'Winre.wim'
        source.write_bytes(b'WinRE fixture')

        def assert_boot(mount):
            startup = (mount / 'Windows/System32/winpeshl.ini').read_text()
            self.assertNotIn('recenv.exe', startup)
            script = (mount / 'Waymark/prepare-pe.cmd').read_text()
            self.assertIn('start WlanSvc', script)

        calls = self.exercise_build(winre=source, assert_boot=assert_boot)
        self.assertEqual(calls, ['winre-media', 'mount', 'packages', 'commit', 'iso'])
        self.assertEqual(source.read_bytes(), b'WinRE fixture')

    def test_driver_servicing_failure_discards(self):
        folder = self.root / 'driver'
        folder.mkdir()
        self.assertEqual(self.exercise_build(fail='driver', drivers=[folder])[-2:],
                         ['driver', 'discard'])

    def test_driver_dism_arguments_follow_the_filtered_input(self):
        folder = self.root / 'complete driver set'
        folder.mkdir()
        inf = folder / 'selected.inf'
        inf.touch()
        for path, recursive in ((folder, True), (inf, False)):
            result = subprocess.CompletedProcess([], 3010, stdout='fixture output')
            with patch.object(pe.subprocess, 'run', return_value=result) as run:
                log = io.StringIO()
                log.name = self.root / 'LocalAppData/Waymark/Logs/PEBuilder/build.log'
                pe.run_step('driver', self.root / 'ISO output', self.adk, False, log, path)
            command = run.call_args.args[0]
            self.assertIn(f'/LogPath:{log.name.with_name("DISM.log")}', command)
            self.assertIn('/Add-Driver', command)
            self.assertIn(f'/Driver:{path}', command)
            self.assertEqual('/Recurse' in command, recursive)
            self.assertNotIn('/ForceUnsigned', command)

    def exercise_build(self, fail='', discard_fails=False, registered=True, assert_boot=None,
                       **options):
        calls = []

        def fake(step, location, _adk, _bootex, _log, package=None):
            calls.append(step)
            image = location / 'WinPE' / 'media' / 'sources'
            mount = location / 'WinPE' / 'mount'
            if step == 'copy':
                image.mkdir(parents=True)
                (image / 'boot.wim').touch()
                mount.mkdir()
            if step == 'winre-media':
                self.assertNotEqual(package, options['winre'])
                self.assertEqual(package.read_bytes(), b'WinRE fixture')
                self.assertTrue(image.parent.is_dir())
            if step == 'mount':
                (mount / 'Windows/System32').mkdir(parents=True)
                if options.get('winre'):
                    (mount / 'Windows/System32/winpeshl.ini').write_text('recenv.exe')
                    for name in ('net.exe', 'netsh.exe', 'wlansvc.dll', 'wlanapi.dll',
                                 'wlanhlp.dll', 'wlanmsm.dll', 'wlansec.dll'):
                        (mount / 'Windows/System32' / name).touch()
            if step == 'packages':
                return 'Package Identity : WinPE-WiFi-Package~31bf3856ad364e35~amd64~~10.0.26100.1'
            if step == 'driver':
                self.assertEqual(package, options['drivers'][0])
            if step == fail or (step == 'discard' and discard_fails):
                raise subprocess.CalledProcessError(9, step)
            if step == 'mounted':
                return f'Mount Dir : {mount}\n' if registered else 'No mounted images found.'
            if step == 'iso':
                startup = (mount / 'Windows/System32/winpeshl.ini').read_text()
                self.assertLess(startup.index('wpeinit.exe'), startup.index('Waymark-PE-x64.exe'))
                self.assertEqual((mount / 'Waymark' / pe.REQUIRED[0]).read_bytes(),
                                 self.files[pe.REQUIRED[0]])
                if assert_boot:
                    assert_boot(mount)
                (location / 'Waymark.iso').write_bytes(b'fake ISO fixture')

        if options.get('winre'):
            for name in ('etfsboot.com', 'efisys.bin'):
                (self.adk.oscdimg.parent / name).touch()
            self.adk.boot_media.mkdir(parents=True)
        local = self.root / 'LocalAppData'
        local.mkdir(exist_ok=True)
        with patch.object(pe, 'run_step', side_effect=fake), patch.object(pe.time, 'sleep'), patch.object(
            pe, 'local_appdata', return_value=local
        ):
            with pe.open_release(self.release) as reader:
                version, files = pe.verify_payload(reader)
                args = (self.adk, self.output, version, files, False)
                if discard_fails and registered:
                    with self.assertRaisesRegex(RuntimeError, 'Unmount-Image'):
                        pe.build(*args, **options)
                elif fail:
                    with self.assertRaises(subprocess.CalledProcessError):
                        pe.build(*args, **options)
                else:
                    pe.build(*args, **options)
        self.assertEqual(bool(list(self.output.glob('.waymark-pe-*'))), discard_fails and registered)
        self.assertEqual(list(self.output.rglob('*.log')), [])
        logs = list((local / 'Waymark/Logs/PEBuilder').glob('*/build.log'))
        self.assertTrue(logs)
        self.assertTrue(any(log.read_text(encoding='utf-8') for log in logs))
        self.assertEqual(bool(list(self.output.glob('*.iso'))), not fail)
        return calls

    def test_success(self):
        self.assertEqual(self.exercise_build(), ['copy', 'mount', 'package', 'package',
                                                'package', 'package', 'commit', 'iso'])

    def test_failure_during_mount_or_servicing_discards(self):
        for step in ('mount', 'package', 'commit'):
            with self.subTest(step=step):
                self.assertEqual(self.exercise_build(fail=step)[-1], 'discard')
                shutil.rmtree(self.output)

    def test_media_failure_after_commit(self):
        self.assertEqual(self.exercise_build(fail='iso')[-2:], ['commit', 'iso'])

    def test_discard_failure_preserves_registered_mount(self):
        self.assertEqual(self.exercise_build(fail='commit', discard_fails=True)[-4:],
                         ['discard', 'discard', 'discard', 'mounted'])

    def test_mount_failure_without_registration(self):
        self.assertEqual(
            self.exercise_build(fail='mount', discard_fails=True, registered=False)[-1], 'mounted')


class NativeBuilderListTests(unittest.TestCase):
    # The native WaymarkPEBuilder.exe refuses a kit whose payload.json names a file it does not know.
    def test_native_lists_match(self):
        import re
        source = (ROOT / 'src/pe_builder_core.hpp').read_text(encoding='utf-8')

        def native(function):
            body = re.search(function + r'\(\)\{static const std::vector<[^>]+>+ v\{(.*?)\};return v;\}', source, re.S)
            self.assertIsNotNone(body, function)
            return body.group(1)

        self.assertEqual(re.findall(r'L"([^"]+)"', native('requiredFiles')), list(pe.REQUIRED))
        self.assertEqual(re.findall(r'L"([^"]+)"', native('optionalFiles')), [pe.WAYSENSE, *pe.OPTIONAL])
        self.assertEqual(dict(re.findall(r'\{L"([^"]+)","([0-9a-f]{64})"\}', native('pawnioPins'))),
                         {pe.PAWNIO_FOLDER + name: sha for name, sha in pe.PAWNIO_PINS.items()})


if __name__ == '__main__':
    unittest.main()
