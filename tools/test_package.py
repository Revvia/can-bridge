"""Run with: python3 -m unittest discover tools"""

import unittest

import package

BOOTLOADER = bytes([0xE9, 3, 2, 0x3F]) + bytes(8) + b"\x09\x00" + bytes(100)
APP = bytes([0xE9, 5, 2, 0x3F]) + bytes(8) + b"\x09\x00" + b"app".ljust(200)
SELECTOR = b"\x01" * 0x2000


def table(layout):
    rows = b"".join(
        package.PARTITION.pack(b"\xaa\x50", kind, subtype, at, size, name.encode(), 0)
        for name, kind, subtype, at, size in layout
    )

    return rows.ljust(0xC00, b"\xff")


class PackageTest(unittest.TestCase):
    def join(self, bootloader=BOOTLOADER, layout=package.LAYOUT, app=APP):
        return package.join(bootloader, table(layout), SELECTOR, app)

    def assert_refused(self, reason, **parts):
        with self.assertRaisesRegex(package.BadBuild, reason):
            self.join(**parts)

    def test_puts_every_part_at_its_address(self):
        image = self.join()
        self.assertEqual(image[: len(BOOTLOADER)], BOOTLOADER)
        self.assertEqual(image[0x8000:0x8C00], table(package.LAYOUT))
        self.assertEqual(image[0xE000:0x10000], SELECTOR)
        self.assertEqual(image[0x10000:], APP)

    def test_fills_gaps_like_erased_flash(self):
        image = self.join()
        self.assertEqual(set(image[len(BOOTLOADER) : 0x8000]), {0xFF})
        self.assertEqual(set(image[0x8C00:0xE000]), {0xFF})

    def test_refuses_a_layout_with_one_app(self):
        self.assert_refused("layout", layout=package.LAYOUT[:3])

    def test_refuses_a_moved_second_app(self):
        moved = package.LAYOUT[:3] + [("app1", 0, 0x11, 0x350000, 0x330000)]
        self.assert_refused("layout", layout=moved)

    def test_accepts_more_partitions_after_the_apps(self):
        more = package.LAYOUT + [("spiffs", 1, 0x82, 0x670000, 0x180000)]
        self.assertEqual(self.join(layout=more)[0x10000:], APP)

    def test_refuses_other_chips_and_damaged_files(self):
        other = APP[:12] + b"\x05\x00" + APP[14:]
        self.assert_refused("ESP32-S3", app=other)
        self.assert_refused("firmware isn't a program", app=b"")
        self.assert_refused("bootloader isn't a program", bootloader=bytes(100))

    def test_refuses_another_flash_size(self):
        self.assert_refused("8 MB", bootloader=BOOTLOADER[:3] + b"\x2f" + BOOTLOADER[4:])

    def test_refuses_parts_that_are_too_large(self):
        self.assert_refused("before 0x8000", bootloader=BOOTLOADER.ljust(0x8001))
        self.assert_refused("too large", app=APP.ljust(0x330001))


if __name__ == "__main__":
    unittest.main()
