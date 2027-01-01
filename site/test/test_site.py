"""python3 -m unittest discover site/test

Needs both requirements.txt, a C++ compiler and Node.js.
"""

import json
import queue
import re
import struct
import subprocess
import sys
import threading
import unittest
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote

SITE = Path(__file__).resolve().parent.parent
DIST = SITE / "dist"
URL = "https://revvia.github.io/can-bridge/"
sys.path[:0] = [str(SITE), str(SITE / "examples")]

from build import slug
from native_usb import Bridge

SOURCE = "https://github.com/Revvia/can-bridge/blob/master/"


class Page(HTMLParser):
    def __init__(self, text):
        super().__init__()
        self.links, self.ids, self.images = [], set(), []
        self.feed(text)

    def handle_starttag(self, tag, attributes):
        attributes = dict(attributes)
        self.links += [attributes[name] for name in ("href", "src") if name in attributes]
        self.ids |= {attributes["id"]} if "id" in attributes else set()

        if tag == "img":
            self.images.append(attributes)
        elif tag == "meta" and attributes.get("content", "").startswith(URL):
            self.links.append(attributes["content"])


def anchors_on_github(path):
    text = re.sub(r"^```.*?^```", "", path.read_text(), flags=re.MULTILINE | re.DOTALL)

    return {slug(title) for title in re.findall(r"^#+ (.+)$", text, re.MULTILINE)}


class Website(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        subprocess.run([sys.executable, SITE / "build.py"], check=True)
        cls.pages = {path.name: Page(path.read_text()) for path in DIST.glob("*.html")}

    def test_has_every_page(self):
        names = {"index", "build", "use", "program", "protocol"}
        self.assertEqual({f"{name}.html" for name in names}, set(self.pages))

    def check_link(self, link, current):
        if link.startswith(URL):
            link = link.removeprefix(URL) or "./"

        if link.startswith(SOURCE):
            name, _, anchor = link.removeprefix(SOURCE).partition("#")
            path = SITE.parent / name
            self.assertTrue(path.is_file(), link)
            self.assertTrue(not anchor or anchor in anchors_on_github(path), link)
        elif not link.startswith("https://"):
            name, _, anchor = unquote(link).partition("#")
            name = {"": current, "./": "index.html"}.get(name, name)
            self.assertTrue((DIST / name).is_file(), f"{current}: {link}")

            if anchor:
                page = self.pages[name.replace(".md", ".html")]
                self.assertIn(anchor, page.ids, f"{current}: {link}")

    def test_links_lead_somewhere(self):
        for name, page in self.pages.items():
            for link in page.links:
                self.check_link(link, name)

        for path in [*DIST.glob("*.md"), *DIST.glob("llms*.txt")]:
            text = path.read_text()

            for link in re.findall(r"\]\(([^)]+)\)", text) + re.findall(URL + r"[\w./-]*\w", text):
                # In the file with everything, an anchor can belong to each page.
                if not (path.name == "llms-full.txt" and link.startswith("#")):
                    self.check_link(link, path.name)

    def test_nothing_is_left_to_fill_in(self):
        for path in [*DIST.glob("*.html"), *DIST.glob("*.md"), *DIST.glob("*.txt")]:
            self.assertNotRegex(path.read_text(), r"\{\{(example|\w+\}\})", path.name)

    def test_photos_have_a_text_and_no_location(self):
        for page in self.pages.values():
            for image in page.images:
                self.assertTrue(image["alt"])

        for path in DIST.glob("*.webp"):
            self.assertNotRegex(path.read_bytes(), rb"EXIF|XMP ", path.name)

    def test_ids_are_the_ones_of_the_firmware(self):
        source = (SITE.parent / "src/ble_link.cpp").read_text()
        usb = (SITE.parent / "src/usb_serial.cpp").read_text()
        ids = ":".join(re.search(rf"{name} = 0x(\w+)", usb)[1] for name in ("kVendor", "kProduct"))

        for name in ("program.md", "protocol.md"):
            page = (DIST / name).read_text()
            self.assertEqual({ids}, set(re.findall(r"`(303A:(?!1001)\w+)`", page)), name)

            for role in ("Service", "Status", "Frames", "Command"):
                uuid = re.search(rf'k{role}\w*\[\] = "([^"]+)"', source)[1]
                self.assertRegex(page, rf"(?m)^\| {role}\b[^|]*\| `{uuid}`", name)

            # Also the ones in the examples
            uuids = r"\b[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\b"
            self.assertEqual(
                set(re.findall(rf'\[\] = "({uuids})"', source)), set(re.findall(uuids, page)), name
            )

    def test_bit_rates_are_the_ones_of_the_firmware(self):
        source = (SITE.parent / "lib/adapter_core/src/slcan.cpp").read_text()
        rates = re.findall(r"case '(\d)':\s+command.bitrateKbit = (\d+)", source)
        rows = re.search(r"^\| slcan (.+)\n.+\n\| kbit/s (.+)", (DIST / "use.md").read_text(), re.M)
        listed = zip(re.findall(r"S(\d)", rows[1]), re.findall(r"(\d+)(?:\.\d)?", rows[2]))
        self.assertEqual(rates, list(listed))

        header = (SITE.parent / "lib/adapter_core/src/bitrate.h").read_text()
        own = re.findall(r"kbit == (\d+)", header)
        row = re.search(r"^\| `02`, bit rate.*?: (.+?)\. ", (DIST / "protocol.md").read_text(), re.M)
        self.assertEqual(own, re.findall(r"\d+", row[1].replace("(means 83.3)", "")))
        program = (DIST / "program.md").read_text()
        row = re.search(r"^\| Bit rates \| (.+?) kbit/s", program, re.M)
        self.assertEqual(own, re.findall(r"(\d+)(?:\.\d)?", row[1]))
        example = (DIST / "examples/web-bluetooth.html").read_text()
        self.assertEqual(own, re.findall(r'<option(?: value="| selected>|>)(\d+)', example))
        self.assertIn("`02 FA 00` | Bit rate: 250 kbit/s", program)
        self.assertEqual(bytes.fromhex("FA00"), struct.pack("<H", 250))


class Packet(unittest.TestCase):
    def test_every_part_of_a_packet(self):
        header = struct.pack("<BBIIIBQ", 0xC3, 3, 7, 5, 0, 0, 1_000_000)
        frames = (
            struct.pack("<HBH", 0, 0x02, 0x123) + b"\xaa\xbb"
            + struct.pack("<HBI", 500, 0xA1, 0x1ABCDEF0) + b"\x01"
            + struct.pack("<HBH", 250, 0x48, 0x7FF)
        )
        bridge = Bridge.__new__(Bridge)
        bridge.lost_before = None
        found = [tuple(frame.values()) for frame in bridge.parse_frames(header + frames)]
        self.assertEqual(
            [
                (1.0, 0x123, False, False, False, b"\xaa\xbb"),
                (1.0005, 0x1ABCDEF0, True, False, True, b"\x01"),
                (1.00075, 0x7FF, False, True, False, b""),
            ],
            found,
        )
        self.assertEqual(0, bridge.lost)
        list(bridge.parse_frames(struct.pack("<BBIIIBQ", 0xC3, 0, 10, 9, 0, 0, 0)))
        self.assertEqual(4, bridge.lost)


class Examples(unittest.TestCase):
    """Against the real firmware, with an imitated bus. See firmware.cpp."""

    @classmethod
    def setUpClass(cls):
        cls.firmware = subprocess.Popen(
            [SITE / "test/firmware.sh"], stdout=subprocess.PIPE, text=True
        )
        cls.addClassCleanup(cls.firmware.stdout.close)
        cls.addClassCleanup(cls.firmware.wait)
        cls.addClassCleanup(cls.firmware.kill)
        cls.port = cls.firmware.stdout.readline().strip()

    def run_example(self, name, *options):
        result = subprocess.run(
            [sys.executable, SITE / "examples" / name, self.port, "--seconds", "1", *options],
            capture_output=True,
            text=True,
            timeout=30,
        )
        self.assertEqual("", result.stderr)
        self.assertEqual(0, result.returncode)

        return result.stdout

    def test_slcan_only_listens(self):
        output = self.run_example("slcan_python_can.py")
        self.assertRegex(output, r"ID:\s+10f\b")
        self.assertNotRegex(output, r"ID:\s+456\b")

    def test_slcan_sends(self):
        output = self.run_example("slcan_python_can.py", "--send", "123#AABB")
        self.assertEqual(2, len(re.findall(r"ID:\s+456\b.*\baa\b", output)))

    def test_native_only_listens(self):
        output = self.run_example("native_usb.py")
        self.assertIn(" can0 10F#00\n", output)
        self.assertNotIn("sent by", output)
        self.assertIn("# Lost frames: 0", output)

    def test_native_sends(self):
        output = self.run_example("native_usb.py", "--send", "123#AABB", "--seconds", "7")
        # The adapter ends the connection after 5 seconds when nobody answers its status.
        times = [float(time) for time in re.findall(r"^\((.+?)\)", output, re.MULTILINE)]
        self.assertGreater(times[-1] - times[0], 6)
        self.assertIn(" can0 123#AABB  sent by this program\n", output)
        self.assertEqual(2, output.count(" can0 456#AA\n"))

    def test_native_sends_29_bits(self):
        output = self.run_example("native_usb.py", "--send", "00000123#")
        self.assertIn(" can0 00000123#  sent by this program\n", output)

    def test_web_bluetooth(self):
        bridge = Bridge(self.port)
        # As when Chrome on Linux kept an earlier connection
        bridge.command(0x06, 1)
        page = subprocess.Popen(
            ["node", SITE / "test/web_bluetooth.mjs"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
        )
        # Ends the test when the page waits for something that never comes
        timer = threading.Timer(20, page.kill)
        timer.start()
        said = queue.Queue()

        def listen():
            for line in page.stdout:
                said.put(line)

            said.put("")

        thread = threading.Thread(target=listen)
        thread.start()
        result = None

        try:
            while result is None:
                letter, content = bridge.read() or ("", b"")

                if letter == "S":
                    bridge.write("K")

                if letter:
                    try:
                        print(letter, content.hex(), file=page.stdin, flush=True)
                    except BrokenPipeError:
                        pass  # It is done, and its result is on the way.

                while result is None and not said.empty():
                    line = said.get()
                    self.assertTrue(line, "The page stopped without a result")

                    if line[0] == "C":
                        bridge.write("C", bytes.fromhex(line[2:]))
                    else:
                        result = json.loads(line[2:])
        finally:
            timer.cancel()
            page.kill()
            page.wait()
            thread.join()
            page.stdout.close()
            bridge.write("B")
            bridge.port.close()

            try:
                page.stdin.close()
            except BrokenPipeError:
                pass

        self.assertEqual(
            ["123#AABB  (sent)", "456#AA", "456#AA", "1ABCDEF0#  (sent)"], result["log"]
        )
        self.assertEqual("Command 14: result 3", result["errors"][0])
        self.assertIn("Write a frame like", result["errors"][1])
        self.assertEqual("Disconnected", result["status"])
        self.assertEqual(["0600", "04"], result["last"])
        self.assertEqual("", result["again"])
        self.assertIn("Sending can still be on", result["lost"])
        self.assertTrue(result["bothOff"])


if __name__ == "__main__":
    unittest.main()
