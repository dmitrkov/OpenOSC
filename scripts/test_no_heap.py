#!/usr/bin/env python3
"""Checks that the linked ZT703S application has no C heap (fork #46):

    python scripts/test_no_heap.py [.pio/build/firmware/firmware.elf]

The firmware allocates from LVGL's pool only. newlib's printf and libstdc++'s operator delete still link
malloc, and malloc asks _sbrk for memory. libnosys's _sbrk hands out what follows the linker's `end`, with no
limit: in this image that is the first address past SRAM4, so a first malloc was a bus fault with no word of
why. The application has its own _sbrk, which ends the run with a record (src/application/heap_guard.cpp),
and its linker script has no `end` for another _sbrk to start from. Fails when either came back.
"""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import test_stack_budget as image

LIBRARY_SBRK = "libnosys.a(sbrk.o)"


def problems(names, linked):
    """names: the image's symbols; linked: its map. What gives the image a heap that has no memory."""
    found = []
    if LIBRARY_SBRK in linked:
        found.append(f"{LIBRARY_SBRK} is linked: malloc would get memory that does not exist; "
                     "the application's own _sbrk (heap_guard.cpp) must take its place")
    for name in ("end", "_end"):
        if name in names:
            found.append(f"the image defines `{name}`: a library _sbrk could start a heap there; "
                         "ld/application.ld must not provide it")
    if "_malloc_r" in names and "_sbrk" not in names:
        found.append("malloc is linked without any _sbrk")
    return found


def main():
    elf = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / ".pio/build/firmware/firmware.elf"
    linked = elf.with_suffix(".map")
    if not elf.exists() or not linked.exists():
        raise SystemExit(f"{elf} or its map not found: build it first (pio run -e firmware)")
    names = image.symbols(elf, "-g")  # Global: a file's own static called `end` is no heap start.
    if "_sdecode_workspace" not in names:  # ld/application.ld's alone: Recovery keeps its `end`.
        raise SystemExit(f"{elf} has no _sdecode_workspace: not the application's image")
    found = problems(names, linked.read_text(encoding="utf-8", errors="replace"))
    for problem in found:
        print("FAILED:", problem)
    if not found:
        print("no C heap: malloc " + ("linked, behind the application's _sbrk" if "_malloc_r" in names else "not linked"))
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
