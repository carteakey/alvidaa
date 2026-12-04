#ifndef AG_NATIVE_KEY_SYMBOLS_H
#define AG_NATIVE_KEY_SYMBOLS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AG_NATIVE_KEY_UNKNOWN = 0,
    AG_NATIVE_KEY_LEFT = 1,
    AG_NATIVE_KEY_RIGHT = 2,
    AG_NATIVE_KEY_UP = 3,
    AG_NATIVE_KEY_DOWN = 4,
    AG_NATIVE_KEY_OK = 5,
    AG_NATIVE_KEY_BACK = 6
} ag_native_key_semantic;

/* Our normalized values, not native event types or SDK response-state values. */
typedef enum {
    AG_NATIVE_PHASE_UNKNOWN = 0,
    AG_NATIVE_PHASE_DOWN = 1,
    AG_NATIVE_PHASE_REPEAT = 2,
    AG_NATIVE_PHASE_UP = 3
} ag_native_key_phase;

/* Classifies only the native AppManager symbol word (decoded CSP key+0x20).
 * Widen a raw uint32_t here; out-of-range integers return UNKNOWN without
 * truncation. No event phase, ownership, dispatch or response is inferred.
 */
ag_native_key_semantic ag_native_key_symbol_decode(int64_t symbol);

/* Separate HOME-only matcher for the future owned background route. Normal
 * navigation classification above stays unchanged, so modal/navigation handlers
 * cannot accidentally consume HOME merely because its symbol is now known.
 * Matches native0xf005 only, never SDK36/547 or Linux102. No ownership/dispatch.
 */
int ag_native_home_symbol_matches(int64_t symbol);

/* Raw decoded CSP type is key+4; flags are key+0xc. Both must fit uint32_t.
 * Only type1 (repeat flag0x400) and type2 are classified; type5 stays UNKNOWN.
 * Classification supplies no dispatch, acknowledgement or ownership authority.
 */
ag_native_key_phase ag_native_key_phase_decode(int64_t type, int64_t flags);

#ifdef __cplusplus
}
#endif

#endif
