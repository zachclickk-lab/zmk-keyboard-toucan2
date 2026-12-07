/*
 * Copyright (c) 2026 zachclickk-lab
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>
#include <dt-bindings/zmk/keys.h>
#include <dt-bindings/zmk/modifiers.h>

#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/hid.h>
#include <zmk/keys.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define MOD_MASK_SHIFT          (MOD_LSFT | MOD_RSFT)
#define MOD_MASK_CAG            (MOD_LCTL | MOD_RCTL | MOD_LALT | MOD_RALT | MOD_LGUI | MOD_RGUI)
#define MOD_MASK_NON_SHIFT_RALT (MOD_LCTL | MOD_RCTL | MOD_LALT | MOD_LGUI | MOD_RGUI)

#define STATE_HISTORY_SIZE 6
#define KEY_BUFFER_SIZE    5

enum sentence_case_state {
    SC_INIT = 0, /* Neutral initial state */
    SC_WORD,     /* Inside a word */
    SC_ABBREV,   /* Inside an abbreviation, URL, or ellipsis (e.g., "e.g.", "foo.bar", "...") */
    SC_ENDING,   /* After '.', '!', or '?' following a word */
    SC_ENTER,    /* After a single Enter without preceding sentence punctuation */
    SC_PRIMED,   /* After sentence ending (or Enter) followed by whitespace; shift next letter */
};

static uint8_t sentence_state = SC_INIT;
static uint8_t state_history[STATE_HISTORY_SIZE];
static uint16_t key_buffer[KEY_BUFFER_SIZE];
static uint16_t suppress_key = 0;

static bool i_pending = false;
static bool at_boundary = true;
static bool injecting = false;

#if CONFIG_ZMK_SENTENCE_CASE_TIMEOUT_MS > 0
static int64_t last_timestamp = 0;
static bool has_last_timestamp = false;
#endif

static void sentence_case_clear(void) {
    sentence_state = SC_INIT;
    suppress_key = 0;
    memset(state_history, SC_INIT, sizeof(state_history));
    memset(key_buffer, 0, sizeof(key_buffer));
}

static bool is_alpha_kc(uint32_t kc) {
    return kc >= HID_USAGE_KEY_KEYBOARD_A && kc <= HID_USAGE_KEY_KEYBOARD_Z;
}

static bool is_whitespace_kc(uint16_t kc) {
    return kc == HID_USAGE_KEY_KEYBOARD_SPACEBAR ||
           kc == HID_USAGE_KEY_KEYBOARD_RETURN_ENTER ||
           kc == HID_USAGE_KEY_KEYBOARD_TAB;
}

static bool is_real_ending(void) {
    /* Don't treat "vs." or "etc." as sentence endings (matches getreuer/sentence_case). */
    if (is_whitespace_kc(key_buffer[1]) &&
        key_buffer[2] == HID_USAGE_KEY_KEYBOARD_V &&
        key_buffer[3] == HID_USAGE_KEY_KEYBOARD_S &&
        key_buffer[4] == HID_USAGE_KEY_KEYBOARD_PERIOD_AND_GREATER_THAN) {
        return false;
    }
    if (is_whitespace_kc(key_buffer[0]) &&
        key_buffer[1] == HID_USAGE_KEY_KEYBOARD_E &&
        key_buffer[2] == HID_USAGE_KEY_KEYBOARD_T &&
        key_buffer[3] == HID_USAGE_KEY_KEYBOARD_C &&
        key_buffer[4] == HID_USAGE_KEY_KEYBOARD_PERIOD_AND_GREATER_THAN) {
        return false;
    }
    return true;
}

static char classify_key(uint32_t kc, zmk_mod_flags_t mods) {
    if ((mods & MOD_MASK_NON_SHIFT_RALT) != 0) {
        sentence_case_clear();
        return '\0';
    }

    const bool shifted = (mods & MOD_MASK_SHIFT) != 0;

    if (is_alpha_kc(kc)) {
        return 'a';
    }

    if (kc >= HID_USAGE_KEY_KEYBOARD_2_AND_AT &&
        kc <= HID_USAGE_KEY_KEYBOARD_0_AND_RIGHT_PARENTHESIS) {
        return '#';
    }

    switch (kc) {
    case HID_USAGE_KEY_KEYBOARD_PERIOD_AND_GREATER_THAN:
        return !shifted ? '.' : '#';
    case HID_USAGE_KEY_KEYBOARD_1_AND_EXCLAMATION:
    case HID_USAGE_KEY_KEYBOARD_SLASH_AND_QUESTION_MARK:
        return shifted ? '.' : '#';

    case HID_USAGE_KEY_KEYBOARD_MINUS_AND_UNDERSCORE:
    case HID_USAGE_KEY_KEYBOARD_EQUAL_AND_PLUS:
    case HID_USAGE_KEY_KEYBOARD_LEFT_BRACKET_AND_LEFT_BRACE:
    case HID_USAGE_KEY_KEYBOARD_RIGHT_BRACKET_AND_RIGHT_BRACE:
    case HID_USAGE_KEY_KEYBOARD_BACKSLASH_AND_PIPE:
    case HID_USAGE_KEY_KEYBOARD_NON_US_HASH_AND_TILDE:
    case HID_USAGE_KEY_KEYBOARD_SEMICOLON_AND_COLON:
    case HID_USAGE_KEY_KEYBOARD_GRAVE_ACCENT_AND_TILDE:
    case HID_USAGE_KEY_KEYBOARD_COMMA_AND_LESS_THAN:
        return '#';

    case HID_USAGE_KEY_KEYBOARD_SPACEBAR:
    case HID_USAGE_KEY_KEYBOARD_TAB:
        return ' ';

    case HID_USAGE_KEY_KEYBOARD_RETURN_ENTER:
        return '\n';

    case HID_USAGE_KEY_KEYBOARD_APOSTROPHE_AND_QUOTE:
        return '\'';

    default:
        sentence_case_clear();
        return '\0';
    }
}

static bool process_sentence_case(struct zmk_keycode_state_changed *ev, zmk_mod_flags_t mods) {
    const uint32_t kc = ev->keycode;

    if (kc == HID_USAGE_KEY_KEYBOARD_DELETE_BACKSPACE) {
        if ((mods & MOD_MASK_NON_SHIFT_RALT) != 0) {
            sentence_case_clear();
            return false;
        }
        sentence_state = state_history[STATE_HISTORY_SIZE - 1];
        memmove(state_history + 1, state_history, STATE_HISTORY_SIZE - 1);
        state_history[0] = SC_INIT;
        memmove(key_buffer + 1, key_buffer, (KEY_BUFFER_SIZE - 1) * sizeof(key_buffer[0]));
        key_buffer[0] = 0;
        return false;
    }

    const char code = classify_key(kc, mods);
    if (code == '\0') {
        return false;
    }

    uint8_t new_state = SC_INIT;
    bool capitalized = false;

    switch (code) {
    case 'a':
        switch (sentence_state) {
        case SC_ABBREV:
        case SC_ENDING:
            new_state = SC_ABBREV;
            break;
        case SC_PRIMED:
            if (kc != suppress_key) {
                if ((mods & MOD_MASK_SHIFT) == 0) {
                    ev->implicit_modifiers |= MOD_LSFT;
                    suppress_key = (uint16_t)kc;
                    capitalized = true;
                    LOG_DBG("Sentence case: capitalizing usage 0x%02X", (unsigned int)kc);
                }
            } else {
                suppress_key = 0;
            }
            new_state = SC_WORD;
            break;
        default:
            /* SC_INIT, SC_WORD, and SC_ENTER all start/continue a normal word. */
            new_state = SC_WORD;
            break;
        }
        break;

    case '.':
        new_state = (sentence_state == SC_WORD) ? SC_ENDING : SC_ABBREV;
        break;

    case ' ':
        if (sentence_state == SC_PRIMED || sentence_state == SC_ENDING ||
            sentence_state == SC_ENTER) {
            new_state = SC_PRIMED;
            suppress_key = 0;
        }
        break;

    case '\n':
        if (sentence_state == SC_PRIMED || sentence_state == SC_ENDING ||
            sentence_state == SC_ENTER) {
            new_state = SC_PRIMED;
            suppress_key = 0;
        } else {
            new_state = SC_ENTER;
        }
        break;

    case '\'':
        new_state = sentence_state;
        break;

    default:
        /* '#' symbols reset to SC_INIT. */
        new_state = SC_INIT;
        break;
    }

    memmove(key_buffer, key_buffer + 1, (KEY_BUFFER_SIZE - 1) * sizeof(key_buffer[0]));
    key_buffer[KEY_BUFFER_SIZE - 1] = (uint16_t)kc;

    if (new_state == SC_ENDING && !is_real_ending()) {
        new_state = SC_INIT;
    }

    memmove(state_history, state_history + 1, STATE_HISTORY_SIZE - 1);
    state_history[STATE_HISTORY_SIZE - 1] = sentence_state;
    sentence_state = new_state;

    return capitalized;
}

static void replace_standalone_i(int64_t timestamp) {
    const zmk_mod_flags_t explicit_shift = zmk_hid_get_explicit_mods() & MOD_MASK_SHIFT;

    injecting = true;

    /* Mask held Shift during Backspace so terminals/apps receive plain BSPC for "i?" / "i!". */
    if (explicit_shift != 0) {
        zmk_hid_masked_modifiers_set(explicit_shift);
    }

    raise_zmk_keycode_state_changed_from_encoded(BSPC, true, timestamp);
    raise_zmk_keycode_state_changed_from_encoded(BSPC, false, timestamp);

    if (explicit_shift != 0) {
        zmk_hid_masked_modifiers_clear();
    }

    raise_zmk_keycode_state_changed_from_encoded(LS(I), true, timestamp);
    raise_zmk_keycode_state_changed_from_encoded(LS(I), false, timestamp);

    injecting = false;
}

static void process_auto_cap_i(uint32_t kc, zmk_mod_flags_t mods, int64_t timestamp) {
    if ((mods & MOD_MASK_CAG) != 0) {
        i_pending = false;
        at_boundary = true;
        return;
    }

    const bool shifted = (mods & MOD_MASK_SHIFT) != 0;

    if (kc == HID_USAGE_KEY_KEYBOARD_I && !shifted && at_boundary) {
        i_pending = true;
        at_boundary = false;
        return;
    }

    const bool is_word_end =
        (kc == HID_USAGE_KEY_KEYBOARD_SPACEBAR ||
         kc == HID_USAGE_KEY_KEYBOARD_RETURN_ENTER ||
         kc == HID_USAGE_KEY_KEYBOARD_TAB ||
         kc == HID_USAGE_KEY_KEYBOARD_PERIOD_AND_GREATER_THAN ||
         kc == HID_USAGE_KEY_KEYBOARD_COMMA_AND_LESS_THAN ||
         kc == HID_USAGE_KEY_KEYBOARD_SEMICOLON_AND_COLON ||
         kc == HID_USAGE_KEY_KEYBOARD_SLASH_AND_QUESTION_MARK ||
         kc == HID_USAGE_KEY_KEYBOARD_MINUS_AND_UNDERSCORE ||
         (kc == HID_USAGE_KEY_KEYBOARD_1_AND_EXCLAMATION && shifted));

    const bool is_apos = (kc == HID_USAGE_KEY_KEYBOARD_APOSTROPHE_AND_QUOTE && !shifted);

    if (i_pending && (is_word_end || is_apos)) {
        LOG_DBG("Sentence case: capitalizing standalone 'i'");
        replace_standalone_i(timestamp);
    }

    at_boundary = is_word_end ||
                  (kc == HID_USAGE_KEY_KEYBOARD_DELETE_BACKSPACE && (at_boundary || i_pending));
    i_pending = false;
}

static int sentence_case_listener(const zmk_event_t *eh) {
    if (injecting) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev == NULL || !ev->state || ev->usage_page != HID_USAGE_KEY) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    /* Ignore pure modifier key presses so held mods (e.g. Shift for '?' or '!') preserve state. */
    if (is_mod((uint8_t)ev->usage_page, ev->keycode)) {
        return ZMK_EV_EVENT_BUBBLE;
    }

#if CONFIG_ZMK_SENTENCE_CASE_TIMEOUT_MS > 0
    if (has_last_timestamp &&
        (ev->timestamp - last_timestamp) > CONFIG_ZMK_SENTENCE_CASE_TIMEOUT_MS) {
        sentence_case_clear();
        i_pending = false;
        at_boundary = true;
    }
    if (!has_last_timestamp || ev->timestamp > last_timestamp) {
        last_timestamp = ev->timestamp;
        has_last_timestamp = true;
    }
#endif

    const zmk_mod_flags_t mods = ev->implicit_modifiers | zmk_hid_get_explicit_mods();
    const bool capitalized = process_sentence_case(ev, mods);
    const zmk_mod_flags_t effective_mods = capitalized ? (mods | MOD_LSFT) : mods;

    process_auto_cap_i(ev->keycode, effective_mods, ev->timestamp);

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(sentence_case, sentence_case_listener);
ZMK_SUBSCRIPTION(sentence_case, zmk_keycode_state_changed);
