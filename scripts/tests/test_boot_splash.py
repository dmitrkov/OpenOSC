from pathlib import Path
import re
import sys
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import boot_splash


def unpack(palette, commands):
    """The decoder of src/display/boot_splash.cpp (boot_splash::draw), in Python."""
    frame, at = [], 0
    while at < len(commands):
        command = commands[at]
        at += 1
        count = (command & 0x3f) + 1
        if command & 0x80:
            for _ in range(count):
                frame.append(frame[len(frame) - boot_splash.WIDTH])
        elif command & 0x40:
            frame.extend([palette[commands[at]]] * count)
            at += 1
        else:
            frame.extend(palette[index] for index in commands[at:at + count])
            at += count
    return frame


class BootSplash(unittest.TestCase):
    def test_packed_logo_decodes_to_the_full_screen(self):
        pixels = boot_splash.compose(ROOT / "config" / "boot_splash")
        self.assertEqual(len(pixels), boot_splash.WIDTH * boot_splash.HEIGHT)
        self.assertEqual(unpack(*boot_splash.pack(pixels)), pixels)

    # Every image, the application's too, gets only the logo: no names to draw (fork #28).
    def test_header_holds_the_logo_only(self):
        with TemporaryDirectory() as directory:
            header = Path(directory) / "boot_splash_images.hpp"
            boot_splash.generate(ROOT, header)
            text = header.read_text(encoding="utf-8")
        self.assertIn("inline constexpr Image Splash{", text)
        self.assertIsNone(re.search(r"Credit", text))


if __name__ == "__main__":
    unittest.main()
