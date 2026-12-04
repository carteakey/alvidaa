#ifndef AG_HOME_SHELL_H
#define AG_HOME_SHELL_H
#include "runtime.h"
#include "source-menu.h"
#include "modal-paint.h"
typedef enum {AG_HOME_TRANSITION_NONE,AG_HOME_TRANSITION_APP,AG_HOME_TRANSITION_SOURCE,
 AG_HOME_TRANSITION_SETTINGS,AG_HOME_TRANSITION_STOCK} ag_home_transition;
typedef struct {
 ag_home_action_status action_status;
 ag_home_transition transition; /* Invalidate lifecycle eligibility before poll. */
 bool preferences_changed,closed_modal;
} ag_home_shell_effect;
typedef struct {
 uint64_t token,epoch,asset_revision,generation;
 unsigned wallpaper_index;
 ag_home_modal_content content;
} ag_home_modal_work;
typedef struct {
 uint64_t marker,last_ms,modal_serial,modal_generation;
 ag_home_runtime home;
 ag_home_source_menu sources;
 ag_home_control_loop *control; /* Borrowed, one owner. */
 ag_home_modal_work running,loaded;
 ag_control_request recovery_command;
 ag_home_source_feedback recovery_feedback;
 ag_control_response last_result;
 ag_home_action_status refusal;
 bool recovery,watch,pressed,consumed,pressed_watch,recovery_pending;
 bool modal_busy,modal_loaded,modal_failed,faulted,has_result,retry_held,source_refresh_failed;
 unsigned stock_tile; /* Explicit grid index, or AG_HOME_APPS to disable. */
} ag_home_shell;
/* Portable production composition, no native registration/focus/ACK. Initialize
 * once; borrowed loop/catalogs outlive shell and all work. Caller supplies the
 * validated12+slot12 wallpaper profile, exact bindings and private endpoint.
 * stock_tile is explicitly labelled stock Home by the caller, not a bindable
 * backend identity. It always opens a Cancel-default confirmation first. */
bool ag_home_shell_init(ag_home_shell *shell,ag_home_control_loop *control,
 const ag_home_scene_assets *assets,const ag_home_wallpaper_catalog *choices,
 unsigned current,const ag_home_preferences *preferences,const ag_home_source_catalog *sources,
 unsigned stock_tile,uint64_t now_ms);
bool ag_home_shell_scope(ag_home_shell *shell,uint64_t epoch,bool active,uint64_t now_ms);
bool ag_home_shell_sources_rebind(ag_home_shell *shell,const ag_home_source_catalog *sources,
 const ag_home_action_catalog *bindings,uint64_t now_ms);
bool ag_home_shell_open_sources(ag_home_shell *shell,uint64_t epoch,uint64_t now_ms);
bool ag_home_shell_open_recovery(ag_home_shell *shell,uint64_t epoch,uint64_t now_ms);
bool ag_home_shell_retry_modal(ag_home_shell *shell,uint64_t epoch,uint64_t now_ms);
ag_home_input_status ag_home_shell_native(ag_home_shell *shell,uint64_t epoch,
 int64_t symbol,int64_t type,int64_t flags,uint64_t now_ms,ag_home_shell_effect *effect);
ag_home_input_status ag_home_shell_tick(ag_home_shell *shell,uint64_t epoch,uint64_t now_ms,ag_home_shell_effect *effect);
/* Single owner poll; never call control_poll separately for this shell. Does
 * not turn dispatch replies into scope, source or app-exit observations. */
bool ag_home_shell_poll(ag_home_shell *shell,uint64_t now_ms,ag_home_control_effect *effect);
/* CPU worker value snapshot; ordinary hover does not repaint. Completion
 * prevalidates then calls the owner upload callback with prepared RGB bytes.
 * Stale jobs drain with no GPU call. Callback true promises whole slot12 commit;
 * context loss must be reported separately by faulting the shell. */
bool ag_home_shell_take_modal(ag_home_shell *shell,uint64_t now_ms,ag_home_modal_work *out);
bool ag_home_shell_modal_current(const ag_home_shell *shell,const ag_home_modal_work *work,uint64_t now_ms);
typedef bool (*ag_home_modal_upload)(void *user);
ag_home_runtime_completion ag_home_shell_complete_modal(ag_home_shell *shell,
 const ag_home_modal_work *work,bool prepared,ag_home_modal_upload upload,void *user,uint64_t now_ms);
bool ag_home_shell_build(ag_home_shell *shell,int hour,int minute,uint64_t now_ms,
 ag_home_quad *quads,size_t capacity,size_t *count,bool *waiting);
/* Irreversible for this lifetime. Stops control submissions/drawing; management
 * owns worker stop/join and surface teardown. No backend rollback claim. */
void ag_home_shell_fault(ag_home_shell *shell);
#endif
