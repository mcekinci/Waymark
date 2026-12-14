"""The Waymark PE file list that release staging writes for the PE Builder inside Waymark."""
import ast
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

TOOLS = Path(__file__).resolve().parents[1] / 'tools'
sys.path[:0] = [str(TOOLS / 'release'), str(TOOLS)]
import pe_payload  # noqa: E402
from launch_catalog import MAGIC, SIZE, seal, slot  # noqa: E402


class PePayloadTest(unittest.TestCase):
    def runtime(self, root, pawnio=False):
        for name in {pe_payload.source(n) for n in pe_payload.required()}:
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(name.encode())
        if pawnio:
            for name in pe_payload.pawnio():
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_bytes(b'not the pinned file')

    def test_lists_come_from_the_builder_source(self):
        self.assertIn('WaymarkPE.exe', pe_payload.required())
        self.assertIn('Apps/Support/X64/WaymarkWaySense.exe', pe_payload.optional())
        self.assertEqual(len(pe_payload.pawnio()), 8)

    def test_written_list_hashes_the_runtime_files(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            self.runtime(root)
            data = json.loads((root / pe_payload.write(root, '0.9.8.5')).read_text(encoding='utf-8'))
            self.assertEqual(data['version'], '0.9.8.5')
            self.assertEqual(set(data['files']), set(pe_payload.required()))
            hub = hashlib.sha256(pe_payload.HUB.encode()).hexdigest()
            self.assertEqual(data['files']['WaymarkPE.exe'], hub)
            self.assertEqual(data['files']['Waymark-PE-x64.exe'], hub)

    def test_stage_pins_the_manifest_before_sealing_the_launcher_catalog(self):
        # stage.py executes release staging at import time. Run only its PE staging function.
        source = TOOLS / 'release' / 'stage.py'
        tree = ast.parse(source.read_text(encoding='utf-8'))
        function = next(node for node in tree.body
                        if isinstance(node, ast.FunctionDef) and node.name == 'stage_pe_payload')
        scope = dict(hashlib=hashlib, json=json, pe_payload=pe_payload, SIZE=SIZE, slot=slot)
        exec(compile(ast.Module(body=[function], type_ignores=[]), str(source), 'exec'), scope)
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            self.runtime(root)
            hub = root / pe_payload.HUB
            hub.write_bytes(b'hub' + MAGIC.ljust(SIZE, b'\0') + b'code')
            marker = b'WAYMARK-PE-MANIFEST-SHA256\n'
            builder = root / pe_payload.BUILDER
            builder.write_bytes(b'builder' + MAGIC.ljust(SIZE, b'\0') + marker + b'0' * 64)
            manifest = root / scope['stage_pe_payload'](root, '0.9.9')
            seal(root, launchers={pe_payload.BUILDER, pe_payload.HUB})
            seal(root, launchers={pe_payload.BUILDER, pe_payload.HUB}, verify=True)
            final = builder.read_bytes()
            offset = slot(final)
            catalog = final[offset:offset + SIZE]
            pin = hashlib.sha256(manifest.read_bytes()).hexdigest().encode('ascii')
            self.assertIn(marker + pin, final)
            builder_sha = hashlib.sha256(final[:offset] + final[offset + SIZE:]).hexdigest()
            builder_name = pe_payload.BUILDER.replace("/", "\\")
            self.assertIn(f'{builder_name}\t{builder_sha}\t{offset}\n'.encode(), catalog)
            data = json.loads(manifest.read_bytes())
            self.assertEqual(data['files']['WaymarkPE.exe'], hashlib.sha256(b'hubcode').hexdigest())
            self.assertEqual(hub.read_bytes()[3:3 + SIZE], catalog)

    def test_missing_required_file_is_refused(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            self.runtime(root)
            (root / 'LICENSE').unlink()
            with self.assertRaisesRegex(ValueError, 'LICENSE'):
                pe_payload.write(root, '0.9.8.5')

    def test_pawnio_must_match_its_pins(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            self.runtime(root, pawnio=True)
            with self.assertRaisesRegex(ValueError, 'pin'):
                pe_payload.write(root, '0.9.8.5')


if __name__ == '__main__':
    unittest.main()
