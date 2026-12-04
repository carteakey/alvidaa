#ifndef AG_HOME_BINDINGS_H
#define AG_HOME_BINDINGS_H
#include "actions.h"
#define AG_HOME_BINDINGS_BYTES 8192u
/* Reviewed exact IDs, never name matching or URLs:
 * arcglass-bindings 1\nrevision <uint64>\nfavorite <0..5> <app-id>\napp <0..10> <app-id>\n
 * Missing bindings stay unavailable. Grid1 Sources,2 Channels and10 Stock Home
 * are local shell controls and cannot be rebound to app commands. No files,
 * discovery, provider or GPU calls; failure leaves output untouched. */
bool ag_home_bindings_parse(const char *data,size_t bytes,ag_home_action_catalog *out);
#endif
