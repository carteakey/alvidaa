#ifndef ARCGLASS_CONTROL_CLIENT_H
#define ARCGLASS_CONTROL_CLIENT_H

#include "control-message.h"

#define AG_CONTROL_DIRECTORY_BYTES 96u
#define AG_CONTROL_CLIENT_MAX_TIMEOUT_MS 20000u

typedef struct {
    /* Existing canonical absolute directory; final component must be0700 and
     * owned by peer_uid. Ancestors must be root/peer-owned, and writable shared
     * ancestors need sticky protection. No symlink components, dot/dotdot or
     * repeated slashes.
     * Fixed socket name control.sock must be0600, same owner. The trusted
     * supervisor supplies the exact service PID for this owned lifetime.
     */
    char directory[AG_CONTROL_DIRECTORY_BYTES];
    uint32_t peer_uid, peer_pid;
    unsigned timeout_ms;
} ag_control_client_config;
typedef enum {
    AG_CONTROL_CLIENT_REPLIED=0,
    AG_CONTROL_CLIENT_UNAVAILABLE=1,
    AG_CONTROL_CLIENT_CANCELLED=2,
    AG_CONTROL_CLIENT_TIMED_OUT=3,
    AG_CONTROL_CLIENT_BAD_REPLY=4,
    AG_CONTROL_CLIENT_IO_ERROR=5,
    AG_CONTROL_CLIENT_PEER_REJECTED=6,
    AG_CONTROL_CLIENT_UNSUPPORTED=7
} ag_control_client_outcome;
typedef struct {
    ag_control_client_outcome outcome;
    bool request_fully_sent;
    /* Always exact echoed identity and a valid coordinator completion. Before
     * a full frame, local failures are UNAVAILABLE/TRANSPORT. After a full frame
     * may have reached the peer, close itself can deliver EOF and dispatch:
     * cancellation, timeout, malformed/lost replies are UNCERTAIN. No retries.
     */
    ag_control_response response;
} ag_control_client_result;
typedef bool (*ag_control_client_cancelled)(void *user);

/* Synchronous worker-only transport. Never call exchange from input/render.
 * Validates filesystem identity and exact kernel peer UID/PID before sending.
 * One absolute CLOCK_MONOTONIC deadline covers connect/send/reply/EOF; nonblocking
 * socket+poll, EINTR and wake events never reset it. wake_fd is a borrowed
 * nonblocking read end of a cancellation pipe, or -1. cancel may be NULL.
 * The pipe must stay open until exchange returns. Callback is worker-thread,
 * bounded and nonblocking; it cannot reenter or mutate the request/config.
 * No files/dirs are created, no credential/vendor/HTTP/MQTT/key operation occurs.
 * Cooperating owned endpoint namespace is required; same-UID hostile renames
 * are outside this contract. Unknown platform credentials fail closed.
 * False means invalid API arguments, with out untouched and no I/O. Otherwise
 * true publishes exactly one result and closes all owned descriptors. Extents
 * must be valid and must not alias. No automatic connect/send retry.
 */
bool ag_control_client_config_valid(const ag_control_client_config *config);
bool ag_control_client_exchange(const ag_control_client_config *config,
    const ag_control_request *request, ag_control_client_cancelled cancel,
    void *user, int wake_fd, ag_control_client_result *out);

#endif
