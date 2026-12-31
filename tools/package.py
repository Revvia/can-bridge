#!/usr/bin/env python3
"""Joins the built firmware into one file that can be installed over USB-C.

usage: tools/package.py

Builds the firmware, writes dist/can-bridge-atoms3-lite.bin and prints its SHA-256. The
file belongs at address 0 of the flash. It fills the gap where paired phones are stored,
so installing it forgets them.

A later version is meant to be installed over Bluetooth, which needs room for two
copies. Without that room everybody would have to use USB-C once more, so a build
with another layout is refused.
"""

import hashlib
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

PROJECT = Path(__file__).resolve().parent.parent
BUILD = PROJECT / ".pio/build/atoms3-lite"
TARGET = PROJECT / "dist/can-bridge-atoms3-lite.bin"
CORE = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
FRAMEWORK = CORE / "packages/framework-arduinoespressif32"

TABLE_AT = 0x8000
SELECTOR_AT = 0xE000
APP_AT = 0x10000
ESP32_S3 = 9
FLASH_8_MB = 3

# magic, type, subtype, address, size, name, flags
PARTITION = struct.Struct("<2sBBII16sI")
# name, type, subtype, address, size
LAYOUT = [
    ("nvs", 1, 2, 0x9000, 0x5000),
    ("otadata", 1, 0, SELECTOR_AT, 0x2000),
    ("app0", 0, 0x10, APP_AT, 0x330000),
    ("app1", 0, 0x11, 0x340000, 0x330000),
]


class BadBuild(Exception):
    pass


def partitions(table):
    found = []

    for at in range(0, len(table) - PARTITION.size + 1, PARTITION.size):
        magic, kind, subtype, address, size, name, _ = PARTITION.unpack_from(table, at)

        if magic != b"\xaa\x50":
            break

        name = name.rstrip(b"\0").decode("ascii", "replace")
        found.append((name, kind, subtype, address, size))

    return found


def check_image(name, image):
    """Looks at the header and at the hash of all the rest, which is at the end."""
    if len(image) < 24 or image[0] != 0xE9:
        raise BadBuild(f"{name} isn't a program for an ESP32")

    if struct.unpack_from("<H", image, 12)[0] != ESP32_S3:
        raise BadBuild(f"{name} isn't for the ESP32-S3")

    if image[3] >> 4 != FLASH_8_MB:
        raise BadBuild(f"{name} isn't for 8 MB of flash")

    if hashlib.sha256(image[:-32]).digest() != image[-32:]:
        raise BadBuild(f"{name} is damaged or incomplete")


def join(bootloader, table, selector, app):
    """Returns the whole content of the flash from address 0 on."""
    check_image("The bootloader", bootloader)
    check_image("The firmware", app)

    if partitions(table)[: len(LAYOUT)] != LAYOUT:
        raise BadBuild("The flash layout is different, see LAYOUT in this script")

    if len(app) > LAYOUT[2][4]:
        raise BadBuild("The firmware is too large for its partition")

    result = b""

    for address, part in (
        (0, bootloader),
        (TABLE_AT, table),
        (SELECTOR_AT, selector),
        (APP_AT, app),
    ):
        if len(result) > address:
            raise BadBuild(f"The part before {address:#x} is too large")

        # Erased flash is FF.
        result = result.ljust(address, b"\xff") + part

    return result


def build():
    pio = shutil.which("pio") or CORE / "penv/bin/pio"

    # BUILD must be where it puts the result, whatever the user has set.
    env = {**os.environ, "PLATFORMIO_BUILD_DIR": str(BUILD.parent)}
    command = [pio, "run", "--project-dir", PROJECT]

    if subprocess.run(command, env=env).returncode != 0:
        raise BadBuild("The build failed")


def main():
    try:
        # Always, so that an old build isn't taken by mistake
        build()
        image = join(
            (BUILD / "bootloader.bin").read_bytes(),
            (BUILD / "partitions.bin").read_bytes(),
            (FRAMEWORK / "tools/partitions/boot_app0.bin").read_bytes(),
            (BUILD / "firmware.bin").read_bytes(),
        )
    except FileNotFoundError as error:
        sys.exit(f"{error.filename} is missing. The README explains it under Installing.")
    except BadBuild as error:
        sys.exit(str(error))

    TARGET.parent.mkdir(exist_ok=True)
    TARGET.write_bytes(image)
    print(f"{TARGET.relative_to(PROJECT)}, {len(image)} bytes")
    print(f"SHA-256 {hashlib.sha256(image).hexdigest()}")


if __name__ == "__main__":
    main()
