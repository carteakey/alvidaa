#ifndef ARCGLASS_HOME_ACTIONS_H
#define ARCGLASS_HOME_ACTIONS_H

#include "scene.h"
#include "control-message.h"

#define AG_HOME_ACTION_MAX_SOURCES 32u

/* Exact caller-validated catalogue bindings, never application names, URL
 * guesses or fuzzy matches. kind0 plus an empty target means unavailable.
 * Home stock reversion is intentionally not a bindable grid/favourite action:
 * it requires the separate explicit confirmation entry point below.
 */
typedef struct {
    ag_control_kind kind;
    char target[AG_CONTROL_TARGET_BYTES];
} ag_home_action_binding;
typedef struct {
    uint64_t revision;
    ag_home_action_binding favorites[AG_HOME_FAVORITES];
    ag_home_action_binding apps[AG_HOME_APPS];
    ag_home_action_binding sources[AG_HOME_ACTION_MAX_SOURCES];
    unsigned source_count;
} ag_home_action_catalog;

typedef enum {
    AG_HOME_ACTION_INVALID = -1,
    AG_HOME_ACTION_INACTIVE = 0,
    AG_HOME_ACTION_IGNORED = 1,
    AG_HOME_ACTION_QUEUED = 2,
    AG_HOME_ACTION_LOCAL = 3,
    AG_HOME_ACTION_BUSY = 4,
    AG_HOME_ACTION_UNAVAILABLE = 5
} ag_home_action_status;
typedef enum {
    AG_HOME_ACTION_COMPLETION_INVALID = -1,
    AG_HOME_ACTION_COMPLETION_STALE = 0,
    AG_HOME_ACTION_COMPLETION_ACCEPTED = 1
} ag_home_action_completion;
typedef struct {
    bool open_sources;
    bool has_result;
    ag_control_response result;
} ag_home_action_effect;

/* Allocation-free, single-owner coordinator. This module has no sockets, I/O,
 * timers, GPU or platform calls. The catalogue is copied by value. A local scope
 * is bookkeeping supplied by a future validated provider, never focus/auth proof.
 * Keep one coordinator for one owned lifetime. Before reinitializing, revoke
 * every worker/callback from its previous lifetime. Input/output buffers must
 * have the declared extent and may not alias this coordinator or each other.
 */
typedef struct {
    uint64_t marker, epoch, last_ms, last_token;
    ag_home_action_catalog catalog;
    ag_control_request queued, running;
    uint8_t active, has_queued, in_flight, running_cancelled;
} ag_home_actions;

bool ag_home_action_catalog_valid(const ag_home_action_catalog *catalog);
bool ag_home_actions_init(ag_home_actions *actions,
    const ag_home_action_catalog *catalog, uint64_t now_ms);
/* Activation needs a strictly newer positive epoch. Current/newer deactivation
 * is accepted. Scope change cancels queued work, never the outstanding worker.
 * That dispatched command may already have executed; completion must drain it.
 */
bool ag_home_actions_scope(ag_home_actions *actions, uint64_t epoch,
    bool active, uint64_t now_ms);
/* Only a strictly newer binding revision is accepted. Pending work is cancelled;
 * already dispatched work remains occupied and becomes stale. No retry/coalesce.
 */
bool ag_home_actions_rebind(ag_home_actions *actions,
    const ag_home_action_catalog *catalog, uint64_t now_ms);

/* Favourite intent.index is the stable favourite identity from runtime/scene,
 * not the current dock display slot. APP uses the exact grid index. SOURCES is
 * a local menu effect, not a vendor source/menu command. SETTINGS queues the
 * narrow stock-settings request; a backend may truthfully return unavailable.
 * NONE/WALLPAPERS/DOCK_ORDER are ignored (handled elsewhere). At most one side
 * effect command is queued OR running; busy refusal never replaces an action.
 * Every function clears effect, including invalid/inactive/busy operations.
 */
ag_home_action_status ag_home_actions_submit(ag_home_actions *actions,
    uint64_t epoch, ag_home_scene_intent intent, uint64_t now_ms,
    ag_home_action_effect *effect);
ag_home_action_status ag_home_actions_source(ag_home_actions *actions,
    uint64_t epoch, unsigned source_index, uint64_t now_ms,
    ag_home_action_effect *effect);
/* Caller obtains confirmation in its own UI before passing confirmed=true.
 * This only requests stock Home presentation. It does NOT restore default-Home,
 * startup policy or key routing; those require a separately validated recovery.
 */
ag_home_action_status ag_home_actions_stock_home(ag_home_actions *actions,
    uint64_t epoch, bool confirmed, uint64_t now_ms,
    ag_home_action_effect *effect);

/* Copy request to a single control worker. No transport work occurs here. A
 * dispatched request cannot be retried automatically after timeout/disconnect:
 * its result may be UNCERTAIN and it may already have reached the TV backend.
 * False leaves out and state unchanged. Caller posts exact response to owner.
 */
bool ag_home_actions_take(ag_home_actions *actions, uint64_t now_ms,
    ag_control_request *out);
/* Non-mutating look at the queued request for a same-owner worker handoff.
 * If worker submission succeeds, call take at the same time before any scope,
 * rebind or other action mutation. A refused worker submit leaves this queue
 * cancellable and performs no dispatch. False leaves out unchanged. */
bool ag_home_actions_peek(const ag_home_actions *actions,uint64_t now_ms,
    ag_control_request *out);
/* Cancel only this exact queued/running identity. Queued work is removed;
 * running work keeps its slot and its eventual completion becomes stale.
 * This does not undo a command which may already have reached the backend. */
bool ag_home_actions_cancel(ag_home_actions *actions,
    const ag_control_request *request,uint64_t now_ms);
/* Exact known stale completion frees only that worker slot and emits no visible
 * result. Foreign/duplicate/malformed completion changes nothing. REQUESTED is
 * dispatch notification only; no outcome here hides/shows Home, grants focus,
 * confirms playback, derives app exit or commands automatic return.
 */
ag_home_action_completion ag_home_actions_complete(ag_home_actions *actions,
    const ag_control_response *response, uint64_t now_ms,
    ag_home_action_effect *effect);

#endif
