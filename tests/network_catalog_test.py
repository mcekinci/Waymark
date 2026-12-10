import importlib.util
import json
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, Mock, patch

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("catalog", ROOT / "tools/prepare_network_driver_catalog.py")
catalog = importlib.util.module_from_spec(spec)
spec.loader.exec_module(catalog)
pe_spec = importlib.util.spec_from_file_location("pe_builder", ROOT / "tools/pe/build_waymark_pe.py")
pe_builder = importlib.util.module_from_spec(pe_spec)
pe_spec.loader.exec_module(pe_builder)


class CatalogTests(unittest.TestCase):
    def test_recorded_dialog(self):
        response = (ROOT / "tests/fixtures/network-catalog-dialog.txt").read_bytes()
        self.assertEqual(catalog.dialog_url(response),
                         "https://catalog.s.download.windowsupdate.com/c/msdownload/update/driver/drvs/2025/11/220110d4-57af-4395-ae5d-870f45dc933c_42dc2a7b96ad4e6c9a0011f3d0e4c98c50d6d20e.cab")

    def test_hosts_and_ambiguous_dialog(self):
        for url in ("http://catalog.s.download.windowsupdate.com/test.cab",
                    "https://download.windowsupdate.com.evil.test/test.cab",
                    "https://@download.windowsupdate.com/test.cab",
                    "https://download.windowsupdate.com:444/test.cab",
                    "https://download.windowsupdate.com/test.cab#fragment"):
            self.assertFalse(catalog.allowed_download(url))
        with self.assertRaises(ValueError):
            catalog.dialog_url(b"downloadInformation[0].files[0].url = 'https://evil.test/a.cab';")

    def test_shared_catalog_policy(self):
        for line in (ROOT / "tests/fixtures/network-catalog-policy.tsv").read_text().splitlines():
            if line.startswith("#"):
                continue
            kind, expected, value = line.split("\t")
            actual = (catalog.allowed_download(value) if kind == "url"
                      else catalog.accepted_status(int(value)))
            self.assertEqual(actual, expected == "1", value)

    def test_unverified_candidate_is_hidden(self):
        row = {"verified": False, "architecture": "X64", "windows": [11],
               "hardware_ids": [r"PCI\VEN_8086&DEV_1234"]}
        self.assertEqual(catalog.matching([row], "X64", 11, row["hardware_ids"]), [])

    def test_http_client_identifier(self):
        url = catalog.CATALOG + "/DownloadDialog.aspx"
        opener = MagicMock()
        header = catalog.urllib.request.build_opener().addheaders[0][0]
        opener.addheaders = [(header, "Python-urllib/3")]
        response = opener.open.return_value.__enter__.return_value
        response.status = 200
        response.geturl.return_value = url
        response.headers.get.return_value = None
        response.read1.side_effect = [b"fixture", b""]
        with patch.object(catalog.urllib.request, "build_opener", return_value=opener):
            self.assertEqual(catalog.fetch(url, 10, version="1.2.3"), b"fixture")
        self.assertEqual(opener.addheaders, [(header, "Waymark/1.2.3")])

    def test_exact_matching_preserves_subsystem(self):
        rows = [{"architecture": "X64", "windows": [10, 11],
                 "hardware_ids": [r"PCI\VEN_8086&DEV_1234&SUBSYS_00018086"]}]
        self.assertEqual(catalog.matching(rows, "X64", 11, [r"pci\ven_8086&dev_1234&subsys_00018086"]), rows)
        self.assertEqual(catalog.matching(rows, "X64", 11, [r"PCI\VEN_8086&DEV_1234"]), [])

    def test_bad_signature_stops_before_expansion(self):
        with tempfile.TemporaryDirectory() as directory:
            cabinet = Path(directory) / "package.cab"
            cabinet.write_bytes(b"fixture")
            expand = Mock()
            with self.assertRaisesRegex(ValueError, "Microsoft signature"):
                catalog.extract_verified(cabinet, Path(directory) / "staged",
                                         {"archive_sha256": catalog.sha(cabinet)},
                                         verify=lambda _: False, expand=expand)
            expand.assert_not_called()

    def test_refresh_reuses_a_verified_package_in_either_root(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            fallback = root / "local"
            current = root / "portable"
            current.mkdir()
            update = {"folder": "X64/fixture", "archive_sha256": "a" * 64}
            target = fallback / "X64" / ("Catalog-fixture-" + "a" * 12)
            target.mkdir(parents=True)
            inf = target / "model.inf"
            inf.write_bytes(b"fixture")
            record = {"origin": "catalog", "archive_sha256": update["archive_sha256"],
                      "files": [{"name": inf.name, "sha256": catalog.sha(inf)}]}
            (target / "PROVENANCE.json").write_text(json.dumps(record))
            with patch.object(catalog, "resolve") as resolve:
                catalog.build_catalog([update], current, version="1.0", cancel=lambda: False,
                                      other_roots=(fallback,))
            resolve.assert_not_called()

    def test_pe_discovers_completed_x64_catalog_packages(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            owner = root / "portable" / "Waymark.exe"
            local = root / "local"
            accepted = (
                owner.parent / "Waymark-Data/Drivers/Network/X64/Catalog-portable",
                local / "Waymark/Drivers/Network/X64/Catalog-local",
            )
            for folder in (*accepted, local / "Waymark/Drivers/Network/X86/Catalog-32"):
                folder.mkdir(parents=True)
                (folder / "PROVENANCE.json").write_text('{"origin":"catalog"}')
            (accepted[1].parent / "Catalog-incomplete").mkdir()
            with patch.dict(os.environ, {"WAYMARK_OWNER_EXE": str(owner), "LOCALAPPDATA": str(local)}):
                sources = list(pe_builder.catalog_sources(owner.parent))
            self.assertEqual(set(map(Path, sources)), set(accepted))
            self.assertEqual(len(sources), 2)

    def test_extracted_network_class_and_models_are_required(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cabinet = root / "sample.cab"
            cabinet.write_bytes(b"fixture")
            expected = r"PCI\VEN_8086&DEV_1234&SUBSYS_00018086"
            row = {"archive_sha256": catalog.sha(cabinet), "hardware_ids": [expected]}

            def expand_wrong(_cabinet, output):
                (output / "device.inf").write_text("[Version]\nClass = Net\n[Manufacturer]\n%m% = Models\n[Models]\n"
                                                   r"%model% = Install,PCI\VEN_8086&DEV_1234")

            def expand_right(_cabinet, output):
                (output / "device.inf").write_bytes(
                    ("[Version]\r\nClass = Net\r\n[Manufacturer]\r\n%m% = Models\r\n[Models]\r\n%model% = Install,"
                     + expected + "\r\n").encode())

            catalog.extract_verified(cabinet, root / "valid", row,
                                     verify=lambda _: True, expand=expand_right)
            with self.assertRaisesRegex(ValueError, "expected network INF"):
                catalog.extract_verified(cabinet, root / "staged", row,
                                         verify=lambda _: True, expand=expand_wrong)

    def test_only_declared_model_sections_give_expected_ids(self):
        # BCM43xx 7.35.275.2: a mistyped ID sits in [BROADCOM.NTamd64], which [Manufacturer] never declares.
        text = ("[Version]\nClass = Net\n[Manufacturer]\n%V% = BROADCOM, NTx86.6.2, NTamd64.6.2\n"
                "[BROADCOM.NTamd64.6.2]\n%d% = Install, PCI\\VEN_14E4&DEV_4365&SUBSYS_804A103C ; note\n"
                "[BROADCOM.NTx86.6.2]\n%d% = Install, PCI\\VEN_14E4&DEV_4365&SUBSYS_00000001\n"
                "[BROADCOM.NTamd64]\n%d% = Install, PCI\\VEN_14E4&DEV_4365&SUBSYS_804A4103C\n"
                "[Strings]\nV = \"x = y, PCI\\VEN_FFFF\"\n")
        self.assertEqual(catalog.declared_models(text, "X64"), {r"PCI\VEN_14E4&DEV_4365&SUBSYS_804A103C"})
        self.assertEqual(catalog.declared_models(text, "X86"), {r"PCI\VEN_14E4&DEV_4365&SUBSYS_00000001"})
        self.assertEqual(len(catalog.declared_models(text)), 2)

    def test_roots_are_resolved_again(self):
        local = Path(r"C:\profile")
        for drive in ("D:", "P:"):
            owner = Path(drive + r"\Waymark.exe")
            usb, fallback = catalog.pack_roots(owner, local)
            self.assertEqual(usb, owner.parent / "Waymark-Data/Drivers/Network")
            self.assertEqual(catalog.write_root(usb, fallback, lambda _: True), usb)
            self.assertEqual(catalog.write_root(usb, fallback, lambda p: p == fallback), fallback)
        self.assertEqual(catalog.pack_roots(None, local), (None, fallback))


if __name__ == "__main__":
    unittest.main()
