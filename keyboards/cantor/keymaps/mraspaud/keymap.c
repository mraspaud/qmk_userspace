// Copyright 2025 Martin Raspaud (@mraspaud)
// SPDX-License-Identifier: GPL-2.0
#include QMK_KEYBOARD_H
#include <string.h>
#include "keymap_extras/keymap_eurkey.h"
#include "raw_hid.h"

enum layers {
    L_BASE = 0,
    L_EN,
    L_SE,
    L_FR,
    L_NUMSYM,
    L_NAV,
    L_FRSYM,
};

// The q thumb (TH_Q) is a tap-hold key, like the home-row mods, with the same
// settings (tapping term, permissive and chordal hold, flow tap):
//   - tap: q, and if the next key is a vowel it gets a 'u' in front of it
//     ("qua", "que", "qu'il"); anything else cancels it ("sql", ":wq", "cinq");
//   - hold: a plain q that never adds a u (Qatar, qemu, :qa, rpm -qa, vim's qa
//     macro), with or without releasing it before the vowel;
//   - tap then hold: repeats q.
// The q on L_NAV is plain too. L_EN has an explicit qu key (DI_QU) instead.
//
// Any key other than a vowel cancels the u (so :q then Enter is safe). A q
// with Ctrl, Alt or GUI is a shortcut and never waits for one. QU_TIMEOUT is
// only a safety net for a q followed by no key at all in that context: q
// quitting less, man or git log, or a mouse click after "cinq". The keyboard
// cannot see those, so after this long the pending u is dropped. Not much
// shorter: a capital "Qu" (Shift chord) is slower to type.
#define QU_TIMEOUT 1000
// LT(0, ...) is only used for its tap-hold handling: the hold is done in
// process_record_user and never switches layers.
#define TH_Q LT(0, KC_Q)
static bool q_pending = false;
static uint16_t q_time = 0;

// Time of the last typed key, for the layer combos (see combo_should_trigger).
static uint16_t last_keycode_time = 0;

// Shore lighting: persistent flag/coder palettes, OKLab morphing and
// a spatial field spanning both halves. See shore_config.h for tuning.
// Only on boards with LEDs: the classic Cantor shares this keymap.
#ifdef RGBLIGHT_ENABLE
#    include "shore_lighting.h"
#endif

// Master election that waits for the host on a slow cold boot without making
// the secondary half wait. Replaces QMK's SPLIT_USB_TIMEOUT detection.
#include "split_role.h"

// Characters EurKey has no key for, typed through the Linux Unicode input.
// UP(x, y): x unshifted, y shifted.
enum unicode_names {
    ACRC,
    AACRC,
    ECRC,
    EECRC,
    ICRC,
    IICRC,
    OCRC,
    OOCRC,
    UCRC,
    UUCRC,
    INTERROBANG,
    MIDPOINT,
};

const uint32_t PROGMEM unicode_map[] = {
    [ACRC] = 0x00E2,         // â
    [AACRC] = 0x00C2,        // Â
    [ECRC] = 0x00EA,         // ê
    [EECRC] = 0x00CA,        // Ê
    [ICRC] = 0x00EE,         // î
    [IICRC] = 0x00CE,        // Î
    [OCRC] = 0x00F4,         // ô
    [OOCRC] = 0x00D4,        // Ô
    [UCRC] = 0x00FB,         // û
    [UUCRC] = 0x00DB,        // Û
    [INTERROBANG] = 0x203D,  // ‽
    [MIDPOINT] = 0x00B7,     // ·
};

#define U_ACRC UP(ACRC, AACRC)
#define U_ECRC UP(ECRC, EECRC)
#define U_ICRC UP(ICRC, IICRC)
#define U_OCRC UP(OCRC, OOCRC)
#define U_UCRC UP(UCRC, UUCRC)
#define U_BANGD UP(INTERROBANG, MIDPOINT)
#define KC_PSMS S(EU_DGRK)
#define MAGICFR OSL(L_FRSYM)

enum custom_keycodes {
    CKC_OU = SAFE_RANGE,
    DI_TH,
    DI_QU,
    CKC_TLD,
};

// Tap dances: tap once for the first character, twice for the second.
enum tap_dances {
    TD_ADIA,
    TD_ODIA,
    TD_CURR,
};

tap_dance_action_t tap_dance_actions[] = {
    [TD_ADIA] = ACTION_TAP_DANCE_DOUBLE(EU_ADIA, EU_AE),    // ä, æ
    [TD_ODIA] = ACTION_TAP_DANCE_DOUBLE(EU_ODIA, EU_OSTR),  // ö, ø
    [TD_CURR] = ACTION_TAP_DANCE_DOUBLE(EU_EURO, EU_PND),   // €, £
};

#define SE_ODIA TD(TD_ODIA)
#define SE_ADIA TD(TD_ADIA)
#define SN_CURR TD(TD_CURR)
#define OS_LSFT OSM(MOD_LSFT)
#define OS_LALT OSM(MOD_LALT)
#define OS_LCTL OSM(MOD_LCTL)
#define LT_SPC LT(L_NAV, KC_SPC)
#define LT_R LT(L_NUMSYM, KC_R)
#define MT_ESC LALT_T(KC_ESC)
#define CK_NBSP RALT(KC_SPC)
#define CK_NNBS S(RALT(KC_SPC))
#define MT_E RSFT_T(KC_E)
#define MT_N LSFT_T(KC_N)
#define MT_M RCTL_T(KC_M)
#define MT_S LCTL_T(KC_S)
#define MT_0 RSFT_T(KC_0)
#define MT_1 LSFT_T(KC_1)
#define MT_DGRV LSFT_T(EU_DGRV)

// Shift held or one-shot Shift pending.
static bool is_shift_pressed(void) {
    return (get_mods() | get_oneshot_mods()) & MOD_MASK_SHIFT;
}

// Sends the string exactly as written: with Shift held, "Th" must not become
// "TH". A pending one-shot Shift is used up; a held Shift is restored after.
static void send_string_without_shift(const char *string) {
    const uint8_t held_mods = get_mods();
    del_weak_mods(MOD_MASK_SHIFT);
    del_oneshot_mods(MOD_MASK_SHIFT);
    unregister_mods(MOD_MASK_SHIFT);
    send_string(string);
    set_mods(held_mods);
}

// A two-letter key (th, qu): lower case, "Th" with Shift, "TH" in Caps Word.
static void send_digraph(const char *lower, const char *title, const char *upper) {
    if (is_caps_word_on()) {
        send_string(upper);
    } else if (is_shift_pressed()) {
        send_string_without_shift(title);
    } else {
        send_string(lower);
    }
}

bool caps_word_press_user(uint16_t keycode) {
    switch (keycode) {
        // Keycodes that continue Caps Word, with shift applied.
        case KC_A ... KC_Z:
        case KC_MINS:
        case DI_TH:
        case DI_QU:
            add_weak_mods(MOD_BIT(KC_LSFT));  // Apply shift to next key.
            return true;

        // Keycodes that continue Caps Word, without shifting.
        case KC_1 ... KC_0:
        case KC_BSPC:
        case KC_DEL:
        case KC_UNDS:
            return true;

        default:
            return false;  // Deactivate Caps Word.
    }
}

bool process_record_user(uint16_t keycode, keyrecord_t *record) {
#ifdef RGBLIGHT_ENABLE
    // Every key press feeds the lighting: the tide and the typing energy.
    // First, since some keys below return early.
    if (record->event.pressed) {
        shore_note_key();
    }
#endif
    switch (keycode) {
        case CKC_TLD:
            // Tilde as a single tap, so that the Shift inside it does not leak
            // into the next key: ~/ must not become ~* (Shift / is *).
            if (record->event.pressed) {
                tap_code16(EU_TILD);
            }
            return false;
        case CKC_OU:
            // French "où" ("Où" with Shift).
            if (record->event.pressed) {
                send_string_without_shift(is_shift_pressed() ? "O" : "o");
                send_unicode_string("ù");
            }
            break;
        case DI_TH:
            if (record->event.pressed) {
                send_digraph("th", "Th", "TH");
            }
            break;
        case DI_QU:
            // Explicit "qu" for L_EN, instead of the deferred u of TH_Q.
            if (record->event.pressed) {
                send_digraph("qu", "Qu", "QU");
            }
            break;
        case TH_Q:
            if (record->tap.count) {
                // Tap, or tap then hold (QMK then holds q, so it repeats).
                if (record->event.pressed) {
                    // With Ctrl, Alt (AltGr too) or GUI, q is a shortcut
                    // (Ctrl-Q closing a window) or another character, not the
                    // start of "qu": it must not leave a u waiting.
                    const uint8_t mods = get_mods() | get_oneshot_mods() | get_weak_mods();
                    q_pending = !(mods & (MOD_MASK_CTRL | MOD_MASK_ALT | MOD_MASK_GUI));
                    q_time = record->event.time;
                }
                return true;  // QMK sends the q.
            }
            // Hold: a plain q. Caps Word ignores held tap-hold keys, so
            // capitalise it here.
            if (record->event.pressed) {
                q_pending = false;
                if (is_caps_word_on()) {
                    tap_code16(S(KC_Q));
                } else {
                    tap_code(KC_Q);
                }
            }
            return false;  // No layer change.
        case KC_Q:
            // The q on L_NAV: plain.
            if (record->event.pressed) {
                q_pending = false;
            }
            break;
        case KC_A:
        case MT_E:
        case KC_I:
        case KC_O:
        case KC_Y:
        case EU_EACU:
        case U_ACRC:
        case U_ECRC:
        case EU_EGRV:
        case U_ICRC:
        case EU_QUOT:
        case EU_RSQU:
            if (record->event.pressed) {
                if (keycode == MT_E && record->tap.count == 0) {
                    // E held for Shift is not a vowel: like any other key,
                    // it cancels the u (as N held for Shift does).
                    q_pending = false;
                    break;
                }
                const bool add_u = q_pending && TIMER_DIFF_16(record->event.time, q_time) <= QU_TIMEOUT;
                q_pending = false;
                if (add_u) {
                    if (is_caps_word_on()) {
                        SEND_STRING("U");
                    } else {
                        tap_code(KC_U);
                    }
                }
            }
            break;
        case MAGICFR:
            // The one-shot French symbol layer comes between q and its vowel
            // (q, MAGICFR, ê), so it must not cancel the u.
            break;
        default:
            if (record->event.pressed) {
                q_pending = false;
            }
            break;
    }
    if (record->event.pressed) {
        switch (keycode) {
            case KC_BSPC:
            case KC_DEL:
                break;
            default:
                last_keycode_time = record->event.time;
                break;
        }
    }
    return true;
}

uint16_t get_flow_tap_term(uint16_t keycode, keyrecord_t *record, uint16_t prev_keycode) {
    if (is_flow_tap_key(keycode) && is_flow_tap_key(prev_keycode)) {
        switch (keycode) {
            case MT_E:
            case MT_N:
            case LT_R:
            case LT_SPC:
                // No Flow Tap: Shift (E, N) and the layers (R, Space) must
                // work even right after typing a letter.
                return 0;
            default:
                return FLOW_TAP_TERM;
        }
    }
    return 0;  // No Flow Tap after other keys.
}

#ifdef RGBLIGHT_ENABLE
void keyboard_post_init_user(void) {
    shore_init();
}
#endif

const custom_shift_key_t custom_shift_keys[] = {
    {KC_DOT, KC_EXLM},    // Shift . is !
    {KC_COMM, KC_QUES},   // Shift , is ?
    {KC_COLN, KC_SCLN},   // Shift : is ;
    {EU_DQUO, EU_GRV},    // Shift " is `
    {KC_UNDS, KC_MINS},   // Shift _ is -
    {KC_LBRC, KC_LCBR},   // Shift [ is {
    {KC_RBRC, KC_RCBR},   // Shift ] is }
    {KC_LPRN, KC_LABK},   // Shift ( is <
    {KC_RPRN, KC_RABK},   // Shift ) is >
    {KC_SLSH, EU_ASTR},   // Shift / is *
    {EU_QUOT, EU_RSQU},   // Shift ' is ’
    {KC_EQL, KC_PLUS},    // Shift = is +
    {EU_AT, EU_HASH},     // Shift @ is #
    {EU_LSQU, EU_LDQU},   // Shift ‘ is “
    {EU_RSQU, EU_RDQU},   // Shift ’ is ”
    {EU_LDAQ, EU_LDQU},   // Shift « is “
    {EU_RDAQ, EU_RDQU},   // Shift » is ”
    {EU_DEG, EU_IQUE},    // Shift ° is ¿
    {CK_NNBS, CK_NBSP},   // Shift narrow no-break space is no-break space
    {KC_BSPC, KC_DELETE}, // Shift Backspace is Delete
    {EU_ELLP, EU_MDDT},   // Shift … is ·
};

const char chordal_hold_layout[MATRIX_ROWS][MATRIX_COLS] PROGMEM =
    LAYOUT_split_3x6_3(
        'L', 'L', 'L', 'L', 'L', 'L',  'R', 'R', 'R', 'R', 'R', 'R',
        'L', 'L', 'L', 'L', 'L', 'L',  'R', 'R', 'R', 'R', 'R', 'R',
        'L', 'L', 'L', 'L', 'L', 'L',  'R', 'R', 'R', 'R', 'R', 'R',
                       '*', '*', '*',  '*', '*', '*'
    );


const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
     /*
      * ┌───┬───┬───┬───┬───┬───┐       ┌───┬───┬───┬───┬───┬───┐
      * │ Z │ B │ W │ H │ G │ " │       │ : │ . │ / │ J │ X │ @ │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ( │ S │ C │ N │ T │ K │       │ , │ A │ E │ I │ M │ ) │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ [ │ F │ P │ L │ D │ V │       │ = │ U │ O │ Y │Th │ ] │
      * └───┴───┴───┴───┴───┴───┘       └───┴───┴───┴───┴───┴───┘
      *               ┌───┐                   ┌───┐
      *               │Qu ├───┐           ┌───┤ ' │
      *               └───┤ R ├───┐   ┌───┤Spc├───┘
      *                   └───┤Esc│   │ _ ├───┘
      *                       └───┘   └───┘
      * Hold: S and M for Ctrl, N and E for Shift, Esc for Alt, R for L_NUMSYM,
      * Space for L_NAV. Th types "th".
      * Qu: tap for q, which gets a u before a following vowel; hold for a
      * plain q (Qatar, :qa); tap then hold to repeat q.
      */
    [L_BASE] = LAYOUT_split_3x6_3(
        KC_Z,    KC_B,    KC_W,    KC_H,    KC_G,    EU_DQUO,                     EU_COLN, KC_DOT,  KC_SLSH, KC_J,    KC_X,    EU_AT,
        KC_LPRN, MT_S,    KC_C,    MT_N,    KC_T,    KC_K,                        KC_COMM, KC_A,    MT_E,    KC_I,    MT_M,    KC_RPRN,
        KC_LBRC, KC_F,    KC_P,    KC_L,    KC_D,    KC_V,                        KC_EQL,  KC_U,    KC_O,    KC_Y,    DI_TH,   KC_RBRC,
                                   TH_Q,    LT_R,    MT_ESC,                      KC_UNDS, LT_SPC,  EU_QUOT
    ),
     /*
      * ┌───┬───┬───┬───┬───┬───┐       ┌───┬───┬───┬───┬───┬───┐
      * │ Z │ B │ W │ H │ G │ " │       │ : │ . │ / │ J │ X │ @ │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ( │ S │ C │ N │ T │ K │       │ , │ A │ E │ I │ M │ ) │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ‘ │ F │ P │ L │ D │ V │       │ = │ U │ O │ Y │Th │ ’ │
      * └───┴───┴───┴───┴───┴───┘       └───┴───┴───┴───┴───┴───┘
      *               ┌───┐                   ┌───┐
      *               │Qu ├───┐           ┌───┤ ’ │
      *               └───┤ R ├───┐   ┌───┤Spc├───┘
      *                   └───┤Esc│   │ _ ├───┘
      *                       └───┘   └───┘
      * Qu here is DI_QU: an explicit "qu", not the tap-hold q of L_BASE. For a
      * plain q, hold Space + Qu (the q on L_NAV).
      */
    [L_EN] = LAYOUT_split_3x6_3(
        _______, _______, _______, _______, _______, _______,                     _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______,                     _______, _______, _______, _______, _______, _______,
        EU_LSQU, _______, _______, _______, _______, _______,                     _______, _______, _______, _______, _______, EU_RSQU,
                                   DI_QU,   _______, _______,                     KC_UNDS, _______, EU_RSQU
    ),
     /*
      * ┌───┬───┬───┬───┬───┬───┐       ┌───┬───┬───┬───┬───┬───┐
      * │ Z │ B │ W │ H │ G │ " │       │ : │ . │ Ä │ J │ X │ @ │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ( │ S │ C │ N │ T │ K │       │ , │ A │ E │ I │ M │ ) │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ” │ F │ P │ L │ D │ V │       │ Å │ U │ O │ Y │ Ö │ ” │
      * └───┴───┴───┴───┴───┴───┘       └───┴───┴───┴───┴───┴───┘
      *               ┌───┐                   ┌───┐
      *               │Qu ├───┐           ┌───┤ ’ │
      *               └───┤ R ├───┐   ┌───┤Spc├───┘
      *                   └───┤Esc│   │ _ ├───┘
      *                       └───┘   └───┘
      * Ä: tap for ä, double-tap for æ. Ö: tap for ö, double-tap for ø.
      */
    [L_SE] = LAYOUT_split_3x6_3(
        _______, _______, _______, _______, _______, _______,                     _______, _______, SE_ADIA, _______, _______, _______,
        _______, _______, _______, _______, _______, _______,                     _______, _______, _______, _______, _______, _______,
        EU_RDQU, _______, _______, _______, _______, _______,                     EU_ARNG, _______, _______, _______, SE_ODIA, EU_RDQU,
                                   _______, _______, _______,                     KC_UNDS, _______, EU_RSQU
    ),
     /*
      * ┌───┬───┬───┬───┬───┬───┐       ┌───┬───┬───┬───┬───┬───┐
      * │ Z │ B │ Ç │ H │ G │ " │       │ : │ . │ É │ J │ X │ @ │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ( │ S │ C │ N │ T │Mg │       │ , │ A │ E │ I │ M │ ) │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ « │ F │ P │ L │ D │ V │       │ À │ U │ O │ Y │ È │ » │
      * └───┴───┴───┴───┴───┴───┘       └───┴───┴───┴───┴───┴───┘
      *               ┌───┐                   ┌───┐
      *               │Qu ├───┐           ┌───┤ ’ │
      *               └───┤ R ├───┐   ┌───┤Spc├───┘
      *                   └───┤Esc│   │ _ ├───┘
      *                       └───┘   └───┘
      * Mg: one-shot L_FRSYM (accents, W, K).
      */
    [L_FR] = LAYOUT_split_3x6_3(
        _______, _______, EU_CCED, _______, _______, _______,                     _______, _______, EU_EACU, _______, _______, _______,
        _______, _______, _______, _______, _______, MAGICFR,                     _______, _______, _______, _______, _______, _______,
        EU_LDAQ, _______, _______, _______, _______, _______,                     EU_AGRV, _______, _______, _______, EU_EGRV, EU_RDAQ,
                                   _______, _______, _______,                     KC_UNDS, _______, EU_RSQU
    ),
     /*
      * ┌───┬───┬───┬───┬───┬───┐       ┌───┬───┬───┬───┬───┬───┐
      * │cps│ \ │ | │ & │ % │ " │       │ : │ . │ / │ ~ │ µ │ ° │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ( │ 6 │ 4 │ 0 │ 2 │ – │       │ , │ 3 │ 1 │ 5 │ 7 │ ) │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ [ │ ^ │ € │ § │ 8 │ $ │       │ = │ 9 │ … │ ‽ │ þ │ ] │
      * └───┴───┴───┴───┴───┴───┘       └───┴───┴───┴───┴───┴───┘
      *               ┌───┐                   ┌───┐
      *               │Qu ├───┐           ┌───┤Lck│
      *               └───┤ R ├───┐   ┌───┤nbs├───┘
      *                   └───┤Esc│   │ _ ├───┘
      *                       └───┘   └───┘
      * Reached by holding R. Hold 0 or 1 for Shift. €: double-tap for £.
      * ‽: Shift for ·. µ: dead Greek key. nbs: narrow no-break space (Shift:
      * no-break space). Lck: layer lock.
      */
    [L_NUMSYM] = LAYOUT_split_3x6_3(
        KC_PSMS, KC_BSLS, KC_PIPE, KC_AMPR, KC_PERC, _______,                     _______, _______, KC_SLSH, CKC_TLD, EU_DGRK, EU_DEG,
        _______, KC_6,    KC_4,    MT_0,    KC_2,    EU_NDSH,                     _______, KC_3,    MT_1,    KC_5,    KC_7,    _______,
        KC_LBRC, EU_CIRC, SN_CURR, EU_SECT, KC_8,    KC_DLR,                      _______, KC_9,    EU_ELLP, U_BANGD, EU_THRN, KC_RBRC,
                                   _______, _______, _______,                     KC_UNDS, CK_NNBS, QK_LLCK
    ),
     /*
      * ┌───┬───┬───┬───┬───┬───┐       ┌───┬───┬───┬───┬───┬───┐
      * │F1 │F2 │F3 │F4 │F5 │F6 │       │brd│pgu│up │pgd│bru│vup│
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ( │Ctl│Gui│Sft│Alt│ K │       │hom│lft│dn │rgt│end│vdn│
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │F7 │F8 │F9 │F10│F11│F12│       │ = │prv│ply│nxt│stp│mut│
      * └───┴───┴───┴───┴───┴───┘       └───┴───┴───┴───┴───┴───┘
      *               ┌───┐                   ┌───┐
      *               │ Q ├───┐           ┌───┤ ' │
      *               └───┤ R ├───┐   ┌───┤Spc├───┘
      *                   └───┤Esc│   │ _ ├───┘
      *                       └───┘   └───┘
      * Reached by holding Space. Ctl, Sft and Alt are one-shot.
      * Q here is the plain q: it never adds a u (Qatar, :qa, rpm -qa).
      */
    [L_NAV] = LAYOUT_split_3x6_3(
        KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,                       KC_BRID, KC_PGUP, KC_UP,   KC_PGDN, KC_BRIU, KC_VOLU,
        _______, OS_LCTL, KC_LGUI, OS_LSFT, OS_LALT, _______,                     KC_HOME, KC_LEFT, KC_DOWN, KC_RGHT, KC_END,  KC_VOLD,
        KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,                      _______, KC_MPRV, KC_MPLY, KC_MNXT, KC_MSTP, KC_MUTE,
                                   KC_Q,    _______, _______,                     _______, _______, _______
    ),
     /*
      * ┌───┬───┬───┬───┬───┬───┐       ┌───┬───┬───┬───┬───┬───┐
      * │ Z │ B │ W │ ´ │ G │ ¨ │       │ : │ · │ È │ J │ X │ @ │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ ( │ ˇ │ ~ │ ` │ ^ │ K │       │ , │ Â │ Ê │ Î │ M │ ) │
      * ├───┼───┼───┼───┼───┼───┤       ├───┼───┼───┼───┼───┼───┤
      * │ « │ F │ P │ L │ D │ V │       │ Ù │ Û │ Ô │Où │ Œ │ » │
      * └───┴───┴───┴───┴───┴───┘       └───┴───┴───┴───┴───┴───┘
      *               ┌───┐                   ┌───┐
      *               │Qu ├───┐           ┌───┤ ’ │
      *               └───┤ R ├───┐   ┌───┤Spc├───┘
      *                   └───┤Esc│   │ _ ├───┘
      *                       └───┘   └───┘
      * One-shot, from Mg on L_FR. ´ ¨ ˇ ~ ` ^: dead keys (hold ` for Shift).
      */
    [L_FRSYM] = LAYOUT_split_3x6_3(
        _______, _______, KC_W,    EU_ACUT, _______, EU_DIAE,                     _______, EU_MDDT, EU_EGRV, _______, _______, _______,
        _______, EU_CARN, EU_DTIL, MT_DGRV, EU_DCIR, KC_K,                        _______, U_ACRC,  U_ECRC,  U_ICRC,  _______, _______,
        _______, _______, _______, _______, _______, _______,                     EU_UGRV, U_UCRC,  U_OCRC,  CKC_OU,  EU_OE,   _______,
                                   _______, _______, _______,                     _______, _______, _______
    ),
};


const uint16_t PROGMEM combo_tab[] = {KC_C, KC_T, COMBO_END};
const uint16_t PROGMEM combo_backspace[] = {KC_SLSH, KC_J, COMBO_END};
const uint16_t PROGMEM combo_delete[] = {KC_X, KC_J, COMBO_END};
const uint16_t PROGMEM combo_backspace_se[] = {SE_ADIA, KC_J, COMBO_END};
const uint16_t PROGMEM combo_backspace_fr[] = {EU_EACU, KC_J, COMBO_END};
const uint16_t PROGMEM combo_backspace_sym[] = {KC_SLSH, CKC_TLD, COMBO_END};
const uint16_t PROGMEM combo_prtscr[] = {EU_COLN, KC_DOT, COMBO_END};
const uint16_t PROGMEM combo_capsword[] = {KC_LPRN, KC_RPRN, COMBO_END};
const uint16_t PROGMEM combo_bootloader[] = {EU_DQUO, EU_COLN, COMBO_END};
const uint16_t PROGMEM combo_kb_reboot[] = {EU_AT, KC_Z, COMBO_END};
const uint16_t PROGMEM combo_sleep[] = {KC_COMM, KC_EQL, COMBO_END};
const uint16_t PROGMEM combo_enter[] = {KC_A, KC_I, COMBO_END};
const uint16_t PROGMEM combo_en[] = {MT_N, MT_E, COMBO_END};
const uint16_t PROGMEM combo_se[] = {MT_S, MT_E, COMBO_END};
const uint16_t PROGMEM combo_fr[] = {KC_F, LT_R, COMBO_END};
const uint16_t PROGMEM combo_base[] = {KC_P, KC_L, KC_D, COMBO_END};
enum combo_index {
    CMB_TAB,
    CMB_BACKSPACE,
    CMB_DELETE,
    CMB_BACKSPACE_SE,
    CMB_BACKSPACE_FR,
    CMB_BACKSPACE_SYM,
    CMB_PRTSCR,
    CMB_CAPSWORD,
    CMB_BOOTLOADER,
    CMB_KB_REBOOT,
    CMB_SLEEP,
    CMB_ENTER,
    CMB_FR,
    CMB_SE,
    CMB_EN,
    CMB_BASE,
};

combo_t key_combos[] = {
    COMBO(combo_tab, KC_TAB),                // C + T
    COMBO(combo_backspace, KC_BSPC),         // / + J
    COMBO(combo_delete, KC_DEL),             // J + X
    COMBO(combo_backspace_se, KC_BSPC),      // Ä + J (L_SE)
    COMBO(combo_backspace_fr, KC_BSPC),      // É + J (L_FR)
    COMBO(combo_backspace_sym, KC_BSPC),     // / + ~ (L_NUMSYM)
    COMBO(combo_prtscr, KC_PRINT_SCREEN),    // : + .
    COMBO(combo_capsword, CW_TOGG),          // ( + )
    COMBO(combo_bootloader, QK_BOOT),        // " + :
    COMBO(combo_kb_reboot, QK_RBT),          // Z + @
    COMBO(combo_sleep, KC_SYSTEM_SLEEP),     // , + =
    COMBO(combo_enter, KC_ENT),              // A + I
    COMBO(combo_fr, TO(L_FR)),               // F + R
    COMBO(combo_se, TO(L_SE)),               // S + E
    COMBO(combo_en, TO(L_EN)),               // N + E
    COMBO(combo_base, TO(L_BASE)),           // P + L + D
};

// On L_NUMSYM the backspace combo lands on / and ~, which I often type in
// quick succession as ~/ right after switching to that layer. So the combo is
// only active once the layer has been on for SYM_BACKSPACE_DELAY.
#define SYM_BACKSPACE_DELAY 500
static uint16_t sym_layer_timer = 0;

layer_state_t layer_state_set_user(layer_state_t state) {
    if (get_highest_layer(state) == L_NUMSYM) {
        sym_layer_timer = timer_read();
    } else {
        sym_layer_timer = 0;
    }
    return state;
}

#ifdef RGBLIGHT_ENABLE
void housekeeping_task_user(void) {
    shore_task(layer_state);
}

void suspend_power_down_user(void) {
    shore_suspend();
}
#endif

// A layer is never toggled in the middle of typing, so the layer combos only
// fire when the keyboard has been idle for a moment. Rolls such as "se" or "en"
// in the middle of a word are thus never mistaken for a layer switch.
// Backspace and Delete do not count as typing: correcting is usually what
// happens just before switching layers.
#define LAYER_COMBO_IDLE_TERM 250

bool combo_should_trigger(uint16_t combo_index, combo_t *combo, uint16_t keycode, keyrecord_t *record) {
    switch (combo_index) {
        case CMB_FR:
        case CMB_SE:
        case CMB_EN:
        case CMB_BASE:
            if (last_keycode_time != 0 && TIMER_DIFF_16(record->event.time, last_keycode_time) < LAYER_COMBO_IDLE_TERM) {
                return false;
            }
            break;
        default:
            break;
    }
    if (combo_index == CMB_BACKSPACE_SYM && IS_LAYER_ON(L_NUMSYM) && sym_layer_timer != 0 &&
        timer_elapsed(sym_layer_timer) < SYM_BACKSPACE_DELAY) {
        return false;
    }
    return true;
}


// Identification over Raw HID, for flash.py: which keyboard this firmware was
// built for and which half answers (the one plugged into USB). Read-only:
// the keyboard only answers, nothing it receives changes any state.
//
// Request: "CID" in the first three bytes. Reply, 32 bytes:
//   0-2  "CID"
//   3    protocol version (1)
//   4    'L' or 'R': the side this half stores in its EEPROM
//   5-31 the QMK build target, e.g. "cantor" or "42keebs/cantor_pro/v3/left",
//        zero-padded (not terminated if it fills all 27 bytes)
// Anything else gets 32 zero bytes back.
#define CANTOR_ID_VERSION 1
#define CANTOR_ID_SIZE 32  // QMK's Raw HID report size

void raw_hid_receive(uint8_t *data, uint8_t length) {
    uint8_t reply[CANTOR_ID_SIZE] = {0};
    if (length >= 3 && data[0] == 'C' && data[1] == 'I' && data[2] == 'D') {
        reply[0] = 'C';
        reply[1] = 'I';
        reply[2] = 'D';
        reply[3] = CANTOR_ID_VERSION;
        reply[4] = is_keyboard_left() ? 'L' : 'R';
        static const char target[] = QMK_KEYBOARD;
        size_t n = sizeof(target) - 1;
        if (n > sizeof(reply) - 5) n = sizeof(reply) - 5;
        memcpy(&reply[5], target, n);
    }
    raw_hid_send(reply, sizeof(reply));
}
