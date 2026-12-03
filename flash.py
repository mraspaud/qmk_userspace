#!/usr/bin/env python3
"""Flash the half of a Cantor keyboard that is plugged into USB.

Asks the keyboard over Raw HID which keyboard it is (classic Cantor or Cantor
Pro) and which half is plugged in, then runs the matching `qmk flash` command
and tells you how to enter the bootloader. The query is read-only: the
keyboard only answers it.

Linux only, Python standard library only. The keyboard must run firmware from
this userspace with Raw HID (RAW_ENABLE); for the first such flash, or for a
keyboard that does not answer, use the commands in README.md.

Usage:
    ./flash.py                      identify, then flash
    ./flash.py --dry-run            identify and print the command only
    ./flash.py -- -e EXTRAFLAGS=... extra arguments for qmk flash

The Cantor Pro is built from a QMK tree that has the board: QMK's configured
home (`qmk env QMK_FIRMWARE`) if it has it, otherwise --pro-tree or the
CANTOR_PRO_QMK environment variable.
"""

import argparse
import errno
import glob
import os
import select
import subprocess
import sys

KEYMAP = "mraspaud"
# USB vendor/product IDs of the two keyboards, as in their QMK definitions.
KEYBOARDS = {
    (0xFEED, 0x0000): "classic Cantor",
    (0x1209, 0x4204): "Cantor Pro",
}
RAW_USAGE_PAGE = b"\x06\x60\xff"  # HID "Usage Page (0xFF60)", QMK's Raw HID
REPORT_SIZE = 32
REQUEST = b"CID"
PROTOCOL_VERSION = 1
UDEV_RULE = "udev/60-cantor-raw-hid.rules"


class FlashError(Exception):
    pass


def qmk_home():
    """QMK's configured home (qmk_firmware tree), or None."""
    try:
        result = subprocess.run(["qmk", "env", "QMK_FIRMWARE"], capture_output=True, text=True, timeout=60)
    except (OSError, subprocess.TimeoutExpired):
        return None
    return result.stdout.strip() or None


def has_cantor_pro(tree):
    return bool(tree) and os.path.isdir(os.path.join(tree, "keyboards", "42keebs", "cantor_pro"))


def find_raw_hid(sys_root="/sys/class/hidraw"):
    """Raw HID nodes of known keyboards: [(dev_path, keyboard_name)]."""
    found = []
    for node in sorted(glob.glob(os.path.join(sys_root, "hidraw*"))):
        try:
            with open(os.path.join(node, "device", "uevent")) as f:
                uevent = dict(line.strip().split("=", 1) for line in f if "=" in line)
            with open(os.path.join(node, "device", "report_descriptor"), "rb") as f:
                descriptor = f.read()
        except OSError:
            continue
        # HID_ID=0003:0000FEED:00000000 (bus:vendor:product)
        try:
            _, vendor, product = uevent.get("HID_ID", "").split(":")
            ids = (int(vendor, 16), int(product, 16))
        except ValueError:
            continue
        if ids in KEYBOARDS and RAW_USAGE_PAGE in descriptor:
            found.append(("/dev/" + os.path.basename(node), KEYBOARDS[ids]))
    return found


def query(dev_path, timeout=1.0):
    """Send the identification request, return the 32-byte reply."""
    try:
        fd = os.open(dev_path, os.O_RDWR)
    except PermissionError:
        raise FlashError(
            f"no permission to open {dev_path}. Install the udev rule "
            f"(see {UDEV_RULE}), then unplug and replug the keyboard."
        )
    try:
        # Report ID 0 (none), then the 32-byte report.
        os.write(fd, b"\x00" + REQUEST.ljust(REPORT_SIZE, b"\x00"))
        ready, _, _ = select.select([fd], [], [], timeout)
        if not ready:
            raise FlashError(f"{dev_path} did not answer: is it running firmware from this userspace?")
        return os.read(fd, 64)
    except OSError as e:
        if e.errno == errno.ENODEV:
            raise FlashError(f"{dev_path} disappeared (unplugged?)")
        raise
    finally:
        os.close(fd)


def parse_reply(reply):
    """(side, target) from the keyboard's reply, side being 'left' or 'right'."""
    if len(reply) < REPORT_SIZE or reply[:3] != REQUEST:
        raise FlashError("unexpected reply: the firmware does not support identification")
    if reply[3] != PROTOCOL_VERSION:
        raise FlashError(f"unsupported identification protocol {reply[3]}")
    side = {ord("L"): "left", ord("R"): "right"}.get(reply[4])
    if side is None:
        raise FlashError(f"unexpected side {reply[4]!r}")
    target = reply[5:REPORT_SIZE].split(b"\x00", 1)[0].decode("ascii")
    return side, target


def plan(side, target, pro_tree):
    """The flash command, the directory to run it in, and how to enter the bootloader."""
    corner = "top-left" if side == "left" else "top-right"
    bootmagic = f'hold the outer {corner} key while plugging in USB, or press " + :'
    if target == "cantor":
        return (
            ["qmk", "flash", "-kb", "cantor", "-km", KEYMAP, "-bl", f"dfu-util-split-{side}"],
            None,
            f"{bootmagic} (or hold BOOT0, tap NRST, release BOOT0)",
        )
    if target.startswith("42keebs/cantor_pro/"):
        board, built_side = target.rsplit("/", 1)
        if built_side != side:
            raise FlashError(
                f"this half says it is the {side} half but runs firmware built for "
                f"{target}: flash it by hand with the target for its physical side."
            )
        if not has_cantor_pro(pro_tree):
            where = f"the QMK tree {pro_tree}" if pro_tree else "QMK's home"
            raise FlashError(
                f"no Cantor Pro in {where}: point --pro-tree or CANTOR_PRO_QMK at a QMK "
                "tree that has 42keebs/cantor_pro"
            )
        return (
            ["qmk", "flash", "-kb", f"{board}/{side}", "-km", KEYMAP, "-bl", f"uf2-split-{side}"],
            pro_tree,
            f"{bootmagic} (or double-tap the reset button)",
        )
    raise FlashError(f"unknown keyboard target {target!r}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--dry-run", action="store_true", help="identify and print the command only")
    parser.add_argument(
        "--pro-tree",
        default=os.environ.get("CANTOR_PRO_QMK"),
        help="QMK tree with the Cantor Pro (default: $CANTOR_PRO_QMK, else QMK's home)",
    )
    parser.add_argument("qmk_args", nargs=argparse.REMAINDER, help="after --: extra qmk flash arguments")
    args = parser.parse_args(argv)
    extra = args.qmk_args[1:] if args.qmk_args[:1] == ["--"] else args.qmk_args

    try:
        devices = find_raw_hid()
        if not devices:
            raise FlashError(
                "no Cantor keyboard with Raw HID found. Is it plugged in and running "
                "firmware from this userspace? Otherwise use the commands in README.md."
            )
        if len(devices) > 1:
            names = ", ".join(f"{name} ({path})" for path, name in devices)
            raise FlashError(f"several keyboards found ({names}): plug in only the one to flash.")
        dev_path, name = devices[0]
        side, target = parse_reply(query(dev_path))
        pro_tree = os.path.expanduser(args.pro_tree) if args.pro_tree else None
        from_qmk_home = pro_tree is None and target.startswith("42keebs/cantor_pro/")
        if from_qmk_home:
            pro_tree = qmk_home()
        command, cwd, bootloader = plan(side, target, pro_tree)
        if from_qmk_home:
            cwd = None  # qmk uses its home wherever it runs: no need to cd there
    except FlashError as e:
        print(f"flash.py: {e}", file=sys.stderr)
        return 1

    command += extra
    print(f"{name}, {side} half (firmware built for {target})")
    print(("in " + cwd + ": " if cwd else "") + " ".join(command))
    if args.dry_run:
        return 0
    print(f"When qmk waits for the bootloader: {bootloader}.")
    return subprocess.call(command, cwd=cwd)


if __name__ == "__main__":
    sys.exit(main())
