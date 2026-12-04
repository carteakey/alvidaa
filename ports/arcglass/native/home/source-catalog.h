#ifndef AG_HOME_SOURCE_CATALOG_H
#define AG_HOME_SOURCE_CATALOG_H
#include "source-picker.h"
#define AG_HOME_SOURCE_WIRE_HEADER 24u
#define AG_HOME_SOURCE_WIRE_ITEM 228u
#define AG_HOME_SOURCE_WIRE_MAX (AG_HOME_SOURCE_WIRE_HEADER+AG_HOME_ACTION_MAX_SOURCES*AG_HOME_SOURCE_WIRE_ITEM)
/* Own AGS1 snapshot, not a vendor protocol. Header magic,4 zero bytes,
 * big-endian revision64/count32,4 zero bytes. Each item:96-byte ID,128-byte
 * UTF-8 name (both zero-padded), kind8, five flag bits,2 zero bytes.
 * Exact length; unknown flags/reserved bytes/duplicates fail atomically.
 * Revision belongs to the local requester, not native lifecycle authority. */
bool ag_home_source_catalog_encode(const ag_home_source_catalog *catalog,
 unsigned char *out,size_t capacity,size_t *bytes);
bool ag_home_source_catalog_decode(const unsigned char *data,size_t bytes,ag_home_source_catalog *out);
#endif
