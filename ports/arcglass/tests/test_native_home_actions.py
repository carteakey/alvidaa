"""Exact native action coordination. No socket, GPU, provider, TV or network."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(shutil.which('cc'), 'Host C compiler required')
class NativeHomeActionsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.directory.cleanup)
        source = Path(cls.directory.name) / 'action-fixture.c'
        source.write_text(cls.FIXTURE)
        cls.binary = Path(cls.directory.name) / 'action-fixture'
        sources = [ROOT / 'native/home' / (name + '.c') for name in
                   ['actions', 'runtime', 'scene', 'input', 'preferences',
                    'preference-jobs', 'wallpaper-picker']]
        sources += [ROOT / 'native/platform' / (name + '.c') for name in
                    ['control-message', 'native-key-symbols']]
        result = subprocess.run([
            'cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
            '-I' + str(ROOT / 'native/home'), '-I' + str(ROOT / 'native/platform'),
            str(source), *map(str, sources), '-lm', '-o', str(cls.binary)
        ], capture_output=True, text=True, timeout=30)
        if result.returncode:
            raise RuntimeError(result.stderr)

    def run_case(self, name):
        result = subprocess.run([str(self.binary), name], capture_output=True,
                                text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), 'passed ' + name)

    def test_runtime_reordered_favorite_effect_dispatches_stable_exact_identity(self):
        self.run_case('runtime-favorite')

    def test_sources_is_local_and_settings_result_never_changes_home_scope(self):
        self.run_case('menus')

    def test_busy_side_effect_requests_are_refused_instead_of_coalesced(self):
        self.run_case('busy')

    def test_scope_change_cancels_queued_work_before_dispatch(self):
        self.run_case('queued-scope')

    def test_dispatched_scope_revocation_retains_slot_until_stale_completion(self):
        self.run_case('running-scope')

    def test_catalog_rebind_cancels_queued_and_suppresses_old_running_outcome(self):
        self.run_case('rebind')

    def test_source_index_dispatches_exact_catalog_identity_or_rejects(self):
        self.run_case('sources')

    def test_stock_home_requires_confirmation_and_cannot_be_hidden_in_bindings(self):
        self.run_case('stock-home')

    def test_foreign_duplicate_and_invalid_result_cannot_release_current_job(self):
        self.run_case('completion')

    def test_uncertain_result_is_visible_but_has_no_automatic_retry_or_focus_effect(self):
        self.run_case('uncertain')

    def test_malformed_binding_catalogs_are_rejected_without_partial_publication(self):
        self.run_case('catalog')

    def test_stale_time_scope_and_token_exhaustion_leave_state_and_output_intact(self):
        self.run_case('limits')

    FIXTURE = r'''
#include "actions.h"
#include "runtime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint64_t now;
static ag_home_action_catalog catalog(void) {
    ag_home_action_catalog result={.revision=1,.source_count=2};
    for (unsigned i=0;i<AG_HOME_FAVORITES;i++) {
        result.favorites[i].kind=AG_CONTROL_APP;
        snprintf(result.favorites[i].target,AG_CONTROL_TARGET_BYTES,"app-%u",i);
    }
    for (unsigned i=0;i<AG_HOME_APPS;i++) {
        result.apps[i].kind=AG_CONTROL_APP;
        snprintf(result.apps[i].target,AG_CONTROL_TARGET_BYTES,"grid-%u",i);
    }
    result.apps[1]=(ag_home_action_binding){0}; /* Scene routes this tile locally. */
    result.sources[0].kind=result.sources[1].kind=AG_CONTROL_SOURCE;
    strcpy(result.sources[0].target,"HDMI3");strcpy(result.sources[1].target,"AirPlay");
    assert(ag_home_action_catalog_valid(&result));return result;
}
static ag_home_actions initialized(void) {
    ag_home_actions result;ag_home_action_catalog bindings=catalog();now=0;
    assert(ag_home_actions_init(&result,&bindings,now));
    /* Caller mutation cannot retarget the copied coordinator catalogue. */
    strcpy(bindings.favorites[0].target,"changed-caller-storage");
    assert(ag_home_actions_scope(&result,1,true,++now));return result;
}
static ag_home_action_status favorite(ag_home_actions *a,unsigned index) {
    ag_home_action_effect e={.open_sources=true,.has_result=true};
    ag_home_action_status status=ag_home_actions_submit(a,a->epoch,
        (ag_home_scene_intent){AG_HOME_INTENT_FAVORITE,index},++now,&e);
    assert(!e.open_sources&&!e.has_result);return status;
}
static ag_control_request take(ag_home_actions *a) {
    ag_control_request request;assert(ag_home_actions_take(a,++now,&request));
    assert(ag_control_request_valid(&request));return request;
}
static ag_control_response reply(ag_control_request request,ag_control_status status,
    ag_control_reason reason) {
    ag_control_response result={.request=request,.status=status,.reason=reason};
    assert(ag_control_response_valid(&result));return result;
}
static void accepted(ag_home_actions *a,ag_control_request request) {
    ag_control_response response=reply(request,AG_CONTROL_REQUESTED,AG_CONTROL_REASON_NONE);
    ag_home_action_effect e;
    assert(ag_home_actions_complete(a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_ACCEPTED);
    assert(e.has_result&&!e.open_sources&&e.result.status==AG_CONTROL_REQUESTED);
}
static ag_home_scene_assets assets(void) {
    ag_home_scene_assets a={.revision=1,.texture_count=13};
    ag_home_sprite full={.texture_index=3,.uv={0,0,1,1}};
    a.wallpaper=a.deck_blur=a.grid_frost=a.grid_deck_blur=a.glass_tint=
        a.shelf_shadow=a.focus_shadow=a.topbar=a.top_focus=a.title=full;
    a.wallpaper.texture_index=0;a.deck_blur.texture_index=1;
    a.grid_frost.texture_index=a.grid_deck_blur.texture_index=2;
    for(unsigned i=0;i<AG_HOME_FAVORITES;i++)a.favorites[i]=full;
    for(unsigned i=0;i<AG_HOME_APPS;i++)a.apps[i]=full;
    for(unsigned i=0;i<AG_HOME_CLOCK_GLYPHS;i++)a.glyphs[i]=(ag_home_glyph){
        .sprite=full,.width=20,.height=40,.advance=i==10?8:18};
    return a;
}
static void runtime_favorite(void) {
    ag_home_actions actions=initialized();
    ag_home_preferences preferences;assert(ag_home_preferences_defaults(&preferences));
    const uint8_t order[6]={5,2,3,0,4,1};memcpy(preferences.favorite_order,order,6);
    ag_home_wallpaper_catalog choices={.page_count=1,.count=1};
    strcpy(choices.pages[0],"page-0.rgb");strcpy(choices.items[0].id,preferences.wallpaper_id);
    strcpy(choices.items[0].bundle,"wall-current");
    ag_home_scene_assets prepared=assets();ag_home_runtime runtime;
    assert(ag_home_runtime_init(&runtime,&prepared,&choices,0,&preferences,now));
    assert(ag_home_runtime_scope(&runtime,1,true,++now));
    ag_home_runtime_effect input;
    assert(ag_home_runtime_native(&runtime,1,0xf00b,1,0,++now,&input)==AG_HOME_INPUT_UPDATED);
    assert(ag_home_runtime_native(&runtime,1,0xf00b,2,0,++now,&input)==AG_HOME_INPUT_UPDATED);
    assert(input.action.kind==AG_HOME_INTENT_FAVORITE&&input.action.index==5);
    ag_home_action_effect result;
    assert(ag_home_actions_submit(&actions,1,input.action,++now,&result)==AG_HOME_ACTION_QUEUED);
    ag_control_request request=take(&actions);
    assert(!strcmp(request.target,"app-5")&&request.kind==AG_CONTROL_APP);
    accepted(&actions,request);
    assert(runtime.input.active&&runtime.input.epoch==1&&runtime.scene.index==0);
    assert(!memcmp(runtime.scene.favorite_order,order,6));
    assert(ag_home_preference_jobs_state(&runtime.preferences)==AG_HOME_PREFERENCE_JOB_CLEAN);
}
static void menus(void) {
    ag_home_actions a=initialized();ag_home_action_effect e;
    assert(ag_home_actions_submit(&a,1,(ag_home_scene_intent){AG_HOME_INTENT_SOURCES,1},++now,&e)==AG_HOME_ACTION_LOCAL);
    assert(e.open_sources&&!e.has_result&&!a.has_queued&&!a.in_flight);
    assert(ag_home_actions_submit(&a,1,(ag_home_scene_intent){AG_HOME_INTENT_SETTINGS,0},++now,&e)==AG_HOME_ACTION_QUEUED);
    assert(!e.open_sources&&!e.has_result);
    ag_control_request request=take(&a);assert(request.kind==AG_CONTROL_STOCK_SETTINGS&&!request.target[0]);
    ag_control_response response=reply(request,AG_CONTROL_UNAVAILABLE,AG_CONTROL_REASON_UNSUPPORTED);
    assert(ag_home_actions_complete(&a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_ACCEPTED);
    assert(e.has_result&&e.result.status==AG_CONTROL_UNAVAILABLE&&a.active&&a.epoch==1);
    ag_control_request sentinel={.kind=AG_CONTROL_APP,.token=77};ag_control_request output=sentinel;
    assert(!ag_home_actions_take(&a,++now,&output)&&!memcmp(&output,&sentinel,sizeof(output)));
}
static void busy(void) {
    ag_home_actions a=initialized();assert(favorite(&a,0)==AG_HOME_ACTION_QUEUED);
    ag_control_request first=a.queued;ag_home_action_effect e;
    for (unsigned i=0;i<1000;i++) {
        assert(favorite(&a,(i+1)%6)==AG_HOME_ACTION_BUSY);
        assert(ag_control_request_equal(&a.queued,&first));
        assert(ag_home_actions_submit(&a,1,(ag_home_scene_intent){AG_HOME_INTENT_SOURCES,1},++now,&e)==AG_HOME_ACTION_BUSY);
        assert(!e.open_sources&&!e.has_result);
    }
    ag_control_request running=take(&a);assert(ag_control_request_equal(&running,&first));
    assert(favorite(&a,5)==AG_HOME_ACTION_BUSY);accepted(&a,running);
    assert(!a.has_queued&&!a.in_flight);
    assert(favorite(&a,5)==AG_HOME_ACTION_QUEUED&&a.queued.token>first.token);
}
static void queued_scope(void) {
    ag_home_actions a=initialized();assert(favorite(&a,1)==AG_HOME_ACTION_QUEUED);
    uint64_t token=a.last_token;
    assert(ag_home_actions_scope(&a,1,false,++now));assert(!a.has_queued&&!a.in_flight);
    ag_control_request output;assert(!ag_home_actions_take(&a,++now,&output));
    assert(favorite(&a,2)==AG_HOME_ACTION_INACTIVE);
    assert(ag_home_actions_scope(&a,2,true,++now));
    assert(favorite(&a,2)==AG_HOME_ACTION_QUEUED&&a.queued.token>token&&a.queued.epoch==2);
}
static void running_scope(void) {
    ag_home_actions a=initialized();assert(favorite(&a,1)==AG_HOME_ACTION_QUEUED);
    ag_control_request running=take(&a);
    assert(ag_home_actions_scope(&a,1,false,++now));assert(a.in_flight);
    assert(ag_home_actions_scope(&a,2,true,++now));assert(favorite(&a,3)==AG_HOME_ACTION_BUSY);
    ag_control_response response=reply(running,AG_CONTROL_REQUESTED,AG_CONTROL_REASON_NONE);
    ag_home_action_effect e={.open_sources=true,.has_result=true};
    assert(ag_home_actions_complete(&a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_STALE);
    assert(!e.open_sources&&!e.has_result&&!a.in_flight&&a.active&&a.epoch==2);
    assert(favorite(&a,3)==AG_HOME_ACTION_QUEUED);
}
static void rebind(void) {
    ag_home_actions a=initialized();assert(favorite(&a,0)==AG_HOME_ACTION_QUEUED);
    ag_home_action_catalog newer=catalog();newer.revision=2;
    strcpy(newer.favorites[0].target,"new-app");
    assert(ag_home_actions_rebind(&a,&newer,++now)&&!a.has_queued);
    assert(favorite(&a,0)==AG_HOME_ACTION_QUEUED);
    ag_control_request running=take(&a);assert(running.revision==2&&!strcmp(running.target,"new-app"));
    newer.revision=3;assert(ag_home_actions_rebind(&a,&newer,++now)&&a.in_flight);
    ag_control_response response=reply(running,AG_CONTROL_FAILED,AG_CONTROL_REASON_TRANSPORT);
    ag_home_action_effect e;
    assert(ag_home_actions_complete(&a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_STALE);
    assert(!e.has_result&&!a.in_flight&&a.catalog.revision==3);
    ag_home_actions before=a;
    assert(!ag_home_actions_rebind(&a,&newer,++now)&&!memcmp(&a,&before,sizeof(a)));
}
static void sources(void) {
    ag_home_actions a=initialized();ag_home_action_effect e;
    assert(ag_home_actions_source(&a,1,0,++now,&e)==AG_HOME_ACTION_QUEUED);
    ag_control_request request=take(&a);assert(request.kind==AG_CONTROL_SOURCE&&!strcmp(request.target,"HDMI3"));
    accepted(&a,request);
    assert(ag_home_actions_source(&a,1,1,++now,&e)==AG_HOME_ACTION_QUEUED);
    request=take(&a);assert(!strcmp(request.target,"AirPlay"));accepted(&a,request);
    ag_home_actions before=a;
    assert(ag_home_actions_source(&a,1,2,++now,&e)==AG_HOME_ACTION_INVALID&&!memcmp(&a,&before,sizeof(a)));
    a.catalog.apps[2]=(ag_home_action_binding){0};
    assert(ag_home_actions_submit(&a,1,(ag_home_scene_intent){AG_HOME_INTENT_APP,2},++now,&e)==AG_HOME_ACTION_UNAVAILABLE);
    assert(!a.has_queued&&!a.in_flight);
}
static void stock_home(void) {
    ag_home_actions a=initialized();ag_home_action_effect e;
    assert(ag_home_actions_stock_home(&a,1,false,++now,&e)==AG_HOME_ACTION_IGNORED&&!a.has_queued);
    assert(ag_home_actions_stock_home(&a,1,true,++now,&e)==AG_HOME_ACTION_QUEUED);
    ag_control_request request=take(&a);assert(request.kind==AG_CONTROL_STOCK_HOME&&!request.target[0]);
    ag_control_response response=reply(request,AG_CONTROL_UNAVAILABLE,AG_CONTROL_REASON_UNSUPPORTED);
    assert(ag_home_actions_complete(&a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_ACCEPTED);
    assert(e.has_result&&a.active&&a.epoch==1&&!a.in_flight);
    ag_home_action_catalog bindings=catalog();bindings.apps[0]=(ag_home_action_binding){.kind=AG_CONTROL_STOCK_HOME};
    assert(!ag_home_action_catalog_valid(&bindings));
    bindings=catalog();bindings.favorites[0]=(ag_home_action_binding){.kind=AG_CONTROL_STOCK_HOME};
    assert(!ag_home_action_catalog_valid(&bindings));
}
static void completion(void) {
    ag_home_actions a=initialized();assert(favorite(&a,0)==AG_HOME_ACTION_QUEUED);
    ag_control_request request=take(&a);ag_home_actions before=a;
    ag_control_response response=reply(request,AG_CONTROL_REQUESTED,AG_CONTROL_REASON_NONE);
    ag_home_action_effect e;
    for (unsigned i=0;i<6;i++) {
        ag_control_response foreign=response;
        switch(i) {case 0:foreign.request.token++;break;case 1:foreign.request.epoch++;break;
            case 2:foreign.request.revision++;break;case 3:strcpy(foreign.request.target,"other");break;
            case 4:foreign.status=AG_CONTROL_FAILED;break;case 5:foreign.request.kind=AG_CONTROL_SOURCE;break;}
        assert(ag_home_actions_complete(&a,&foreign,++now,&e)==AG_HOME_ACTION_COMPLETION_INVALID);
        assert(!e.has_result&&!memcmp(&a,&before,sizeof(a)));
    }
    assert(ag_home_actions_complete(&a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_ACCEPTED);
    before=a;
    assert(ag_home_actions_complete(&a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_INVALID);
    assert(!memcmp(&a,&before,sizeof(a))&&!e.has_result);
}
static void uncertain(void) {
    ag_home_actions a=initialized();assert(favorite(&a,3)==AG_HOME_ACTION_QUEUED);
    ag_control_request request=take(&a);
    ag_control_response response=reply(request,AG_CONTROL_UNCERTAIN,AG_CONTROL_REASON_DEADLINE);
    ag_home_action_effect e;
    assert(ag_home_actions_complete(&a,&response,++now,&e)==AG_HOME_ACTION_COMPLETION_ACCEPTED);
    assert(e.has_result&&e.result.status==AG_CONTROL_UNCERTAIN&&a.active&&!a.has_queued&&!a.in_flight);
    ag_control_request output;
    assert(!ag_home_actions_take(&a,++now,&output));
    assert(favorite(&a,3)==AG_HOME_ACTION_QUEUED&&a.queued.token>request.token);
}
static void catalog_test(void) {
    ag_home_actions a=initialized(),before=a;
    for (unsigned i=0;i<8;i++) {
        ag_home_action_catalog bad=catalog();bad.revision=2;
        switch(i) {case 0:bad.revision=0;break;case 1:bad.source_count=AG_HOME_ACTION_MAX_SOURCES+1;break;
            case 2:bad.sources[1]=bad.sources[0];break;case 3:bad.favorites[0].kind=(ag_control_kind)99;break;
            case 4:memset(bad.favorites[0].target,'x',AG_CONTROL_TARGET_BYTES);break;
            case 5:strcpy(bad.apps[0].target,"http://not-an-app");break;
            case 6:bad.sources[0].kind=AG_CONTROL_APP;break;
            case 7:bad.apps[0].kind=0;break;}
        assert(!ag_home_action_catalog_valid(&bad));
        assert(!ag_home_actions_rebind(&a,&bad,++now)&&!memcmp(&a,&before,sizeof(a)));
    }
    ag_home_action_catalog empty={.revision=2};
    assert(ag_home_action_catalog_valid(&empty));
    assert(ag_home_actions_rebind(&a,&empty,++now));
    assert(favorite(&a,0)==AG_HOME_ACTION_UNAVAILABLE);
}
static void limits(void) {
    ag_home_actions a=initialized(),before=a;ag_home_action_effect e;
    assert(!ag_home_actions_scope(&a,1,true,++now)&&!memcmp(&a,&before,sizeof(a)));
    assert(!ag_home_actions_scope(&a,0,false,++now)&&!memcmp(&a,&before,sizeof(a)));
    assert(ag_home_actions_submit(&a,1,(ag_home_scene_intent){AG_HOME_INTENT_FAVORITE,0},0,&e)==AG_HOME_ACTION_INVALID);
    assert(!memcmp(&a,&before,sizeof(a)));
    assert(ag_home_actions_submit(&a,1,(ag_home_scene_intent){AG_HOME_INTENT_FAVORITE,6},++now,&e)==AG_HOME_ACTION_INVALID);
    assert(!memcmp(&a,&before,sizeof(a)));
    assert(ag_home_actions_submit(&a,1,(ag_home_scene_intent){AG_HOME_INTENT_SETTINGS,1},++now,&e)==AG_HOME_ACTION_INVALID);
    assert(!memcmp(&a,&before,sizeof(a)));
    a.last_token=UINT64_MAX;before=a;
    assert(favorite(&a,0)==AG_HOME_ACTION_INVALID&&!memcmp(&a,&before,sizeof(a)));
    assert(!ag_home_actions_scope(&a,2,false,UINT64_MAX)&&!memcmp(&a,&before,sizeof(a)));
    ag_control_request sentinel={.token=99},out=sentinel;
    assert(!ag_home_actions_take(&a,++now,&out)&&!memcmp(&out,&sentinel,sizeof(out)));
}
int main(int argc,char **argv) {
    assert(argc==2);
    if(!strcmp(argv[1],"runtime-favorite"))runtime_favorite();
    else if(!strcmp(argv[1],"menus"))menus();
    else if(!strcmp(argv[1],"busy"))busy();
    else if(!strcmp(argv[1],"queued-scope"))queued_scope();
    else if(!strcmp(argv[1],"running-scope"))running_scope();
    else if(!strcmp(argv[1],"rebind"))rebind();
    else if(!strcmp(argv[1],"sources"))sources();
    else if(!strcmp(argv[1],"stock-home"))stock_home();
    else if(!strcmp(argv[1],"completion"))completion();
    else if(!strcmp(argv[1],"uncertain"))uncertain();
    else if(!strcmp(argv[1],"catalog"))catalog_test();
    else if(!strcmp(argv[1],"limits"))limits();
    else assert(0);
    printf("passed %s\n",argv[1]);return 0;
}
'''
