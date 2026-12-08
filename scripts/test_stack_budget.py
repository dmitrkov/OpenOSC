#!/usr/bin/env python3
"""Checks the stack budget of the ZT703S application after it is linked (scripts/stack_budget.py):

    python scripts/test_stack_budget.py [.pio/build/firmware/firmware.elf]

Prints the deepest chain from main, the interrupts' share and the margin above StackGuard, and fails
when the margin is below the reserve or a table of stack_budget.py no longer matches the image.
"""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import stack_budget as sb


def tool(name):
    packages = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio")) / "packages"
    for folder in sorted(packages.glob("toolchain-gccarmnoneeabi*")):
        for candidate in (folder / "bin" / name, folder / "bin" / (name + ".exe")):
            if candidate.exists():
                return str(candidate)
    found = shutil.which(name)
    if not found:
        raise SystemExit(f"{name} not found: build the firmware with PlatformIO first")
    return found


def symbols(elf, *options):
    """Name to address, as nm lists them; options: nm's own (-g: the global ones only)."""
    out = subprocess.run([tool("arm-none-eabi-nm"), *options, str(elf)], capture_output=True, text=True, check=True).stdout
    table = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            table[parts[2]] = int(parts[0], 16)
    return table


def guard_bytes():
    header = (ROOT / "include/openosc/platform/stack_guard.hpp").read_text(encoding="utf-8")
    words = re.search(r"\bWords\s*=\s*(\d+)\s*;", header)
    if not words:
        raise SystemExit("StackGuard::Words is no plain number in stack_guard.hpp any more: teach this script to read it")
    return 4 * int(words.group(1))


def attached():
    """Every interrupt the application's sources give a priority (Recovery is another image)."""
    found = {}
    for path in sorted((ROOT / "src").rglob("*.cpp")):
        if not path.relative_to(ROOT / "src").as_posix().startswith("recovery/"):
            found.update(sb.attached(path.read_text(encoding="utf-8", errors="replace")))
    return found


def main():
    elf = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / ".pio/build/firmware/firmware.elf"
    if not elf.exists():
        raise SystemExit(f"{elf} not found: build it first (pio run -e firmware)")
    listing = subprocess.run([tool("arm-none-eabi-objdump"), "-d", "--no-show-raw-insn", "-C", str(elf)],
                             capture_output=True, text=True, check=True).stdout
    table = symbols(elf)
    if "_estack" not in table or "_ebss" not in table:
        raise SystemExit(f"{elf} has no _estack or _ebss: not the application's image")
    graph = sb.Graph(listing)
    report = sb.budget(graph, stack=table["_estack"] - table["_ebss"], guard=guard_bytes(), root=sb.ROOT,
                       handlers=sb.INTERRUPTS, indirect=sb.INDIRECT)
    problems = sb.problems(report, sb.RESERVE)
    sources = attached()
    for irq in sorted(set(sources) | set(sb.ATTACHED)):
        if sources.get(irq) != sb.ATTACHED.get(irq):
            problems.append(f"{irq}: priority {sources.get(irq)} in src/, {sb.ATTACHED.get(irq)} in stack_budget.ATTACHED: "
                            "bring INTERRUPTS and ATTACHED up to date")
    print(f"stack {report.stack} (_ebss {table['_ebss']:#x} to _estack {table['_estack']:#x}), guard {report.guard}")
    print(f"deepest chain from main {report.chain}:")
    for name in report.path:
        if graph.frames[name] >= 64:
            marks = (" [calls through a pointer]" if graph.indirect[name] else "") + (" [cycle]" if name in graph.cycles else "")
            print(f"  {graph.frames[name]:6d}  {name[:110]}{marks}")
    print(f"interrupts {report.interrupts}: " +
          ", ".join(f"priority {level}: {size}" for level, size in sorted(report.levels.items())))
    print(f"margin {report.margin}, reserve {sb.RESERVE}")
    for problem in problems:
        print("FAILED:", problem)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
