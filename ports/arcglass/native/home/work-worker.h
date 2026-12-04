#ifndef AG_HOME_WORK_WORKER_H
#define AG_HOME_WORK_WORKER_H
#include "shell.h"
#include "load-assets.h"
#include "source-fetch.h"
typedef enum {AG_HOME_WORK_ASSET=1,AG_HOME_WORK_MODAL,AG_HOME_WORK_SAVE,AG_HOME_WORK_SOURCES} ag_home_work_kind;
typedef struct {
 uint64_t token;
 ag_home_work_kind kind;
 ag_home_runtime_work asset;
 ag_home_modal_work modal;
 ag_home_preference_job save;
 uint64_t source_revision;
} ag_home_work_request;
typedef struct {
 ag_home_work_request request;
 bool prepared;
 ag_home_loaded_assets assets;
 ag_home_texture page;
 ag_home_preferences_save_status saved;
 ag_home_source_catalog sources;
 char error[192];
} ag_home_work_result;
typedef struct {
 char pack_directory[512];
 ag_home_catalog reference;
 ag_home_wallpaper_catalog choices;
 /* Already-owned data fd is duplicated at creation, never opened by pathname.
  * font is immutable borrowed storage, retained through join. The worker owns
  * a small frost-crop cache refreshed on wallpaper revision changes. */
 int private_data_fd;
 const ag_home_modal_font *font;
 unsigned source_port,source_timeout_ms;
} ag_home_work_config;
typedef struct ag_home_work_worker ag_home_work_worker;
/* Management-only creation/join. One serialized CPU/storage/read worker,
 * one mailbox, no GPU/vendor/command/MQTT operation. No file load before submit.
 * Owner submit/take use trylock and never wait/allocate. Contention leaves
 * ownership with caller. Exact monotonic outer tokens prevent replay. */
ag_home_work_worker *ag_home_work_worker_create(const ag_home_work_config *config);
bool ag_home_work_worker_submit(ag_home_work_worker *worker,const ag_home_work_request *request);
bool ag_home_work_worker_take(ag_home_work_worker *worker,ag_home_work_result *out);
bool ag_home_work_worker_stop(ag_home_work_worker *worker);
bool ag_home_work_worker_exited(const ag_home_work_worker *worker);
/* Join may wait for an in-flight filesystem operation: supervisor deadline and
 * process isolation remain necessary for a production kernel/I/O hang. Failed
 * join retains all storage/fds. Successful join releases undelivered buffers. */
bool ag_home_work_worker_destroy(ag_home_work_worker *worker);
void ag_home_work_result_release(ag_home_work_result *result);
#endif
