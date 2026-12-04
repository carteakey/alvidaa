#ifndef AG_HOME_SOURCE_FETCH_H
#define AG_HOME_SOURCE_FETCH_H
#include "source-catalog.h"
#include "control-client.h"
/* Worker-only GET of fixed/api/native-sources on127.0.0.1. No DNS, credentials,
 * redirects, command paths, TLS or automatic retries. One monotonic deadline
 * covers connect/send/EOF, max2s, headers<=2048/body<=wire max. The service is
 * observational only; this TCP read cannot establish native focus/ownership.
 * Other local same-UID processes are outside this trust boundary. */
bool ag_home_source_fetch(unsigned port,uint64_t revision,unsigned timeout_ms,
 ag_control_client_cancelled cancelled,void *user,int wake_fd,ag_home_source_catalog *out);
#endif
