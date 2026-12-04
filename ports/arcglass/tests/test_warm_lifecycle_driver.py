"""Owned callback/owner-loop composition. No TV or vendor code is used."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(shutil.which('cc'), 'C compiler required')
class WarmDriverTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        source = Path(cls.temp.name)/'driver.c'
        source.write_text(cls.FIXTURE)
        cls.binary = Path(cls.temp.name)/'driver'
        subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-pthread',
                        '-I'+str(ROOT/'native/platform'), str(source),
                        *[str(ROOT/'native/platform'/name) for name in (
                            'csp-key-message.c', 'csp-registration-message.c', 'csp-running-message.c',
                            'csp-status-message.c', 'warm-lifecycle-controller.c', 'warm-lifecycle-driver.c')],
                        '-o', str(cls.binary)], check=True, capture_output=True, text=True, timeout=20)

    def case(self, name):
        result = subprocess.run([str(self.binary), name], capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), 'passed '+name)

    def test_reentrant_callbacks_are_owned_and_wait_for_send_completion(self):
        self.case('reentrant')

    def test_callbacks_on_another_thread_do_not_deadlock_sender(self):
        self.case('threaded')

    def test_home_is_optional_and_cleanup_order_is_serial(self):
        self.case('optional')

    def test_send_failure_does_not_consume_queued_reply_as_success(self):
        self.case('send-failed')

    def test_overflow_and_disconnect_fail_before_the_next_send(self):
        self.case('overflow')
        self.case('disconnect')

    def test_deadline_and_clock_reversal_never_dispatch(self):
        self.case('timeout')
        self.case('clock')

    def test_stale_epoch_and_foreign_event_do_not_advance_or_fill_queue(self):
        self.case('scope')

    def test_stop_during_home_send_clears_without_enabling_producer(self):
        self.case('stop-in-send')

    def test_disconnect_after_home_keeps_priority_release_uncertain(self):
        self.case('home-disconnect')

    def test_final_unregister_failure_preserves_confirmed_priority_clear(self):
        self.case('unregister-failed')

    def test_prearmed_driver_never_sends_flag_zero_and_cleans_in_the_same_order(self):
        self.case('prearmed')

    FIXTURE = r'''
#include "warm-lifecycle-driver.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
static const char own[]="arcglass.native.driver-test";
static uint32_t transport[7]={1,2,3,4,5,6,7};
typedef struct {ag_warm_driver *d;unsigned calls,registers;int threaded,fail,stop;
    ag_warm_action_kind fail_kind;
    ag_warm_action_kind kinds[16];} state;
static void ack(state *s){
    char application[sizeof(own)],event[]="register_ok";
    memcpy(application,own,sizeof(own));
    ag_csp_admission_view v={{1,0x1ccd7774,0x28671270,2},transport,7,
        {"apm",3},{application,sizeof(own)-1},{event,11}};
    assert(ag_warm_driver_admission(s->d,17,&v));
    memset(application,'x',sizeof(application));memset(event,'x',sizeof(event));
}
static void running(state *s){
    ag_csp_running_view v={{1,0x1ccd7774,0x2867125d,2},transport,7,
        {own,sizeof(own)-1},{NULL,0}};
    assert(ag_warm_driver_running(s->d,17,&v));
}
static void status(state *s){
    ag_csp_status_reply_view v={{1,0x1ccd7774,0x28671271,2},transport,7,
        {own,sizeof(own)-1},{own,sizeof(own)-1},{"background",10}};
    assert(ag_warm_driver_status(s->d,17,&v));
}
static void *callbacks(void *context){
    state *s=context;
    if(s->registers==1||s->registers==4)running(s);
    ack(s);return NULL;
}
static int send_action(void *context,const ag_warm_action *a){
    state *s=context;assert(s->calls<16);s->kinds[s->calls++]=a->kind;
    assert(a->session_epoch==17&&a->application.length==sizeof(own)-1);
    assert(!memcmp(a->application.bytes,own,sizeof(own)-1));
    assert(!ag_warm_driver_pump(s->d,101)); /* Reentrant pump is forbidden. */
    ag_warm_phase before=ag_warm_driver_phase(s->d);
    if(a->kind==AG_WARM_ACTION_REGISTER_ZERO||a->kind==AG_WARM_ACTION_REGISTER_ONE){
        s->registers++;
        if(s->threaded){pthread_t thread;assert(!pthread_create(&thread,NULL,callbacks,s));assert(!pthread_join(thread,NULL));}
        else callbacks(s);
        assert(ag_warm_driver_phase(s->d)==before); /* No early delivery. */
    }else if(a->kind==AG_WARM_ACTION_STATUS_WARM||a->kind==AG_WARM_ACTION_STATUS_FINAL)status(s);
    if(s->stop&&a->kind==AG_WARM_ACTION_REQUEST_HOME)assert(ag_warm_driver_stop(s->d));
    return !(s->fail&&(!s->fail_kind||s->fail_kind==a->kind));
}
static void init(state *s){
    s->d=ag_warm_driver_create(own,sizeof(own)-1,17,100,1000,send_action,s);assert(s->d);
}
static void prepared(state *s){
    for(unsigned i=0;i<16&&ag_warm_driver_phase(s->d)!=AG_WARM_PREPARED;i++)assert(ag_warm_driver_pump(s->d,101+i));
    assert(ag_warm_driver_phase(s->d)==AG_WARM_PREPARED&&s->calls==7&&s->registers==5);
    assert(ag_warm_driver_failure(s->d)==AG_WARM_FAILURE_NONE);
    assert(s->kinds[0]==AG_WARM_ACTION_REGISTER_ZERO&&s->kinds[1]==AG_WARM_ACTION_REGISTER_ZERO);
    assert(s->kinds[2]==AG_WARM_ACTION_REGISTER_ONE&&s->kinds[3]==AG_WARM_ACTION_STATUS_WARM);
    assert(s->kinds[4]==AG_WARM_ACTION_UNREGISTER_WARM);
}
static void finish(state *s,int home){
    for(unsigned i=0;i<8&&ag_warm_driver_phase(s->d)!=AG_WARM_EXIT_REQUIRED;i++)assert(ag_warm_driver_pump(s->d,200+i));
    assert(ag_warm_driver_phase(s->d)==AG_WARM_EXIT_REQUIRED);
    unsigned n=s->calls;assert(n==(home?11u:10u));
    assert(s->kinds[n-3]==AG_WARM_ACTION_CLEAR_HOME&&s->kinds[n-2]==AG_WARM_ACTION_STATUS_FINAL&&
        s->kinds[n-1]==AG_WARM_ACTION_UNREGISTER_FINAL);
}
int main(int argc,char **argv){
    assert(argc==2);const char *name=argv[1];state s={0};init(&s);
    if(!strcmp(name,"prearmed")){
        ag_warm_driver_destroy(s.d);s.d=ag_warm_driver_create_prearmed(own,sizeof(own)-1,17,100,1000,send_action,&s);assert(s.d);
        for(unsigned i=0;i<4&&ag_warm_driver_phase(s.d)!=AG_WARM_PREPARED;i++)assert(ag_warm_driver_pump(s.d,101+i));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_PREPARED&&s.calls==2);
        assert(s.kinds[0]==AG_WARM_ACTION_REGISTER_ONE&&s.kinds[1]==AG_WARM_ACTION_REGISTER_ONE);
        assert(ag_warm_driver_home(s.d));assert(ag_warm_driver_pump(s.d,150));assert(ag_warm_driver_stop(s.d));
        for(unsigned i=0;i<8&&ag_warm_driver_phase(s.d)!=AG_WARM_EXIT_REQUIRED;i++)assert(ag_warm_driver_pump(s.d,200+i));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_EXIT_REQUIRED&&s.calls==6);
        assert(s.kinds[3]==AG_WARM_ACTION_CLEAR_HOME&&s.kinds[4]==AG_WARM_ACTION_STATUS_FINAL&&s.kinds[5]==AG_WARM_ACTION_UNREGISTER_FINAL);
    }else if(!strcmp(name,"reentrant")||!strcmp(name,"threaded")||!strcmp(name,"optional")||!strcmp(name,"stop-in-send")){
        s.threaded=!strcmp(name,"threaded");prepared(&s);
        if(strcmp(name,"optional")){
            assert(ag_warm_driver_home(s.d));s.stop=!strcmp(name,"stop-in-send");
            assert(ag_warm_driver_pump(s.d,150));
            assert(ag_warm_driver_phase(s.d)==(s.stop?AG_WARM_READY_CLEAR:AG_WARM_HOME_REQUEST_SUBMITTED));
        }
        if(!s.stop)assert(ag_warm_driver_stop(s.d));
        finish(&s,strcmp(name,"optional")!=0);
    }else if(!strcmp(name,"home-disconnect")){
        prepared(&s);assert(ag_warm_driver_home(s.d));assert(ag_warm_driver_pump(s.d,150));
        ag_warm_driver_disconnected(s.d);assert(ag_warm_driver_pump(s.d,151));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_PRIORITY_RELEASE_UNKNOWN&&s.calls==8);
    }else if(!strcmp(name,"unregister-failed")){
        prepared(&s);assert(ag_warm_driver_stop(s.d));
        assert(ag_warm_driver_pump(s.d,150));assert(ag_warm_driver_pump(s.d,151));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_PRIORITY_RELEASE_CONFIRMED);
        s.fail=1;s.fail_kind=AG_WARM_ACTION_UNREGISTER_FINAL;
        assert(ag_warm_driver_pump(s.d,152));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_EXIT_REQUIRED_UNREGISTER_UNCONFIRMED&&s.calls==10);
    }else if(!strcmp(name,"send-failed")){
        s.fail=1;assert(ag_warm_driver_pump(s.d,101));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_EARLY_UNKNOWN&&s.calls==1);
        assert(ag_warm_driver_failure(s.d)==AG_WARM_FAILURE_SEND);
    }else if(!strcmp(name,"overflow")){
        ag_csp_running_view v={{1,0x1ccd7774,0x2867125d,2},transport,7,{own,sizeof(own)-1},{NULL,0}};
        for(unsigned i=0;i<8;i++)assert(ag_warm_driver_running(s.d,17,&v));
        assert(!ag_warm_driver_running(s.d,17,&v));assert(ag_warm_driver_pump(s.d,101));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_EARLY_UNKNOWN&&!s.calls);
        assert(ag_warm_driver_failure(s.d)==AG_WARM_FAILURE_UNEXPECTED_EVENT);
    }else if(!strcmp(name,"disconnect")){
        prepared(&s);ag_warm_driver_disconnected(s.d);assert(ag_warm_driver_pump(s.d,150));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_EARLY_UNKNOWN&&s.calls==7);
    }else if(!strcmp(name,"timeout")||!strcmp(name,"clock")){
        assert(ag_warm_driver_pump(s.d,!strcmp(name,"timeout")?1100:99));
        assert(ag_warm_driver_phase(s.d)==AG_WARM_EARLY_UNKNOWN&&!s.calls);
        assert(ag_warm_driver_failure(s.d)==(!strcmp(name,"timeout")?AG_WARM_FAILURE_TIMEOUT:AG_WARM_FAILURE_SUPERVISOR));
    }else if(!strcmp(name,"scope")){
        ag_csp_running_view v={{1,0x1ccd7774,0x2867125d,2},transport,7,{own,sizeof(own)-1},{NULL,0}};
        for(unsigned i=0;i<32;i++)assert(!ag_warm_driver_running(s.d,18,&v));
        v.application=(ag_csp_string_view){"other",5};
        for(unsigned i=0;i<32;i++)assert(!ag_warm_driver_running(s.d,17,&v));
        prepared(&s);assert(ag_warm_driver_stop(s.d));finish(&s,0);
    }else assert(0);
    ag_warm_driver_destroy(s.d);printf("passed %s\n",name);return 0;
}
'''


if __name__ == '__main__':
    unittest.main()
