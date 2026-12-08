#!/usr/bin/env python3
"""Checks that the linked ZT703S images have no C heap (fork #46, #61):

    python scripts/test_no_heap.py [image.elf ...]

Without arguments: the application's and Recovery's (.pio/build/firmware, .pio/build/recovery).

Neither image allocates from a C heap: the application has LVGL's pool only, Recovery has none. newlib's
printf (and, in the application, libstdc++'s operator delete) still links malloc, and malloc asks _sbrk for
memory. libnosys's _sbrk hands out what follows the linker's `end`, with no limit: in the application that
was the first address past SRAM4 (a first malloc was a bus fault with no word of why), in Recovery the DTCM
under the stack (the two would have met with no fault at all). Both images have their own _sbrk, which ends
the run with a record (src/platform/heap_guard.cpp), and their linker scripts have no `end` for another
_sbrk to start from. Fails when either came back.
"""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import test_stack_budget as image

LIBRARY_SBRK = "libnosys.a(sbrk.o)"


def images(arguments):
    """The images to check: the ones named, else the application's and Recovery's own builds."""
    if arguments:
        return [Path(argument) for argument in arguments]
    return [ROOT / ".pio/build" / name / "firmware.elf" for name in ("firmware", "recovery")]


def problems(names, linked):
    """names: the image's symbols; linked: its map. What gives the image a heap that has no memory of its own."""
    found = []
    if LIBRARY_SBRK in linked:
        found.append(f"{LIBRARY_SBRK} is linked: malloc would get memory that is not a heap's; "
                     "the image's own _sbrk (heap_guard.cpp) must take its place")
    for name in ("end", "_end"):
        if name in names:
            found.append(f"the image defines `{name}`: a library _sbrk could start a heap there; "
                         "its linker script must not provide it")
    if "_malloc_r" in names and "_sbrk" not in names:
        found.append("malloc is linked without any _sbrk")
    return found


def main():
    failed = False
    for elf in images(sys.argv[1:]):
        linked = elf.with_suffix(".map")
        if not elf.exists() or not linked.exists():
            raise SystemExit(f"{elf} or its map not found: build it first (pio run -e firmware -e recovery)")
        names = image.symbols(elf, "-g")  # Global: a file's own static called `end` is no heap start.
        found = problems(names, linked.read_text(encoding="utf-8", errors="replace"))
        for problem in found:
            print(f"FAILED: {elf.parent.name}: {problem}")
        if not found:
            print(f"{elf.parent.name}: no C heap: malloc "
                  + ("linked, behind the image's own _sbrk" if "_malloc_r" in names else "not linked"))
        failed = failed or bool(found)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
