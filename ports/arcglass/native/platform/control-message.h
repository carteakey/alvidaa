#ifndef ARCGLASS_CONTROL_MESSAGE_H
#define ARCGLASS_CONTROL_MESSAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AG_CONTROL_FRAME_BYTES 128u
#define AG_CONTROL_TARGET_BYTES 96u

/* ArcGlass-owned local IPC, not a vendor protocol or native focus/key API.
 * Commands are restricted to exact target identities. Never carry a URL,
 * filesystem path, key code, shell command, token or credential here.
 */
typedef enum {
    AG_CONTROL_APP=1, AG_CONTROL_SOURCE=2,
    AG_CONTROL_STOCK_SETTINGS=3, AG_CONTROL_STOCK_HOME=4
} ag_control_kind;
typedef enum {
    AG_CONTROL_REQUESTED=0, AG_CONTROL_UNAVAILABLE=1, AG_CONTROL_REJECTED=2,
    AG_CONTROL_FAILED=3, AG_CONTROL_UNCERTAIN=4
} ag_control_status;
typedef enum {
    AG_CONTROL_REASON_NONE=0, AG_CONTROL_REASON_UNSUPPORTED=1,
    AG_CONTROL_REASON_TARGET=2, AG_CONTROL_REASON_TRANSPORT=3,
    AG_CONTROL_REASON_DEADLINE=4
} ag_control_reason;

typedef struct {
    ag_control_kind kind;
    uint64_t token, epoch, revision;
    char target[AG_CONTROL_TARGET_BYTES];
} ag_control_request;
typedef struct {
    ag_control_request request;
    ag_control_status status;
    ag_control_reason reason;
} ag_control_response;

/* One immutable request per connected transport. Sender half-closes its write
 * direction after128 bytes; receiver verifies EOF before dispatch. Reply is128
 * bytes then EOF. No pipelining, retry or replay authority is implied. A lost
 * reply/deadline after sending may mean the command already ran: UNCERTAIN,
 * never a reason to automatically resend. REQUESTED means submitted only, not
 * observed foreground, selected input, settings visibility or native focus.
 * The connection adapter separately validates private endpoint/peer identity,
 * deadlines, lease and lifetime. A local epoch is bookkeeping, not provenance.
 *
 * Request layout: AGC1, opcode, three zero bytes, token/epoch/revision as three
 * big-endian uint64 words, then96-byte NUL/zero-padded ASCII target. All three
 * words are positive. APP/SOURCE target is1..95 [A-Za-z0-9_.:-] characters;
 * SETTINGS/HOME requires an empty target. Replies use AGR1, opcode/status/reason/
 * zero and exact copied words/target. Known status/reason pairs only.
 * Codecs perform no allocation, I/O or platform calls. Extents must be valid
 * and must not alias.
 * Encode failure leaves destination untouched; decode failure leaves out
 * untouched. Encoders require capacity>=128, decoders require exactly128 bytes.
 */
bool ag_control_request_valid(const ag_control_request *request);
bool ag_control_response_valid(const ag_control_response *response);
bool ag_control_request_equal(const ag_control_request *a, const ag_control_request *b);
bool ag_control_response_matches(const ag_control_response *response,
    const ag_control_request *request);
bool ag_control_request_encode(const ag_control_request *request,
    unsigned char *out, size_t capacity);
bool ag_control_request_decode(const unsigned char *data, size_t bytes,
    ag_control_request *out);
bool ag_control_response_encode(const ag_control_response *response,
    unsigned char *out, size_t capacity);
bool ag_control_response_decode(const unsigned char *data, size_t bytes,
    ag_control_response *out);

#endif
