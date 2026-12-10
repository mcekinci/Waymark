import hashlib
import tempfile
import unittest
from pathlib import Path
from zipfile import ZipFile, ZipInfo

HERE = Path(__file__).resolve().parents[1]
import sys
sys.path.insert(0, str(HERE / 'tools/release'))
import public_seed as seed


def sha(data):
    return hashlib.sha256(data).hexdigest()


class PublicSeed(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.files = {'A/one.dll': b'one', 'B/two.bin': b'two'}

    def tearDown(self):
        self.temp.cleanup()

    def build(self, entries, seed_number=7, manifest_files=None):
        path = self.root / 'seed.zip'
        path.unlink(missing_ok=True)
        with ZipFile(path, 'w') as z:
            z.comment = f'Waymark public seed {seed_number}'.encode()
            for name, data in entries:
                z.writestr(ZipInfo(name), data)
        files = manifest_files if manifest_files is not None else self.files
        manifest = {'schema': 1, 'seed': 7, 'asset_sha256': sha(path.read_bytes()),
                    'files': [{'path': n, 'sha256': sha(d), 'bytes': len(d)} for n, d in files.items()]}
        return path, manifest

    def test_accepts_and_extracts(self):
        path, manifest = self.build(self.files.items())
        out = seed.verify(path, manifest, self.root / 'out')
        self.assertEqual((out / 'B/two.bin').read_bytes(), b'two')

    def test_rejects_each_bad_seed_before_writing(self):
        cases = {
            'missing': list(self.files.items())[:1],
            'extra': [*self.files.items(), ('C/three.txt', b'3')],
            'changed': [('A/one.dll', b'ONE'), ('B/two.bin', b'two')],
            'duplicate': [*self.files.items(), ('a/ONE.dll', b'one')],
            'traversal': [('../one.dll', b'one'), ('B/two.bin', b'two')],
            'absolute': [('/A/one.dll', b'one'), ('B/two.bin', b'two')],
        }
        for label, entries in cases.items():
            with self.subTest(label):
                path, manifest = self.build(entries)
                with self.assertRaises(ValueError):
                    seed.verify(path, manifest, self.root / 'out')
                self.assertFalse((self.root / 'out').exists())

    def test_rejects_wrong_seed_version_and_changed_zip(self):
        path, manifest = self.build(self.files.items(), seed_number=6)
        with self.assertRaisesRegex(ValueError, 'another seed'):
            seed.verify(path, manifest, self.root / 'out')
        path, manifest = self.build(self.files.items())
        manifest['asset_sha256'] = '0' * 64
        with self.assertRaisesRegex(ValueError, 'pinned SHA-256'):
            seed.verify(path, manifest, self.root / 'out')

    def test_pinned_manifest_matches_the_repo_pins(self):
        manifest = seed.load()
        pins = {path: expected for path, (_, expected, _, _) in seed.inputs().items()}
        self.assertEqual({e['path']: e['sha256'] for e in manifest['files']}, pins)


if __name__ == '__main__':
    unittest.main()
