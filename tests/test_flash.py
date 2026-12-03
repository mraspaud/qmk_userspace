"""Tests for flash.py, without a keyboard: a fake sysfs tree, and the keyboard
emulated on a pseudo-terminal (a real device path that query() can open).

Run from the repository root: python3 -m unittest tests/test_flash.py
"""

import io
import os
import pty
import sys
import tempfile
import threading
import tty
import unittest
from contextlib import redirect_stderr, redirect_stdout
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import flash  # noqa: E402

RAW_DESCRIPTOR = bytes.fromhex("0660ff0961a101")
KEYBOARD_DESCRIPTOR = bytes.fromhex("05010906a101")


def reply(side, target):
    data = b"CID" + bytes([1]) + side.encode() + target.encode()
    return data[:32].ljust(32, b"\x00")


def make_sysfs(root, nodes):
    for name, hid_id, descriptor in nodes:
        device = os.path.join(root, name, "device")
        os.makedirs(device)
        with open(os.path.join(device, "uevent"), "w") as f:
            f.write(f"DRIVER=hid-generic\nHID_ID={hid_id}\nHID_NAME=test\n")
        with open(os.path.join(device, "report_descriptor"), "wb") as f:
            f.write(descriptor)


class FakeKeyboard:
    """Answers one request on a pty: checks it, then sends `answer`."""

    def __init__(self, answer):
        self.master, self.slave = pty.openpty()
        tty.setraw(self.slave)  # bytes through unchanged, no echo
        self.path = os.ttyname(self.slave)  # kept open: closing it hangs up the pty
        self.request = None
        self.answer = answer
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        data = b""
        while len(data) < 33:
            data += os.read(self.master, 64)
        self.request = data
        if self.answer is not None:
            os.write(self.master, self.answer)

    def close(self):
        self.thread.join(timeout=2)
        os.close(self.slave)
        os.close(self.master)


class FindRawHid(unittest.TestCase):
    def test_only_raw_hid_of_known_keyboards(self):
        with tempfile.TemporaryDirectory() as root:
            make_sysfs(root, [
                ("hidraw0", "0003:0000FEED:00000000", KEYBOARD_DESCRIPTOR),  # key presses
                ("hidraw1", "0003:0000FEED:00000000", RAW_DESCRIPTOR),       # classic, Raw HID
                ("hidraw2", "0003:00001209:00004204", RAW_DESCRIPTOR),       # Pro, Raw HID
                ("hidraw3", "0003:0000046D:0000C52B", RAW_DESCRIPTOR),       # someone else's
            ])
            self.assertEqual(flash.find_raw_hid(root), [
                ("/dev/hidraw1", "classic Cantor"),
                ("/dev/hidraw2", "Cantor Pro"),
            ])


class ParseAndPlan(unittest.TestCase):
    def test_classic(self):
        side, target = flash.parse_reply(reply("R", "cantor"))
        command, cwd, hint = flash.plan(side, target, "/nonexistent")
        self.assertEqual(command, ["qmk", "flash", "-kb", "cantor", "-km", "mraspaud", "-bl", "dfu-util-split-right"])
        self.assertIsNone(cwd)
        self.assertIn("top-right", hint)

    def test_pro_uses_its_tree(self):
        with tempfile.TemporaryDirectory() as tree:
            os.makedirs(os.path.join(tree, "keyboards", "42keebs", "cantor_pro"))
            # 27 characters: fills the reply exactly, with no terminating zero.
            side, target = flash.parse_reply(reply("R", "42keebs/cantor_pro/v3/right"))
            self.assertEqual(target, "42keebs/cantor_pro/v3/right")
            command, cwd, hint = flash.plan(side, target, tree)
            self.assertEqual(command, ["qmk", "flash", "-kb", "42keebs/cantor_pro/v3/right", "-km", "mraspaud",
                                       "-bl", "uf2-split-right"])
            self.assertEqual(cwd, tree)
            self.assertIn("double-tap", hint)

    def test_pro_side_mismatch_is_refused(self):
        with tempfile.TemporaryDirectory() as tree:
            os.makedirs(os.path.join(tree, "keyboards", "42keebs", "cantor_pro"))
            with self.assertRaises(flash.FlashError):
                flash.plan("left", "42keebs/cantor_pro/v3/right", tree)

    def test_pro_without_tree_is_refused(self):
        for tree in ["/nonexistent", None]:
            with self.assertRaises(flash.FlashError):
                flash.plan("left", "42keebs/cantor_pro/v3/left", tree)

    def test_bad_replies(self):
        for bad in [bytes(32), b"CID", reply("X", "cantor"), b"CID\x02L" + bytes(27)]:
            with self.assertRaises(flash.FlashError):
                flash.parse_reply(bad)


class EndToEnd(unittest.TestCase):
    def run_main(self, answer, argv, home=None):
        keyboard = FakeKeyboard(answer)
        out, err = io.StringIO(), io.StringIO()
        try:
            with mock.patch.object(flash, "find_raw_hid", return_value=[(keyboard.path, "classic Cantor")]), \
                 mock.patch.object(flash, "qmk_home", return_value=home) as qmk_home, \
                 mock.patch.object(flash.subprocess, "call", return_value=0) as call, \
                 mock.patch.dict(os.environ), \
                 redirect_stdout(out), redirect_stderr(err):
                os.environ.pop("CANTOR_PRO_QMK", None)  # restored by patch.dict
                code = flash.main(argv)
        finally:
            keyboard.close()
        self.qmk_home = qmk_home
        return code, out.getvalue(), err.getvalue(), keyboard.request, call

    def test_pro_uses_qmk_home(self):
        with tempfile.TemporaryDirectory() as home:
            os.makedirs(os.path.join(home, "keyboards", "42keebs", "cantor_pro"))
            code, out, err, request, call = self.run_main(reply("L", "42keebs/cantor_pro/v3/left"), [], home=home)
            self.assertEqual(code, 0, err)
            self.assertIsNone(call.call_args.kwargs["cwd"])  # runs where you are, like plain qmk flash
            self.assertNotIn(" in ", out.splitlines()[1])

    def test_pro_tree_overrides_qmk_home(self):
        with tempfile.TemporaryDirectory() as tree:
            os.makedirs(os.path.join(tree, "keyboards", "42keebs", "cantor_pro"))
            code, out, err, request, call = self.run_main(reply("R", "42keebs/cantor_pro/v3/right"),
                                                          ["--pro-tree", tree], home="/nonexistent")
            self.assertEqual(code, 0, err)
            self.assertEqual(call.call_args.kwargs["cwd"], tree)
            self.qmk_home.assert_not_called()

    def test_pro_not_in_qmk_home(self):
        code, out, err, request, call = self.run_main(reply("L", "42keebs/cantor_pro/v3/left"), [], home="/nonexistent")
        self.assertEqual(code, 1)
        self.assertIn("no Cantor Pro", err)
        call.assert_not_called()

    def test_classic_does_not_ask_qmk(self):
        self.run_main(reply("L", "cantor"), ["--dry-run"])
        self.qmk_home.assert_not_called()

    def test_identifies_and_flashes(self):
        code, out, err, request, call = self.run_main(reply("L", "cantor"), ["--", "-e", "X=1"])
        self.assertEqual(code, 0, err)
        self.assertEqual(request, b"\x00CID" + bytes(29))  # report ID 0, then 32 bytes
        self.assertIn("classic Cantor, left half", out)
        call.assert_called_once_with(
            ["qmk", "flash", "-kb", "cantor", "-km", "mraspaud", "-bl", "dfu-util-split-left", "-e", "X=1"],
            cwd=None)

    def test_dry_run_flashes_nothing(self):
        code, out, err, request, call = self.run_main(reply("R", "cantor"), ["--dry-run"])
        self.assertEqual(code, 0, err)
        self.assertIn("dfu-util-split-right", out)
        call.assert_not_called()

    def test_silent_keyboard_times_out(self):
        code, out, err, request, call = self.run_main(None, [])
        self.assertEqual(code, 1)
        self.assertIn("did not answer", err)
        call.assert_not_called()


if __name__ == "__main__":
    unittest.main()
