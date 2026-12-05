from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools'))
import stage_archive_engine as engine


class StageArchiveEngineTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.inputs = self.root / 'inputs'
        self.runtime = self.root / 'runtime'
        runtime_pins = {}
        for arch in ('X64', 'X86', 'ARM64'):
            dll = self.inputs / arch / '7z.dll'
            dll.parent.mkdir(parents=True)
            dll.write_bytes(f'synthetic archive engine for {arch}'.encode())
            runtime_pins[arch] = {'sha256': engine.digest(dll), 'bytes': dll.stat().st_size}
        # Use the shipped SDK and notice pins, but synthetic engine inputs.
        manifest = patch.dict(engine.MANIFEST, runtime=runtime_pins)
        manifest.start()
        self.addCleanup(manifest.stop)

    def test_postcopy_bytes_must_match_pin_even_if_source_changes(self):
        original_copy = engine.shutil.copy2

        def mutate_and_copy(source, destination):
            if Path(source).suffix == '.dll':
                Path(source).write_bytes(b'changed after preflight')
            return original_copy(source, destination)

        with patch.object(engine.shutil, 'copy2', side_effect=mutate_and_copy):
            with self.assertRaisesRegex(ValueError, 'dependency copy differs'):
                engine.stage(self.runtime, inputs=self.inputs)

    def test_verified_runtime_and_notices_only_reach_files(self):
        evidence = engine.stage(self.runtime, inputs=self.inputs)
        self.assertEqual([e['architecture'] for e in evidence], ['X64', 'X86'])
        self.assertEqual({p.name for p in self.runtime.iterdir()}, {'Apps'})
        self.assertEqual({p.name for p in (self.runtime/'Apps').iterdir()}, {'Files'})
        self.assertEqual(len(list(self.runtime.rglob('*.*'))), 8)
        for arch in ('X64', 'X86'):
            expected = engine.MANIFEST['runtime'][arch]
            folder = self.runtime/'Apps/Files'/arch/'Archive'
            self.assertEqual(engine.digest(folder/'7z.dll'), expected['sha256'])
            self.assertEqual(set(p.name for p in folder.iterdir()),
                             {'7z.dll', 'License.txt', 'readme.txt', 'SOURCE.txt'})

    def test_arm64_only_stages_the_native_engine_and_notices(self):
        evidence = engine.stage(self.runtime, inputs=self.inputs, architectures=('ARM64',))
        self.assertEqual([e['architecture'] for e in evidence], ['ARM64'])
        self.assertEqual({p.name for p in (self.runtime/'Apps/Files').iterdir()}, {'ARM64'})
        self.assertEqual(len(list(self.runtime.rglob('*.*'))), 4)

    def test_bad_input_rejected_before_candidate_is_changed(self):
        (self.inputs/'X64/7z.dll').write_bytes(b'wrong DLL')
        with self.assertRaisesRegex(ValueError, 'engine hash differs'):
            engine.stage(self.runtime, inputs=self.inputs)
        self.assertFalse(self.runtime.exists())

    def test_notice_tampering_rejected_before_candidate_is_changed(self):
        headers = self.root/'headers'
        engine.shutil.copytree(engine.HERE/'WaymarkFiles/third_party/7zip-26.06', headers)
        (headers/'License.txt').write_text('wrong license')
        with self.assertRaisesRegex(ValueError, 'SDK/notice hash differs'):
            engine.stage(self.runtime, inputs=self.inputs, headers=headers)
        self.assertFalse(self.runtime.exists())


if __name__ == '__main__':
    unittest.main()
