from pathlib import Path
import hashlib
import json
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/release'))
from public_drivers import filter_network, public_release


class PublicDriversTests(unittest.TestCase):
    def check_policy(self, approved):
        approved_files = {'driver.inf': b'fixture', 'LICENSE.txt': b'license fixture'}
        packages = [
            {'folder': 'X64/Intel-WiFi-24.80.0.2', 'licence':
             'Intel OBL Distribution (Commercial Use) License, accepted by the user on 22 Nov 2026',
             'files': [{'file': name, 'sha256': hashlib.sha256(data).hexdigest()} for name, data in approved_files.items()]},
            {'folder': 'X64/Intel-I211', 'catalog_signature_valid': True},
            {'folder': 'X86/Realtek', 'licence': 'Redistribution forbidden'},
        ]
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            network = root / 'Drivers/Network'
            for item in packages:
                path = network / item['folder']
                path.mkdir(parents=True)
                (path / 'driver.inf').write_bytes(b'fixture')
            (network / packages[0]['folder'] / 'LICENSE.txt').write_bytes(approved_files['LICENSE.txt'])
            (network / 'X64/unlisted').mkdir()
            (network / 'X64/unlisted/other.inf').write_bytes(b'unlisted')
            (network / packages[0]['folder'] / 'unlisted.sys').write_bytes(b'unlisted')
            metadata = network / 'PROVENANCE.json'
            metadata.write_text(json.dumps({'packages': packages}), encoding='utf-8')
            (network / 'COVERAGE.md').write_bytes(b'original coverage')
            baseline = {p: p.read_bytes() for p in root.rglob('*') if p.is_file()}
            self.assertFalse(public_release({}))
            self.assertEqual(filter_network(root, enabled=False), (set(), set()))
            self.assertEqual({p: p.read_bytes() for p in baseline}, baseline)

            self.assertTrue(public_release({'WAYMARK_PUBLIC_RELEASE': '1'}))
            folder = packages[0]['folder']
            if approved:
                package_path = network / folder / 'driver.inf'
                with patch.dict('public_drivers.APPROVED_PACKAGES',
                                {folder: {'driver.inf': '0' * 64}}):
                    with self.assertRaisesRegex(ValueError, 'manifest differs'):
                        filter_network(root, enabled=True)
                with patch.dict('public_drivers.APPROVED_PACKAGES',
                                {folder: {item['file']: item['sha256'] for item in packages[0]['files']}}):
                    package_path.write_bytes(b'tampered')
                    with self.assertRaisesRegex(ValueError, 'digest mismatch'):
                        filter_network(root, enabled=True)
                    package_path.write_bytes(b'fixture')
                    license_path = network / folder / 'LICENSE.txt'
                    license_path.write_bytes(b'tampered')
                    with self.assertRaisesRegex(ValueError, 'digest mismatch: LICENSE.txt'):
                        filter_network(root, enabled=True)
                    license_path.write_bytes(approved_files['LICENSE.txt'])
                    removed, changed = filter_network(root, enabled=True)
            else:
                with patch.dict('public_drivers.APPROVED_PACKAGES', {}, clear=True):
                    removed, changed = filter_network(root, enabled=True)
            expected_removed = {
                'Drivers/Network/X64/Intel-I211/driver.inf',
                'Drivers/Network/X86/Realtek/driver.inf',
                'Drivers/Network/X64/unlisted/other.inf',
                'Drivers/Network/X64/Intel-WiFi-24.80.0.2/unlisted.sys',
            }
            if not approved:
                expected_removed.update(f'Drivers/Network/{folder}/{name}' for name in approved_files)
            self.assertEqual(removed, expected_removed)
            self.assertEqual(changed, {'Drivers/Network/PROVENANCE.json', 'Drivers/Network/COVERAGE.md'})
            self.assertEqual(json.loads(metadata.read_text())['packages'], packages[:1] if approved else [])
            self.assertEqual((network / 'COVERAGE.md').read_text(),
                             '# Bundled network packages\n\n' + (f'- {folder}\n' if approved else 'No network driver packs are bundled. In WayNet, use Add drivers to load a vendor package.\n'))
            self.assertEqual({p.relative_to(network).as_posix() for p in network.rglob('*') if p.is_file()},
                             {'PROVENANCE.json', 'COVERAGE.md'} | ({f'{folder}/{name}' for name in approved_files} if approved else set()))

    def test_empty_approval_removes_all_driver_files(self):
        self.check_policy(approved=False)

    def test_empty_approval_writes_metadata_for_runtime_without_network(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            removed, changed = filter_network(root, enabled=True)
            self.assertEqual(removed, set())
            self.assertEqual(changed, {'Drivers/Network/PROVENANCE.json', 'Drivers/Network/COVERAGE.md'})
            self.assertEqual(json.loads((root / 'Drivers/Network/PROVENANCE.json').read_text())['packages'], [])

    def test_explicit_approval_keeps_exact_verified_package(self):
        self.check_policy(approved=True)


if __name__ == '__main__':
    unittest.main()
