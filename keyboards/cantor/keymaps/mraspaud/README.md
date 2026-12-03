# mraspaud's Cantor keymap

One keymap for two split keyboards:

- **Classic Cantor** (diepala): STM32F401 Black Pill, no LEDs. QMK target
  `cantor`.
- **Cantor Pro MX v3** (42keebs): RP2040, 14 LEDs with the Shore lighting.
  QMK targets `42keebs/cantor_pro/v3/left` and `.../v3/right`, which are not in
  upstream QMK (they are in e.g. piit79/vial-qmk). The keymap reaches them
  through the symlink `keyboards/42keebs/cantor_pro/keymaps/mraspaud`.

The lighting is only built when `RGBLIGHT_ENABLE` is set, i.e. on the Pro.

## Layout

![Keymap: all layers and combos](keymap.svg)

`keymap.svg` is drawn with [keymap-drawer](https://github.com/caksoylar/keymap-drawer)
from `thornium.yaml`, which describes `keymap.c` by hand: after changing the
keymap, update `thornium.yaml` and redraw with `keymap draw thornium.yaml > keymap.svg`.
The same layers are also drawn as text above each layer in `keymap.c`.

| Layer | Reached with | Content |
|---|---|---|
| `L_BASE` | default, combo P + L + D | Alphas, symbols, home-row mods |
| `L_EN` | combo N + E | English quotes, explicit `qu` key |
| `L_SE` | combo S + E | Ä, Å, Ö |
| `L_FR` | combo F + R | Ç, É, À, È, « », one-shot `L_FRSYM` |
| `L_NUMSYM` | hold R | Numbers and symbols, layer lock |
| `L_NAV` | hold Space | Arrows, F-keys, media, one-shot mods, plain q |
| `L_FRSYM` | one-shot, from `L_FR` | French accents (â ê î ô û, où, œ), · |

The language-layer combos only fire when the keyboard has been idle for
250 ms, so rolls like "en" or "se" inside words never switch layers.

Keys worth knowing:

- **Home-row mods:** hold S or M for Ctrl, N or E for Shift, Esc for Alt.
- **Th:** types "th" ("Th" with Shift, "TH" in Caps Word).
- **q (left thumb):** a tap-hold key like the home-row mods. Tap for q: if the
  next key is a vowel it gets a u in front of it ("que", "qu'il"); any other
  key cancels it ("sql", ":wq"). Hold for a plain q (Qatar, `:qa`,
  `rpm -qa`). Tap then hold to repeat q. A q with Ctrl, Alt or GUI never adds a
  u. `L_EN` has an explicit `qu` key instead, and Space + q is always a plain q.
- **Custom shift keys:** Shift , is ?, Shift . is !, Shift / is *, Shift _ is
  -, Shift ( is <, Shift Backspace is Delete, and more (see `keymap.c`).
- **Combos:** C + T Tab, A + I Enter, / + J Backspace, J + X Delete, ( + )
  Caps Word, " + : bootloader, Z + @ reboot (full list in `keymap.c`).

## Building and flashing

The commands for both keyboards, and how to enter the bootloader, are in the
[userspace README](../../../../README.md#flashing).

Each half stores which side it is in its EEPROM (`EE_HANDS`), written at boot
by firmware built with the `*-split-left` / `*-split-right` targets. Bootmagic
erases that EEPROM, and the side is written back on the next boot, as long as
the half runs firmware built with its split target.

## Split: cold boot, docking and wake-up

QMK's default (`SPLIT_USB_DETECT`) gives each half `SPLIT_USB_TIMEOUT` to see
an enumerated USB host. On a slow cold boot the USB half misses it, both
halves become secondary, and the keyboard is dead until replugged. A long
timeout fixes that but makes the secondary always wait the whole timeout.

`split_role.h` replaces QMK's weak `is_keyboard_master_impl()`. Each half waits
(without timeout by default) until either its USB is enumerated (it is master)
or it sees the master's serial traffic on the split line (it is secondary, and
starts about 50 ms after the master, or within ~1.5 s if the master was
already running). No extra protocol. This also covers a keyboard left plugged
into a dock: it simply waits until a computer is docked.

Only master attempts count: an edge counts after 5 ms of quiet (contact bounce
and glitch bursts count once), and the count restarts after 700 ms without an
edge, so isolated glitches never add up. If noise still made a half elect
itself secondary, it would stay so until the keyboard is replugged. QMK's
`SPLIT_WATCHDOG_ENABLE` would reboot it, but on the Cantor Pro it keeps
rebooting a correct secondary (red, no keys), so it is off.

`NO_USB_STARTUP_CHECK` must stay off: on ChibiOS it compiles out the only code
that sends USB remote wakeup, so the keyboard could not wake the computer.

## Shore lighting (Cantor Pro)

Specified in `LIGHTING_SPEC.md` and implemented in `shore_lighting.h`. All
tunables are in `shore_config.h`, each with a comment; brightness values there
are multipliers in linear light, not HSV values.

- 14 LEDs, seven per half, at their actual PCB positions. The top LEDs sample
  the same field as the underglow.
- Coherent waves travel from the sea side to the beach side, with varying
  size and speed, calm spells, and a dim baseline that stays on.
- When the keyboard first sees a configured USB host, the light arrives as a
  small wave, retreats, and returns stronger before normal Shore takes over.
- Each layer has a persistent palette: coder (base), English (Irish green and
  orange), Swedish (blue and yellow), French (blue and red), with 1.8 s OKLab
  colour transitions. On the symbol and nav layers the top LEDs brighten.
- **Tide:** after 4 minutes without a key press the sea recedes towards the
  sea edge, the beach drying first, and is out at 10 minutes. Then a faint
  glow breathes across the underglow, one breath every 12 seconds: at the
  low point only the sea edge glows and everything else is off; breathing
  in, the glow spreads slowly to the beach, then draws back
  (`SHORE_IDLE_GLOW 0` for darkness instead). At its dimmest an LED shows
  the nearest colour made of full and off channels only (the sand white, the
  sea blue), as mixed colours flick between hues there, and it gains its own
  colour steadily as it brightens (the sand turns yellow).
  The first key press brings the tide back over 5 seconds.
- **Weather:** minutes of fast typing make the sea rougher: larger, faster
  and about twice as frequent waves, a stronger shimmer, slightly brighter.
  It calms over a few minutes; a few seconds of typing have no visible
  effect.
- Both halves render from `sync_timer_read32()`. The master generates the
  waves and sends them, with the typing energy and the tide's timestamps, in
  a 250 ms heartbeat (`SHORE_SYNC`), and at once when a wave starts or the
  tide returns. The secondary goes dark after 1.2 s without one.
- At most one WS2812 update per half every 34 ms (~29.4 fps).
- Colours hold their hue at low brightness: only an LED's brightest channel
  is rounded to 8 bits, and the others take their exact share at that step,
  so the colour changes only when the brightness steps. The very dimmest
  steps (1 and 2 out of 255) can still be up to ~20° off.
- LEDs are dark when USB is not configured or suspended.

To try the tide and the weather without waiting, build with them 20 times
faster (ebb from 12 s, idle glow from 30 s; energy builds in seconds):

```sh
qmk compile -kb 42keebs/cantor_pro/v3/left -km mraspaud -e "EXTRAFLAGS=-DSHORE_TIME_DIVISOR=20"
```

Limitations:

- On USB suspend the master sends a final off packet, but cannot guarantee
  the secondary gets it if the split transport is already suspended.
- USB suspend power compliance is not guaranteed: two RP2040s and fourteen
  WS2812s may exceed USB suspend limits even when dark.
- A host that keeps USB configured while asleep looks awake from the
  keyboard's side.

## Host tests

Run from this directory; no QMK toolchain needed.

```sh
gcc -std=gnu11 -Wall -Wextra -Werror -I. -Itests/stubs tests/split_role_test.c -o /tmp/split_role_test && /tmp/split_role_test
gcc -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -Itests/stubs tests/host_test.c -o /tmp/shore_host_test && /tmp/shore_host_test
gcc -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -Itests/stubs tests/shore_dynamics_test.c -o /tmp/shore_dynamics_test && /tmp/shore_dynamics_test
```

`split_role_test.c` covers the master election (fast and slow hosts, late and
running masters, glitches, contact bounce). `host_test.c` covers Shore's USB
gating, entrance, frame throttling, top-layer response and suspend.
`shore_dynamics_test.c` covers the tide (bounds, ebb, return), the idle glow
(only the sea edge lit at the low point, no blinking LED channel there, top
LEDs dark, below the normal baseline, reaching the beach only near the top of
each breath), typing energy
(a short burst versus sustained typing), colour steps (one colour per
brightness step, the hue held at low levels, the glow's low-light palette)
and the split: a secondary fed only
the master's packets must render identical frames, through typing, a layer
change, the ebb and the return. None simulates the real serial transport.
