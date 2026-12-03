import importlib.util
import json
import pathlib
import tempfile
import unittest
import urllib.request
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "folio_ext", ROOT / "extensions" / "folio-ext.py"
)
folio_ext = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(folio_ext)


def make_vsix(path, extra=(), manifest=None):
    manifest = manifest or {"publisher": "pub", "name": "ext", "version": "1"}
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("extension/package.json", json.dumps(manifest))
        for name, data in extra:
            archive.writestr(name, data)


class ExtensionTrustTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.temp.name)
        self.old_base = folio_ext.BASE
        folio_ext.BASE = self.root / "extensions"

    def tearDown(self):
        folio_ext.BASE = self.old_base
        self.temp.cleanup()

    def test_redirect_and_url_validation(self):
        folio_ext.validate_open_vsx_url("https://open-vsx.org/api/x")
        for url in (
            "http://open-vsx.org/api/x",
            "https://evil.example/api/x",
            "https://user@open-vsx.org/api/x",
            "https://open-vsx.org:444/api/x",
        ):
            with self.assertRaises(ValueError):
                folio_ext.validate_open_vsx_url(url)

        handler = folio_ext.ValidatingRedirectHandler()
        request = urllib.request.Request("https://open-vsx.org/api/x")
        with self.assertRaises(ValueError):
            handler.redirect_request(
                request, None, 302, "Found", {}, "https://evil.example/x"
            )

    def test_install_and_no_replace(self):
        vsix = self.root / "ext.vsix"
        make_vsix(vsix, [("extension/readme.txt", "hello")])
        folio_ext.install(str(vsix))
        installed = folio_ext.BASE / "pub.ext"
        self.assertEqual((installed / "readme.txt").read_text(), "hello")
        with self.assertRaises(ValueError):
            folio_ext.install(str(vsix))
        self.assertEqual((installed / "readme.txt").read_text(), "hello")

    def test_unsafe_entries_and_actual_budget(self):
        cases = [
            [("extension/../escape", "x")],
            [("extension/duplicate", "x"), ("extension/duplicate", "y")],
        ]
        for index, extra in enumerate(cases):
            vsix = self.root / f"bad{index}.vsix"
            make_vsix(vsix, extra)
            with self.assertRaises(ValueError):
                folio_ext.install(str(vsix))

        vsix = self.root / "symlink.vsix"
        with zipfile.ZipFile(vsix, "w") as archive:
            archive.writestr(
                "extension/package.json",
                json.dumps({"publisher": "pub", "name": "link"}),
            )
            info = zipfile.ZipInfo("extension/link")
            info.external_attr = 0o120777 << 16
            archive.writestr(info, "/etc/passwd")
        with self.assertRaises(ValueError):
            folio_ext.install(str(vsix))

        vsix = self.root / "large.vsix"
        make_vsix(vsix, [("extension/big.bin", b"x" * 4096)])
        old_limit = folio_ext.LIMIT
        folio_ext.LIMIT = 1024
        try:
            with self.assertRaises(ValueError):
                folio_ext.install(str(vsix))
        finally:
            folio_ext.LIMIT = old_limit


if __name__ == "__main__":
    unittest.main()
