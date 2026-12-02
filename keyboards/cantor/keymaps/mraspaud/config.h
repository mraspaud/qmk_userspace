#pragma once

// Handedness is stored in each half's EEPROM: flash each half once with its
// *-split-left / *-split-right target (see README.md).
#undef SPLIT_HAND_PIN
#define EE_HANDS

// Split master election: see split_role.h, included in keymap.c. It waits for
// the USB host as long as needed and starts the secondary as soon as the
// master talks to it, so SPLIT_USB_TIMEOUT is not used. The watchdog is only a
// safety net: it reboots a half that elected itself secondary but never hears
// from a master (e.g. noise taken for traffic). A correct secondary is pinged
// by the master within ~0.5 s, after which the watchdog never fires, not even
// while the computer sleeps.
#define SPLIT_WATCHDOG_ENABLE

// No NO_USB_STARTUP_CHECK: on ChibiOS it compiles out the USB suspend loop,
// which is the only place that sends remote wakeup, so the keyboard could not
// wake the computer. The secondary half is unaffected: its USB is stopped, so
// it never enters that loop.
#define USB_SUSPEND_WAKEUP_DELAY 200

// Bootmagic: hold the outer top key of the half plugged into USB while
// plugging it in to enter the bootloader. Set per half: the Cantor Pro board
// only sets 4,5 (right half), so its left half had no bootmagic key. The key
// is read once that half's USB is up (after the split master election).
// Bootmagic also erases that half's EEPROM, including its handedness: firmware
// flashed with the *-split-left/right targets writes it back on boot.
#undef BOOTMAGIC_ROW
#undef BOOTMAGIC_COLUMN
#undef BOOTMAGIC_ROW_RIGHT
#undef BOOTMAGIC_COLUMN_RIGHT
#define BOOTMAGIC_ROW 0
#define BOOTMAGIC_COLUMN 0
#define BOOTMAGIC_ROW_RIGHT 4
#define BOOTMAGIC_COLUMN_RIGHT 5

// Tap-hold: home-row mods, the R and Space layer keys, and the q thumb.
#define TAPPING_TERM 250
#define PERMISSIVE_HOLD
#define FLOW_TAP_TERM 150
#define CHORDAL_HOLD
#define SPECULATIVE_HOLD

// Unicode input (â, ê, ‽...) through Ctrl+Shift+U on Linux.
#define UNICODE_SELECTED_MODES UNICODE_MODE_LINUX
#define UNICODE_KEY_LNX LCTL(LSFT(KC_U))
#define UNICODE_TYPE_DELAY 10

// Enables combo_should_trigger() in keymap.c: the layer combos only fire when
// the keyboard was idle, and the L_NUMSYM backspace combo is delayed.
#define COMBO_SHOULD_TRIGGER

// Lighting (Shore), only on boards with LEDs (Cantor Pro, not the classic
// Black Pill Cantor, which shares this keymap).
#ifdef RGBLIGHT_ENABLE
#    define SPLIT_LAYER_STATE_ENABLE
#    define SPLIT_TRANSACTION_IDS_USER SHORE_SYNC
#    undef RGBLIGHT_LED_COUNT
#    define RGBLIGHT_LED_COUNT 14
#    undef RGBLED_SPLIT
#    define RGBLED_SPLIT { 7, 7 }
#endif
