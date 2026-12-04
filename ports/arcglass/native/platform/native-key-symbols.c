#include "native-key-symbols.h"

static int uint32_word(int64_t value) {
    return value >= 0 && value <= UINT32_MAX;
}

int ag_native_home_symbol_matches(int64_t symbol) {
    /* Exact saved apm-hotkey home entry and SystemUI native conversion.
     * Keep this separate from the six ordinary navigation semantics. */
    return uint32_word(symbol)&&symbol==UINT32_C(0xf005);
}

ag_native_key_semantic ag_native_key_symbol_decode(int64_t symbol) {
    if (!uint32_word(symbol)) return AG_NATIVE_KEY_UNKNOWN;
    /* Exact firmware SystemUI native-symbol → SDK conversion and native
     * KeySet consumers; see native-key-domain-20261109 private evidence.
     */
    switch ((uint32_t)symbol) {
    case UINT32_C(0xf000): return AG_NATIVE_KEY_LEFT;
    case UINT32_C(0xf001): return AG_NATIVE_KEY_RIGHT;
    case UINT32_C(0xf002): return AG_NATIVE_KEY_UP;
    case UINT32_C(0xf003): return AG_NATIVE_KEY_DOWN;
    case UINT32_C(0xf00b): return AG_NATIVE_KEY_OK;
    case UINT32_C(0xf048): return AG_NATIVE_KEY_BACK;
    default: return AG_NATIVE_KEY_UNKNOWN;
    }
}

ag_native_key_phase ag_native_key_phase_decode(int64_t type, int64_t flags) {
    if (!uint32_word(type) || !uint32_word(flags)) return AG_NATIVE_PHASE_UNKNOWN;
    /* Exact SystemUI named phase helpers and its native key callback. */
    if (type == 1)
        return ((uint32_t)flags & UINT32_C(0x400)) ?
            AG_NATIVE_PHASE_REPEAT : AG_NATIVE_PHASE_DOWN;
    if (type == 2) return AG_NATIVE_PHASE_UP;
    return AG_NATIVE_PHASE_UNKNOWN;
}
