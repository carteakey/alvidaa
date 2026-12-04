#ifndef AG_HOME_INTENT_H
#define AG_HOME_INTENT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define AG_HOME_HID_SCAN UINT32_C(0x000c0223)
#define AG_HOME_LINUX_CODE 102u
/* Own decoder for this firmware's16-byte ARM evdev records. No SDK/native
 * focus, event acknowledgment or routing authority is produced. A preceding
 * exact HID scan and a fresh KEY_DOWN are both required; SYN/other keys clear
 * correlation. No key injection, key-map mutation or retained pointers. */
typedef struct {bool matching_scan;} ag_home_intent_decoder;
bool ag_home_intent_record(ag_home_intent_decoder *decoder,const uint8_t *record,size_t bytes);
#endif
