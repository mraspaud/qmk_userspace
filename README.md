# mraspaud's QMK userspace

QMK userspace (an external keymap folder, forked from
[qmk/qmk_userspace](https://github.com/qmk/qmk_userspace)) for two split
keyboards sharing one keymap:

- **Classic Cantor** (diepala): STM32F401 Black Pill, no LEDs. Upstream QMK
  target `cantor`.
- **Cantor Pro MX v3** (42keebs): RP2040 with the Shore lighting. Targets
  `42keebs/cantor_pro/v3/left` and `.../right`, which are not in upstream QMK:
  build them from a QMK tree that has them, such as
  [piit79/vial-qmk](https://github.com/piit79/vial-qmk).

The keymap, its layers and its features are described in
[`keyboards/cantor/keymaps/mraspaud/README.md`](keyboards/cantor/keymaps/mraspaud/README.md).
`keyboards/42keebs/cantor_pro/keymaps/mraspaud` is a symlink to it.

## Setup

```sh
git clone --recurse-submodules https://github.com/mraspaud/qmk_userspace.git
qmk config user.overlay_dir="$(realpath qmk_userspace)"
```

The `modules/getreuer` submodule provides Custom Shift Keys; in an existing
clone, fetch it with `git submodule update --init`. The classic Cantor also
needs `dfu-util` for flashing.

## Flashing

Flash each half with its own target: the split targets store the side in
the half's EEPROM, which lets either half be the one plugged into USB. Plug
only the half you flash into USB (the TRRS cable can stay connected), and put
it in its bootloader once the command waits for it (see below).

### With `flash.py`

Plug in the half to flash and run:

```sh
./flash.py
```

It asks the keyboard which keyboard it is and which half is plugged in, runs
the matching command below, and tells you how to enter the bootloader.
`./flash.py --dry-run` only prints the command; arguments after `--` go to
`qmk flash`. For the Cantor Pro it uses QMK's configured home
(`qmk config user.qmk_home`) when that tree has the board, or the tree given
with `--pro-tree` or `$CANTOR_PRO_QMK`.

How it works: the firmware answers a read-only identification request over
Raw HID (see `raw_hid_receive()` in `keymap.c`); nothing the keyboard
receives changes its state, and entering the bootloader stays manual. It
needs Linux and plain Python 3, and the keyboard must already run firmware
from this userspace with Raw HID: flash once by hand first. To use it
without root, install the udev rule, which opens only the Raw HID interface,
not the ones carrying key presses:

```sh
sudo cp udev/60-cantor-raw-hid.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
```

then unplug and replug the keyboard. Its tests run without a keyboard:
`python3 -m unittest tests/test_flash.py`.

### By hand

`qmk` builds from QMK's home (`qmk config user.qmk_home`) and finds this
keymap through `user.overlay_dir`, whichever directory you run it from. A QMK
tree with the Cantor Pro, such as piit79/vial-qmk, also has the classic
Cantor, so one tree as QMK's home serves both keyboards.

Classic Cantor:

```sh
qmk flash -kb cantor -km mraspaud -bl dfu-util-split-left
qmk flash -kb cantor -km mraspaud -bl dfu-util-split-right
```

Cantor Pro:

```sh
qmk flash -kb 42keebs/cantor_pro/v3/left -km mraspaud -bl uf2-split-left
qmk flash -kb 42keebs/cantor_pro/v3/right -km mraspaud -bl uf2-split-right
```

If QMK's home is upstream QMK, which has no Cantor Pro, run the Cantor Pro
commands from inside a tree that has it: `qmk` then uses that tree instead.

Always flash the physical left half with the left target and the right half
with the right one.

To enter the bootloader on the half plugged into USB:

- **Bootmagic:** hold its outer top key (top-left on the left half, top-right
  on the right half) while plugging in the USB cable, until flashing starts.
- **Combo:** " + : (`QK_BOOT`).
- **Cantor Pro:** double-tap the reset button.
- **Classic Cantor:** hold BOOT0, tap NRST, release BOOT0.
