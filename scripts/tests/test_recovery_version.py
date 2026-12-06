from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import recovery_version as rv


def image(version: bytes, at: int = 0x2c0) -> bytes:
    """A Recovery image with the record (src/main.cpp) at `at`: the marker words, the version in 32 bytes."""
    data = bytearray(b"\xff" * 4096)
    record = struct.pack("<4I", *rv.marker()) + version.ljust(rv.VERSION_BYTES, b"\0")[:rv.VERSION_BYTES]
    data[at:at + len(record)] = record
    return bytes(data)


class RecoveryVersion(unittest.TestCase):
    def test_marker_comes_from_the_firmware_header(self):
        self.assertEqual(rv.marker()[0], 0x5243534F)  # "OSCR", as RecoveryInfo::Marker
        self.assertEqual(len(rv.marker()), 4)
        self.assertEqual(rv.VERSION_BYTES, 32)

    def test_reads_the_version(self):
        self.assertEqual(rv.read(image(b"0.23.18-dk.3")), "0.23.18-dk.3")

    def test_no_record_or_no_terminator_is_none(self):
        self.assertIsNone(rv.read(b"\xff" * 4096))
        self.assertIsNone(rv.read(image(b"x" * 32)))
        self.assertIsNone(rv.read(image(b"0.23\x01")))
        self.assertIsNone(rv.read(image(b'0.23"3')))

    def test_only_a_word_aligned_record_counts_as_the_firmware_scans(self):
        self.assertIsNone(rv.read(image(b"0.23.18-dk.3", at=0x2c1)))
        self.assertEqual(rv.read(image(b"0.23.18-dk.3", at=0x2c4)), "0.23.18-dk.3")

    def test_check_accepts_the_matching_version_and_rejects_others(self):
        rv.check(image(b"0.23.18-dk.3"), "0.23.18-dk.3")
        with self.assertRaisesRegex(ValueError, "0.23.18-dk.2"):
            rv.check(image(b"0.23.18-dk.2"), "0.23.18-dk.3")
        with self.assertRaisesRegex(ValueError, "no version"):
            rv.check(b"\xff" * 4096, "0.23.18-dk.3")


if __name__ == "__main__":
    unittest.main()
