#ifndef AG_HOME_SOURCE_MENU_H
#define AG_HOME_SOURCE_MENU_H
#include "control-loop.h"
#include "source-picker.h"
typedef struct {
 uint64_t marker;
 ag_home_source_picker picker;
 ag_home_control_loop *control;
 bool owns_request;
 ag_home_source_request selection;
 ag_control_request command;
} ag_home_source_menu;
/* Single owner, borrowed control loop. No worker, socket, allocation or native
 * focus operation is added. The caller coordinates the loop's scope/catalog
 * with this menu and pumps that loop once, consuming its effect immediately.
 * Destroy/close the menu before destroying its borrowed loop. Fields read-only.
 * Initialize once per owned lifetime. Do not forward the returned choose intent
 * to controls again: native() already queues it, and its effect is diagnostic.
 * Catalog bindings use enabled IDs, not UI indices or CEC display names.
 */
bool ag_home_source_menu_init(ag_home_source_menu *menu,ag_home_control_loop *control,
 const ag_home_source_catalog *catalog,uint64_t now_ms);
bool ag_home_source_menu_scope(ag_home_source_menu *menu,uint64_t epoch,bool active,uint64_t now_ms);
bool ag_home_source_menu_rebind(ag_home_source_menu *menu,const ag_home_source_catalog *catalog,uint64_t now_ms);
bool ag_home_source_menu_open(ag_home_source_menu *menu,uint64_t epoch,uint64_t now_ms);
bool ag_home_source_menu_close(ag_home_source_menu *menu,uint64_t epoch,uint64_t now_ms);
ag_home_source_status ag_home_source_menu_native(ag_home_source_menu *menu,uint64_t epoch,
 int64_t symbol,int64_t type,int64_t flags,uint64_t now_ms,ag_home_source_effect *out);
/* Accepts only this menu's exact owned drained command. Stale results never
 * publish their payload. REQUESTED leaves the menu open and does not select
 * an active source, grant focus, hide Home or prove playback. No auto retry.
 */
ag_home_source_status ag_home_source_menu_consume(ag_home_source_menu *menu,
 const ag_home_control_effect *effect,uint64_t now_ms);
bool ag_home_source_menu_view(const ag_home_source_menu *menu,uint64_t now_ms,ag_home_source_view *out);
#endif
