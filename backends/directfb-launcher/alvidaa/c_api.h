/* MIT */
#ifndef ALVIDAA_NATIVE_C_API_H
#define ALVIDAA_NATIVE_C_API_H
#include "../launcher.h"
#ifdef __cplusplus
extern "C" {
#endif
struct alvidaa_ui;
typedef int (*alvidaa_action)(void *,int,const char *,int);
typedef void (*alvidaa_announce)(void *,const char *);
typedef int (*alvidaa_setting_reader)(void *,unsigned,int *,int *,int *);
void alvidaa_ui_set_settings_reader(struct alvidaa_ui *,alvidaa_setting_reader);
typedef int (*alvidaa_volume)(void *,int level,int muted);
// Called when a volume or mute step settles; nonzero replaces the text toast.
void alvidaa_ui_set_volume(struct alvidaa_ui *,alvidaa_volume);
void alvidaa_ui_set_announce(struct alvidaa_ui *,alvidaa_announce);
struct alvidaa_ui *alvidaa_ui_open(int assets,int state,alvidaa_action,void *context);
struct alvidaa_ui *alvidaa_ui_open_boot(int assets,int state,alvidaa_action,void *context);
struct alvidaa_ui *alvidaa_ui_open_navigation(int assets,int state);
struct alvidaa_ui *alvidaa_ui_open_plex_trial(int assets,int state,alvidaa_action,void *context);
// The same finite trial for any catalog app tile; app "42" is the Plex trial.
struct alvidaa_ui *alvidaa_ui_open_app_trial(int assets,int state,alvidaa_action,void *context,const char *app);
int alvidaa_ui_plex_trial_restored(struct alvidaa_ui *);
int alvidaa_ui_plex_trial_key(struct alvidaa_ui *,unsigned step);
int alvidaa_ui_plex_trial(struct alvidaa_ui *,unsigned step);
int alvidaa_ui_navigation(struct alvidaa_ui *,unsigned step,int key,int down);
// Settings trial: navigation-only UI plus one supervised adapter volume step.
struct alvidaa_ui *alvidaa_ui_open_settings_trial(int assets,int state);
int alvidaa_ui_settings_trial_read(struct alvidaa_ui *,int *value,int *minimum,int *maximum,int *qualified);
int alvidaa_ui_settings_trial_step(struct alvidaa_ui *,int from,int to);
// 1 once the step settled: result is native_settings::Result, setter_status the raw send status.
int alvidaa_ui_settings_trial_result(struct alvidaa_ui *,int *result,int *setter_status);
// Source trial: activate the named Dock input tile through the ordinary tile path.
// -1 not listed (yet), 1 activation ran; the caller checks the shared session.
int alvidaa_ui_source_trial(struct alvidaa_ui *,const char *id);
// Journey trial: the normal production UI; alvidaa_ui_app_trial activates the
// named Apps tile through the ordinary tile path. -1 not listed (yet), 1 ran.
struct alvidaa_ui *alvidaa_ui_open_journey_trial(int assets,int state,alvidaa_action,void *context);
int alvidaa_ui_app_trial(struct alvidaa_ui *,const char *id);
// 0 retains the live object, raster and adapter context: keep polling and retry.
// Only a successful close deletes the object. NULL close/suspend succeeds.
int alvidaa_ui_close(struct alvidaa_ui *);
int alvidaa_ui_suspend(struct alvidaa_ui *);
void alvidaa_ui_resume(struct alvidaa_ui *);
void alvidaa_ui_str_resume(struct alvidaa_ui *);
// Resume after a refused app admission (graphics never released) with a short notice.
void alvidaa_ui_app_refused(struct alvidaa_ui *);
void alvidaa_ui_set_no_signal(struct alvidaa_ui *,int active,const char *input_id,const char *label,unsigned step);
int alvidaa_ui_device_inputs(struct alvidaa_ui *,const char *json);
int alvidaa_ui_save_view(struct alvidaa_ui *,int owned_directory);
int alvidaa_ui_restore_view(struct alvidaa_ui *,int owned_directory);
int alvidaa_ui_key(struct alvidaa_ui *,int key,int down);
int alvidaa_ui_hotkey(struct alvidaa_ui *,int kind,const char *app_id,const char *name);
void alvidaa_ui_notify(struct alvidaa_ui *,const char *text);
void alvidaa_ui_native_log(struct alvidaa_ui *,const char *app_id,const char *status);
int alvidaa_ui_pointer(struct alvidaa_ui *,int x,int y,int activate,unsigned displayed_revision);
const struct launcher_presentation *alvidaa_ui_presentation(struct alvidaa_ui *);
unsigned alvidaa_ui_revision(struct alvidaa_ui *);
unsigned alvidaa_ui_missing(struct alvidaa_ui *);
const char *alvidaa_ui_status(struct alvidaa_ui *);
#ifdef __cplusplus
}
#include "../native_settings_contracts.hpp"
// Native C++ integration only. C callers retain the nine-control legacy reader.
// The adapter is copied; its context must outlive the UI and unsettled requests.
// Do not install an adapter that waits for network/tuner/PIN completion here.
int alvidaa_ui_set_native_settings_adapter(struct alvidaa_ui *,native_settings::Adapter);
#endif
#endif
