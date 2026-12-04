#ifndef AG_HOME_SOURCE_PICKER_H
#define AG_HOME_SOURCE_PICKER_H
#include "actions.h"
#define AG_HOME_SOURCE_NAME_BYTES 128u
#define AG_HOME_SOURCE_PAGE_ITEMS 6u
typedef enum {AG_HOME_SOURCE_OTHER,AG_HOME_SOURCE_HDMI,AG_HOME_SOURCE_AV,
 AG_HOME_SOURCE_CAST,AG_HOME_SOURCE_MUSIC,AG_HOME_SOURCE_CHANNELS} ag_home_source_kind;
typedef struct {
 char id[AG_CONTROL_TARGET_BYTES],name[AG_HOME_SOURCE_NAME_BYTES];
 ag_home_source_kind kind;
 uint8_t enabled,signal_known,signal,active_known,active;
} ag_home_source_item;
typedef struct {
 uint64_t revision;
 unsigned count;
 ag_home_source_item items[AG_HOME_ACTION_MAX_SOURCES];
} ag_home_source_catalog;
/* Bounded owned UTF-8 display names and exact ASCII command IDs. Signal/active
 * metadata have explicit known bits. No signal is not an unavailable input.
 * This is caller-validated metadata, not native focus/playback authority. */
bool ag_home_source_catalog_valid(const ag_home_source_catalog *catalog);
/* Copy app bindings from base; bind enabled sources only, by exact ID. The
 * caller supplies one global newer/equal revision shared by UI and controls.
 * The resulting value is not installed/rebound automatically. */
bool ag_home_source_bindings(const ag_home_source_catalog *catalog,
 const ag_home_action_catalog *base,ag_home_action_catalog *out);
typedef enum {AG_HOME_SOURCE_FEEDBACK_NONE,AG_HOME_SOURCE_FEEDBACK_DISABLED,
 AG_HOME_SOURCE_FEEDBACK_REQUESTED,AG_HOME_SOURCE_FEEDBACK_FAILED,
 AG_HOME_SOURCE_FEEDBACK_UNCERTAIN,AG_HOME_SOURCE_FEEDBACK_REJECTED,
 AG_HOME_SOURCE_FEEDBACK_BUSY} ag_home_source_feedback;
typedef struct {
 uint64_t epoch,revision,generation;
 unsigned index;
 char id[AG_CONTROL_TARGET_BYTES];
 uint8_t channel_confirmed;
} ag_home_source_request;
typedef struct {bool closed,choose,unavailable;ag_home_source_request request;} ag_home_source_effect;
typedef enum {AG_HOME_SOURCE_INVALID=-1,AG_HOME_SOURCE_INACTIVE=0,
 AG_HOME_SOURCE_IGNORED=1,AG_HOME_SOURCE_UPDATED=2} ag_home_source_status;
typedef struct {
 uint64_t marker,epoch,last_ms,generation,pending_generation;
 ag_home_source_catalog catalog;
 unsigned selected,pressed_index,pending_index;
 uint8_t active,is_open,ok_pressed,press_consumed,pressed_confirmation,
  pressed_choice,confirming,confirm_choice,pending,pending_confirmed;
 ag_home_source_feedback feedback;
} ag_home_source_picker;
/* One owner, no I/O/allocations. Public fields are read-only to callers.
 * Scope changes close/cancel local state; rebind preserves selection by ID,
 * cancels held presses/confirmations and never reinterprets an old selection.
 * Pending UI cancellation cannot undo an already dispatched source command. */
bool ag_home_source_picker_init(ag_home_source_picker *picker,const ag_home_source_catalog *catalog,uint64_t now_ms);
bool ag_home_source_picker_scope(ag_home_source_picker *picker,uint64_t epoch,bool active,uint64_t now_ms);
bool ag_home_source_picker_rebind(ag_home_source_picker *picker,const ag_home_source_catalog *catalog,uint64_t now_ms);
bool ag_home_source_picker_open(ag_home_source_picker *picker,uint64_t epoch,uint64_t now_ms);
bool ag_home_source_picker_close(ag_home_source_picker *picker,uint64_t epoch,uint64_t now_ms);
/* Explicit local UI shortcut; never a synthetic remote key or switch. A channel
 * shortcut opens the same Cancel-default confirmation. Pending work must first
 * be cancelled by its owning menu adapter. */
bool ag_home_source_picker_focus(ag_home_source_picker *picker,uint64_t epoch,
 const char *id,bool channel_confirmation,uint64_t now_ms);
/* Copied native symbol/type/flags only, not SDK/evdev. Fresh OK down/up pair
 * required; navigation or unknown-key down consumes a held OK. Pending switch
 * blocks another selection; Back still closes. Channels (kind or exact ID TV)
 * first open a Cancel-default confirmation; a fresh pair after choosing Watch
 * emits the only channel switch intent. No native ACK or playback operation. */
ag_home_source_status ag_home_source_picker_native(ag_home_source_picker *picker,uint64_t epoch,
 int64_t symbol,int64_t type,int64_t flags,uint64_t now_ms,ag_home_source_effect *out);
bool ag_home_source_request_current(const ag_home_source_picker *picker,
 const ag_home_source_request *request,uint64_t now_ms);
/* REQUESTED is dispatch feedback, not selected-input/focus/playback proof.
 * Finish leaves the menu open; actual platform handoff belongs to the owner. */
bool ag_home_source_picker_finish(ag_home_source_picker *picker,const ag_home_source_request *request,
 ag_home_source_feedback feedback,uint64_t now_ms);
typedef struct {
 unsigned index;ag_home_source_item item;
 float x,y,w,h,target_scale;
 bool selected;
} ag_home_source_card;
typedef struct {
 bool is_open,empty,pending,confirmation,watch_selected;
 unsigned page,pages,count;
 ag_home_source_feedback feedback;
 ag_home_source_card cards[AG_HOME_SOURCE_PAGE_ITEMS];
} ag_home_source_view;
/* Renderer-neutral owned layout/text snapshot. Three columns/two rows, scale
 * focus without a yellow outline. Font rasterization/texture lifetime is a
 * separate renderer job; this creates no text assets or GPU resources. */
bool ag_home_source_picker_view(const ag_home_source_picker *picker,uint64_t now_ms,ag_home_source_view *out);
#endif
