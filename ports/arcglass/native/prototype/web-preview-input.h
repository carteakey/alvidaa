#ifndef AG_WEB_PREVIEW_INPUT_H
#define AG_WEB_PREVIEW_INPUT_H
#include <stdbool.h>
#include <stdint.h>
/* Own eight-byte AGW1 pipe record, not CSP/evdev and not native focus evidence.
 * Explicit SDK-to-native-field projection only reuses the portable gesture
 * decoder; no native event, acknowledgment or vendor operation is emitted. */
typedef struct { uint16_t sdk; uint8_t phase; bool stop; int64_t symbol,type,flags; } ag_web_preview_event;
bool ag_web_preview_decode(const uint8_t bytes[8],ag_web_preview_event *out);
/* Root-owned controlled-return record only. Never sent by the SDK page; a
 * fresh SDK host must be ready before the supervisor writes AGV1/epoch2.
 * No native focus or platform return authority is implied. */
bool ag_web_preview_resume_decode(const uint8_t bytes[8],uint32_t *epoch);
#endif
