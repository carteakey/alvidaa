/* MIT */
#include "c_api.h"
#include "presentation.hpp"
#include <fstream>
struct alvidaa_ui {
    bool navigationOnly,plexTrial,settingsTrial,journeyTrial=false;alvidaa_action action;alvidaa_announce announce=nullptr;alvidaa_setting_reader settings=nullptr;alvidaa_volume volume=nullptr;void *context;std::string trialApp;std::string status;bool guardBootApp;std::string bootIdentity;
    alvidaa::Presentation presentation;
    static bool dispatch(void *p,alvidaa::Action kind,const std::string& id,bool physical){auto *ui=static_cast<alvidaa_ui*>(p);return ui->action&&ui->action(ui->context,int(kind),id.c_str(),physical?1:0);}
    static void announce_text(void *p,const std::string& text){auto *ui=static_cast<alvidaa_ui*>(p);if(ui->announce)ui->announce(ui->context,text.c_str());}
    static bool read_setting(void *p,unsigned id,int& value,int& minimum,int& maximum){auto *ui=static_cast<alvidaa_ui*>(p);return ui->settings&&ui->settings(ui->context,id,&value,&minimum,&maximum);}
    static bool volume_changed(void *p,int level,bool muted){auto *ui=static_cast<alvidaa_ui*>(p);return ui->volume&&ui->volume(ui->context,level,muted?1:0);}
    static alvidaa::Hooks hooks(alvidaa_ui *ui){alvidaa::Hooks h;h.navigationOnly=ui->navigationOnly;h.plexTrial=ui->plexTrial;h.trialApp=ui->trialApp;h.settingsTrial=ui->settingsTrial;h.journeyTrial=ui->journeyTrial;h.guardBootApp=ui->guardBootApp;h.bootIdentity=ui->bootIdentity;h.context=ui;h.action=dispatch;h.announce=announce_text;h.setting=read_setting;h.volume=volume_changed;return h;}
    static std::string readBootIdentity(){
        std::ifstream file("/proc/sys/kernel/random/boot_id");
        std::string id;
        if(file>>id && id.size()==36 && id.find_first_not_of("0123456789abcdef-")==std::string::npos)return id;
        return {};
    }
    alvidaa_ui(int a,int s,alvidaa_action f,void *p,bool navigation=false,bool plex=false,bool settings=false,const char *trial="42",bool journey=false,bool guardBoot=false):navigationOnly(navigation||settings),plexTrial(plex),settingsTrial(settings),journeyTrial(journey),action(f),context(p),trialApp(trial),guardBootApp(guardBoot),bootIdentity(guardBoot?readBootIdentity():std::string()),presentation(a,s,hooks(this)){}
};
// Adapter callbacks share the native UI thread; completion polling must not block it.
int alvidaa_ui_set_native_settings_adapter(struct alvidaa_ui *ui,native_settings::Adapter adapter){return ui&&ui->presentation.shell.settingsAdapter(adapter);}
extern "C" {
struct alvidaa_ui *alvidaa_ui_open(int assets,int state,alvidaa_action f,void *context){try{return new alvidaa_ui(assets,state,f,context);}catch(...){return nullptr;}}
struct alvidaa_ui *alvidaa_ui_open_boot(int assets,int state,alvidaa_action f,void *context){try{return new alvidaa_ui(assets,state,f,context,false,false,false,"42",false,true);}catch(...){return nullptr;}}
struct alvidaa_ui *alvidaa_ui_open_navigation(int assets,int state){try{return new alvidaa_ui(assets,state,nullptr,nullptr,true);}catch(...){return nullptr;}}
struct alvidaa_ui *alvidaa_ui_open_settings_trial(int assets,int state){try{return new alvidaa_ui(assets,state,nullptr,nullptr,false,false,true);}catch(...){return nullptr;}}
struct alvidaa_ui *alvidaa_ui_open_plex_trial(int assets,int state,alvidaa_action f,void *context){return alvidaa_ui_open_app_trial(assets,state,f,context,"42");}
struct alvidaa_ui *alvidaa_ui_open_app_trial(int assets,int state,alvidaa_action f,void *context,const char *app){try{return app&&*app?new alvidaa_ui(assets,state,f,context,false,true,false,app):nullptr;}catch(...){return nullptr;}}
int alvidaa_ui_plex_trial_restored(struct alvidaa_ui *ui){return ui&&ui->presentation.shell.plexTrialRestored();}
int alvidaa_ui_plex_trial_key(struct alvidaa_ui *ui,unsigned step){return ui?int(ui->presentation.shell.plexTrialKey(step)):int(alvidaa::KeyCount);}
int alvidaa_ui_plex_trial(struct alvidaa_ui *ui,unsigned step){return ui&&ui->presentation.shell.plexTrial(step,alvidaa::Presentation::monotonicMs());}
int alvidaa_ui_settings_trial_read(struct alvidaa_ui *ui,int *value,int *minimum,int *maximum,int *qualified){bool q=false;if(!ui||!value||!minimum||!maximum||!qualified||!ui->presentation.shell.settingsTrialRead(*value,*minimum,*maximum,q))return 0;*qualified=q?1:0;return 1;}
int alvidaa_ui_settings_trial_step(struct alvidaa_ui *ui,int from,int to){return ui&&ui->presentation.shell.settingsTrialStep(from,to,alvidaa::Presentation::monotonicMs());}
int alvidaa_ui_settings_trial_result(struct alvidaa_ui *ui,int *result,int *setter_status){return ui&&result&&setter_status&&ui->presentation.shell.settingsTrialResult(*result,*setter_status);}
int alvidaa_ui_source_trial(struct alvidaa_ui *ui,const char *id){if(!ui||!id)return -1;try{return ui->presentation.shell.sourceTrial(id,alvidaa::Presentation::monotonicMs());}catch(...){return -1;}}
struct alvidaa_ui *alvidaa_ui_open_journey_trial(int assets,int state,alvidaa_action f,void *context){try{return new alvidaa_ui(assets,state,f,context,false,false,false,"42",true);}catch(...){return nullptr;}}
int alvidaa_ui_app_trial(struct alvidaa_ui *ui,const char *id){if(!ui||!id)return -1;try{return ui->presentation.shell.appTrial(id,alvidaa::Presentation::monotonicMs());}catch(...){return -1;}}
int alvidaa_ui_navigation(struct alvidaa_ui *ui,unsigned step,int key,int down){return ui&&key>=0&&key<int(alvidaa::KeyCount)&&(down==0||down==1)&&ui->presentation.shell.navigation(step,alvidaa::Key(key),down!=0,alvidaa::Presentation::monotonicMs());}
int alvidaa_ui_close(struct alvidaa_ui *ui){if(ui&&!ui->presentation.suspend())return 0;delete ui;return 1;}
void alvidaa_ui_set_announce(struct alvidaa_ui *ui,alvidaa_announce f){if(ui)ui->announce=f;}
void alvidaa_ui_set_volume(struct alvidaa_ui *ui,alvidaa_volume f){if(ui)ui->volume=f;}
void alvidaa_ui_set_settings_reader(struct alvidaa_ui *ui,alvidaa_setting_reader f){if(ui)ui->settings=f;}
int alvidaa_ui_suspend(struct alvidaa_ui *ui){return !ui||ui->presentation.suspend();}
void alvidaa_ui_resume(struct alvidaa_ui *ui){if(ui)ui->presentation.resume();}
void alvidaa_ui_str_resume(struct alvidaa_ui *ui){if(ui)ui->presentation.shell.onStrResume(alvidaa::Presentation::monotonicMs());}
void alvidaa_ui_app_refused(struct alvidaa_ui *ui){if(ui){ui->presentation.resume();ui->presentation.shell.appLaunchRefused();}}
void alvidaa_ui_set_no_signal(struct alvidaa_ui *ui,int active,const char *input_id,const char *label,unsigned step){if(ui)ui->presentation.shell.setNoSignal(active!=0,input_id?input_id:"",label?label:"",step);}
int alvidaa_ui_device_inputs(struct alvidaa_ui *ui,const char* json){return ui&&ui->presentation.shell.deviceInputs(json);}
int alvidaa_ui_save_view(struct alvidaa_ui *ui,int dir){return ui&&ui->presentation.shell.saveView(dir);}
int alvidaa_ui_restore_view(struct alvidaa_ui *ui,int dir){return ui&&ui->presentation.shell.restoreView(dir);}
int alvidaa_ui_key(struct alvidaa_ui *ui,int key,int down){return ui&&key>=0&&key<int(alvidaa::KeyCount)&&ui->presentation.shell.key(alvidaa::Key(key),down!=0,alvidaa::Presentation::monotonicMs());}
int alvidaa_ui_hotkey(struct alvidaa_ui *ui,int kind,const char *app_id,const char *name){return ui&&ui->presentation.shell.hotkey(kind,app_id,name,alvidaa::Presentation::monotonicMs());}
void alvidaa_ui_notify(struct alvidaa_ui *ui,const char *text){if(ui&&text&&*text)ui->presentation.shell.notifyText(text,alvidaa::Presentation::monotonicMs());}
void alvidaa_ui_native_log(struct alvidaa_ui *ui,const char *app_id,const char *status){if(ui&&app_id&&*app_id&&status&&*status)ui->presentation.shell.nativeLogReady(app_id,status,alvidaa::Presentation::monotonicMs());}
int alvidaa_ui_pointer(struct alvidaa_ui *ui,int x,int y,int activate,unsigned revision){return ui&&ui->presentation.shell.pointer(x,y,activate!=0,revision,alvidaa::Presentation::monotonicMs());}
const struct launcher_presentation *alvidaa_ui_presentation(struct alvidaa_ui *ui){return ui?&ui->presentation.interface:nullptr;}
unsigned alvidaa_ui_revision(struct alvidaa_ui *ui){return ui?ui->presentation.shell.revision():0;}
unsigned alvidaa_ui_missing(struct alvidaa_ui *ui){return ui?ui->presentation.shell.missingGlyphs():0;}
const char *alvidaa_ui_status(struct alvidaa_ui *ui){if(!ui)return "null";ui->status=ui->presentation.shell.status();return ui->status.c_str();}
}
