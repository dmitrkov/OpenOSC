"""The version a Recovery image carries (fork #39): RecoveryInfo's record, found in the built image.

The marker words and the version's size come from include/openosc/update/recovery_info.hpp, the header
the firmware reads the record with, so the two cannot drift apart.
"""
from functools import lru_cache
from pathlib import Path
import re
import struct

HEADER = Path(__file__).resolve().parents[1] / "include/openosc/update/recovery_info.hpp"


@lru_cache(maxsize=1)
def _header() -> str:
    return HEADER.read_text(encoding="utf-8")


def marker() -> tuple:
    words = re.search(r"Marker\[4\]\s*=\s*\{([^}]*)\}", _header()).group(1)
    return tuple(int(word, 0) for word in words.split(","))


VERSION_BYTES = int(re.search(r"VersionBytes\s*=\s*(\d+)", _header()).group(1))


def read(image: bytes):
    """As RecoveryInfo::version: the version of the first word-aligned record whose text is printable
    (no space, no quote) and terminated; None without one."""
    pattern = struct.pack("<4I", *marker())
    at = image.find(pattern)
    while at >= 0:
        text = image[at + len(pattern):at + len(pattern) + VERSION_BYTES]
        end = text.find(b"\0")
        if (at % 4 == 0 and len(text) == VERSION_BYTES and end > 0
                and all(0x20 < byte < 0x7F and byte != 0x22 for byte in text[:end])):
            return text[:end].decode("ascii")
        at = image.find(pattern, at + 1)
    return None


def check(image: bytes, version: str) -> None:
    """Raises ValueError unless the image carries `version` (the VERSION file it was built from)."""
    found = read(image)
    if found is None:
        raise ValueError("Recovery image carries no version record")
    if found != version:
        raise ValueError(f"Recovery image carries version {found}, VERSION is {version}")
