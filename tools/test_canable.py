import unittest

import canable


class ParseTest(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(canable.parse(b"t3ff20102"), (0x3FF, b"\x01\x02"))
        self.assertEqual(canable.parse(b"T1026102220102"), (None, b""))

        for damaged in [b"", b"t3f", b"t3ff201", b"t3ff2010", b"t3ff9", b"#", b"tzzz0"]:
            self.assertIsNone(canable.parse(damaged), damaged)


class VersionTest(unittest.TestCase):
    def test_takes_no_frame_for_it(self):
        version = b"16e7497-dirty github.com/normaldotcom/canable2.git\r"

        for before in (b"", b"\r", b"t7ef80001020304050607\r"):
            self.assertTrue(canable.VERSION.search(before + version))

        self.assertFalse(canable.VERSION.search(b"t7ef80001020304050607\r\r" * 2))
        self.assertFalse(canable.VERSION.search(version[:-1]))


if __name__ == "__main__":
    unittest.main()
