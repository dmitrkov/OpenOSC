from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import test_no_heap as heap

# A line of the map's "Archive member included to satisfy reference by file (symbol)" list.
LIBRARY = "/lib/thumb/v7e-m+dp/hard/libnosys.a(sbrk.o)\n    libc_nano.a(libc_a-sbrkr.o) (_sbrk)\n"
OWN = "/lib/thumb/v7e-m+dp/hard/libc_nano.a(libc_a-sbrkr.o)\n    libc_nano.a(libc_a-mallocr.o) (_sbrk_r)\n"


class NoHeapTest(unittest.TestCase):
    def test_the_application_sbrk_behind_malloc_is_clean(self):
        self.assertEqual([], heap.problems({"_malloc_r": 1, "_sbrk": 2, "_estack": 3}, OWN))

    def test_an_image_without_malloc_is_clean(self):
        self.assertEqual([], heap.problems({"_estack": 3}, ""))

    def test_the_library_sbrk_is_reported(self):
        found = heap.problems({"_malloc_r": 1, "_sbrk": 2}, OWN + LIBRARY)
        self.assertEqual(1, len(found))
        self.assertIn("libnosys.a(sbrk.o)", found[0])

    def test_a_heap_start_symbol_is_reported(self):
        self.assertEqual(2, len(heap.problems({"end": 0x38008000, "_end": 0x38008000}, OWN)))

    def test_malloc_without_any_sbrk_is_reported(self):
        self.assertEqual(1, len(heap.problems({"_malloc_r": 1}, OWN)))

    def test_the_application_and_recovery_are_checked_by_default(self):
        build = heap.ROOT / ".pio/build"
        self.assertEqual([build / "firmware/firmware.elf", build / "recovery/firmware.elf"], heap.images([]))

    def test_named_images_replace_the_default_ones(self):
        self.assertEqual([Path("a.elf"), Path("b.elf")], heap.images(["a.elf", "b.elf"]))


if __name__ == "__main__":
    unittest.main()
