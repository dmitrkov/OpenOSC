import gzip
from io import BytesIO
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from urllib.error import HTTPError, URLError

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import build_firmware as fw


class PanelBundle(unittest.TestCase):
    panel = gzip.compress(b"<!doctype html><html><title>OpenOSC Panel</title></html>")

    def test_downloads_latest_or_tag_without_recompressing(self):
        with TemporaryDirectory() as directory:
            output = Path(directory)
            asset = output / fw.PANEL_ASSET
            previous = None
            for tag, route in ((None, "latest/download"), ("v0.31.0", "download/v0.31.0")):
                with self.subTest(tag=tag), patch.object(fw, "urlopen", return_value=BytesIO(self.panel)) as fetch:
                    self.assertEqual(fw.download_panel(output, tag), self.panel)
                    fetch.assert_called_once_with(f"{fw.PANEL_RELEASES}/{route}/{fw.PANEL_ASSET}", timeout=30)
                    self.assertEqual(asset.read_bytes(), self.panel)
                    current = asset.stat()
                    if previous is not None:
                        self.assertEqual((current.st_ino, current.st_mtime_ns), (previous.st_ino, previous.st_mtime_ns))
                    previous = current

    def test_failed_download_cannot_reuse_or_replace_a_previous_bundle(self):
        malformed = (b"<html>Not a gzip response</html>", gzip.compress(b"not HTML"),
                     self.panel[:-3], b"x" * (fw.PANEL_SIZE_LIMIT + 1))
        with TemporaryDirectory() as directory:
            output = Path(directory)
            asset = output / fw.PANEL_ASSET
            asset.write_bytes(self.panel)
            for data in malformed:
                with patch.object(fw, "urlopen", return_value=BytesIO(data)), self.assertRaises(ValueError):
                    fw.download_panel(output)
                self.assertEqual(asset.read_bytes(), self.panel)
            with patch.object(fw, "urlopen", side_effect=URLError("unreachable")), self.assertRaises(URLError):
                fw.download_panel(output)
            self.assertEqual(asset.read_bytes(), self.panel)
            missing = HTTPError(fw.PANEL_RELEASES, 404, "Not Found", {}, None)
            with patch.object(fw, "urlopen", side_effect=missing), self.assertRaisesRegex(ValueError, "starting with v0.31.0"):
                fw.download_panel(output, "v0.30.0")
            self.assertEqual(asset.read_bytes(), self.panel)

    def test_packaging_checks_that_the_current_bundle_was_linked(self):
        with TemporaryDirectory() as directory, patch.object(fw, "ROOT", Path(directory)):
            build = Path(directory)
            output = build / "output"
            for environment in (fw.PANEL_APP, fw.RECOVERY):
                path = build / environment
                path.mkdir()
                (path / "partitions.bin").write_bytes(b"partition table")
            (build / fw.RECOVERY / "bootloader.bin").write_bytes(b"bootloader")
            with patch.object(fw, "esp_image", side_effect=(b"stale build", b"recovery")):
                with self.assertRaisesRegex(ValueError, "downloaded OpenOSC Panel bundle is missing"):
                    fw.package(build, output, "0.23.4", fw.PANEL_APP, panel=self.panel)
            self.assertFalse(output.exists())
            with patch.object(fw, "esp_image", side_effect=(b"application" + self.panel, b"recovery")):
                usb, ota, recovery = fw.package(build, output, "0.23.4", fw.PANEL_APP, panel=self.panel)
            self.assertIn(self.panel, usb.read_bytes())
            self.assertIn(self.panel, ota.read_bytes())
            self.assertNotIn(self.panel, recovery.read_bytes())


class Version(unittest.TestCase):
    class Built(Exception):
        pass

    def build(self, version):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "VERSION").write_text(version + "\n", encoding="ascii")
            with patch.object(fw, "ROOT", root), patch.object(sys, "argv", ["build_firmware.py"]), \
                 patch.object(fw.subprocess, "run", side_effect=self.Built), patch("sys.stderr"):
                fw.main()

    def test_accepts_the_upstream_version_and_the_fork_suffix(self):
        for version in ("0.23.17", "0.23.17-dk.1", "1.0.0-dk.12"):
            with self.subTest(version=version), self.assertRaises(self.Built):
                self.build(version)

    def test_rejects_any_other_suffix(self):
        for version in ("0.23.17-beta", "0.23.17-dk", "0.23.17-dk.", "0.23.17-dk.1x", "0.23"):
            with self.subTest(version=version), self.assertRaises(SystemExit):
                self.build(version)


if __name__ == "__main__":
    unittest.main()
