"""Pure warm protocol ordering; no provider loading, IPC or TV operations."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(shutil.which('cc'), 'Host C compiler required')
class WarmLifecycleControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        source = Path(cls.temp.name) / 'fixture.c'
        source.write_text(cls.FIXTURE)
        cls.binary = Path(cls.temp.name) / 'warm-fixture'
        compiled = subprocess.run([
            'cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
            '-I' + str(ROOT / 'native/platform'), str(source),
            *[str(ROOT / 'native/platform' / name) for name in (
                'csp-key-message.c', 'csp-registration-message.c',
                'csp-running-message.c', 'csp-status-message.c',
                'warm-lifecycle-controller.c')], '-o', str(cls.binary)
        ], capture_output=True, text=True, timeout=20)
        if compiled.returncode:
            raise RuntimeError(compiled.stderr)

    def case(self, name):
        result = subprocess.run([str(self.binary), name], check=True,
                                capture_output=True, text=True, timeout=5)
        self.assertEqual(result.stdout.strip(), 'passed ' + name)

    def test_warming_and_explicit_optional_home_lifecycle(self):
        self.case('happy')

    def test_no_home_request_is_automatic_and_stop_can_skip_request(self):
        self.case('optional')

    def test_every_send_failure_and_interruption_keeps_unknown_distinction(self):
        self.case('failures')

    def test_only_exact_owned_events_and_current_epoch_ticket_advance(self):
        self.case('scope')

    def test_one_status_per_phase_and_no_nonce_or_timeout_assumptions(self):
        self.case('status')

    def test_stop_disables_producer_before_clear_and_unregistration(self):
        self.case('stop')

    def test_nonempty_fresh_running_argument_is_ambiguous_not_admission(self):
        self.case('argument')

    def test_optional_running_never_advances_or_blocks_any_barrier(self):
        self.case('unexpected')

    def test_registration_completes_without_any_running_notification(self):
        self.case('no-running')

    def test_explicit_prearmed_resume_still_requires_a_fresh_watch_tail_ack(self):
        self.case('prearmed')

    FIXTURE = r'''
#include "warm-lifecycle-controller.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char own[]="arcglass.native.warm-test";
static const uint64_t epoch=UINT64_C(0x123456789abcdef0);
static uint32_t route[7]={1,2,3,4,5,6,7};
static int directed_admission;
static ag_csp_admission_view admission(void) {
    ag_csp_admission_view v={0};
    v.metadata=(ag_csp_msg_meta){9,0x1ccd7774,0x2867125b,1};
    if(directed_admission){v.metadata.message_word=0x28671270;v.metadata.message_class=2;}
    v.transport_words=route;v.transport_word_count=7;
    v.source=(ag_csp_string_view){"apm",3};
    v.application=(ag_csp_string_view){own,sizeof(own)-1};
    v.event=(ag_csp_string_view){"register_ok",11};return v;
}
static ag_csp_running_view running(void) {
    ag_csp_running_view v={0};
    v.metadata=(ag_csp_msg_meta){9,0x1ccd7774,0x28671248,1};
    v.transport_words=route;v.transport_word_count=7;
    v.application=(ag_csp_string_view){own,sizeof(own)-1};
    v.argument=(ag_csp_string_view){NULL,0};return v;
}
static ag_csp_status_reply_view status(const char *text) {
    ag_csp_status_reply_view v={0};
    v.metadata=(ag_csp_msg_meta){9,0x1ccd7774,0x28671271,2};
    v.transport_words=route;v.transport_word_count=7;
    v.requester=(ag_csp_string_view){own,sizeof(own)-1};v.target=v.requester;
    v.status=(ag_csp_string_view){text,strlen(text)};return v;
}
static ag_warm_controller fresh(void) {
    ag_warm_controller c;assert(ag_warm_init(&c,own,sizeof(own)-1,epoch));return c;
}
static ag_warm_action next(ag_warm_controller *c,ag_warm_action_kind expected) {
    ag_warm_action a;assert(ag_warm_next_action(c,epoch,&a));
    assert(a.kind==expected&&a.session_epoch==epoch&&a.ticket!=0);
    assert(a.application.length==sizeof(own)-1&&!memcmp(a.application.bytes,own,sizeof(own)));
    assert(a.register_flag==(expected==AG_WARM_ACTION_REGISTER_ONE));
    ag_warm_action untouched,before;memset(&untouched,0x7a,sizeof(untouched));before=untouched;
    ag_warm_controller prior=*c;
    assert(!ag_warm_next_action(c,epoch,&untouched));
    assert(!memcmp(&untouched,&before,sizeof(before))&&!memcmp(c,&prior,sizeof(prior)));
    return a;
}
static void send(ag_warm_controller *c,ag_warm_action_kind kind) {
    ag_warm_action a=next(c,kind);
    assert(ag_warm_send_completed(c,epoch,a.ticket,1));
}
static void ack(ag_warm_controller *c) {
    ag_csp_admission_view v=admission();assert(ag_warm_on_admission(c,epoch,&v));
}
static void onrunning(ag_warm_controller *c) {
    ag_csp_running_view v=running();assert(ag_warm_on_running(c,epoch,&v));
}
static void reply(ag_warm_controller *c,const char *text) {
    ag_csp_status_reply_view v=status(text);assert(ag_warm_on_status(c,epoch,&v));
}
static void warm(ag_warm_controller *c,int order,const char *known_status) {
    send(c,AG_WARM_ACTION_REGISTER_ZERO);
    if(order){onrunning(c);ack(c);}else{ack(c);onrunning(c);}
    assert(c->phase==AG_WARM_READY_TAIL_BARRIER&&!c->home_offered);
    send(c,AG_WARM_ACTION_REGISTER_ZERO);ack(c);
    assert(c->phase==AG_WARM_READY_FLAG);
    send(c,AG_WARM_ACTION_REGISTER_ONE);ack(c);
    assert(c->phase==AG_WARM_READY_WARM_STATUS&&!c->warm_status_consumed);
    send(c,AG_WARM_ACTION_STATUS_WARM);reply(c,known_status);
    assert(c->phase==AG_WARM_READY_WARM_UNREGISTER&&c->warm_status_consumed);
    send(c,AG_WARM_ACTION_UNREGISTER_WARM);
    send(c,AG_WARM_ACTION_REGISTER_ONE);
    if(order){ack(c);onrunning(c);}else{onrunning(c);ack(c);}
    assert(c->phase==AG_WARM_READY_WATCH_BARRIER);
    assert(!ag_warm_begin_home(c,epoch));
    send(c,AG_WARM_ACTION_REGISTER_ONE);ack(c);
    assert(c->phase==AG_WARM_PREPARED&&!c->home_offered&&!c->producer_enabled);
}
static void finish(ag_warm_controller *c,const char *known_status) {
    assert(ag_warm_stop(c,epoch));assert(!c->producer_enabled&&c->stop_requested);
    assert(c->phase==AG_WARM_READY_CLEAR);
    send(c,AG_WARM_ACTION_CLEAR_HOME);
    assert(c->phase==AG_WARM_READY_FINAL_STATUS);
    send(c,AG_WARM_ACTION_STATUS_FINAL);reply(c,known_status);
    assert(c->phase==AG_WARM_PRIORITY_RELEASE_CONFIRMED&&c->final_status_consumed);
    send(c,AG_WARM_ACTION_UNREGISTER_FINAL);
    assert(c->phase==AG_WARM_EXIT_REQUIRED&&!c->producer_enabled);
}
static void happy(void) {
    for(int order=0;order<2;order++) {
        directed_admission=order; /* Both actual directed and fallback Notify. */
        ag_warm_controller c=fresh();warm(&c,order,"background");
        assert(ag_warm_begin_home(&c,epoch));send(&c,AG_WARM_ACTION_REQUEST_HOME);
        assert(c.phase==AG_WARM_HOME_REQUEST_SUBMITTED&&c.home_offered&&c.producer_enabled);
        finish(&c,"background");assert(c.next_ticket==12);
        ag_warm_action a;ag_warm_controller old=c;
        assert(!ag_warm_next_action(&c,epoch,&a));assert(!ag_warm_begin_home(&c,epoch));
        assert(!ag_warm_stop(&c,epoch));assert(!ag_warm_fail(&c,epoch,AG_WARM_FAILURE_TIMEOUT));
        assert(!memcmp(&c,&old,sizeof(c)));
    }
    directed_admission=0;
}
static void optional(void) {
    ag_warm_controller c=fresh();warm(&c,0,"stopped");
    ag_warm_action a,before;memset(&a,0x19,sizeof(a));before=a;
    assert(!ag_warm_next_action(&c,epoch,&a));assert(!memcmp(&a,&before,sizeof(a)));
    finish(&c,"failed");assert(!c.home_offered&&c.next_ticket==11);
    c=fresh();warm(&c,1,"started");assert(ag_warm_begin_home(&c,epoch));
    finish(&c,"paused");assert(!c.home_offered&&c.next_ticket==11);
}
static void assert_unknown(ag_warm_controller *c,int priority,ag_warm_failure reason) {
    assert(c->phase==(c->final_status_consumed ? AG_WARM_EXIT_REQUIRED_UNREGISTER_UNCONFIRMED :
                      priority?AG_WARM_PRIORITY_RELEASE_UNKNOWN:AG_WARM_EARLY_UNKNOWN));
    assert(c->failure==reason&&!c->producer_enabled&&!c->pending_ticket&&!c->pending_action);
    ag_warm_controller before=*c;ag_warm_action a;
    assert(!ag_warm_next_action(c,epoch,&a));assert(!ag_warm_begin_home(c,epoch));
    assert(!ag_warm_stop(c,epoch));assert(!ag_warm_fail(c,epoch,AG_WARM_FAILURE_TIMEOUT));
    assert(!memcmp(c,&before,sizeof(before)));
}
static void failures(void) {
    /* Every offered action can fail, including uncertain HOME submission. */
    for(int fail_at=0;fail_at<11;fail_at++) {
        ag_warm_controller c=fresh();
        for(int i=0;i<=fail_at;i++) {
            const ag_warm_action_kind kinds[]={AG_WARM_ACTION_REGISTER_ZERO,
                AG_WARM_ACTION_REGISTER_ZERO,AG_WARM_ACTION_REGISTER_ONE,
                AG_WARM_ACTION_STATUS_WARM,AG_WARM_ACTION_UNREGISTER_WARM,
                AG_WARM_ACTION_REGISTER_ONE,AG_WARM_ACTION_REGISTER_ONE,
                AG_WARM_ACTION_REQUEST_HOME,AG_WARM_ACTION_CLEAR_HOME,
                AG_WARM_ACTION_STATUS_FINAL,AG_WARM_ACTION_UNREGISTER_FINAL};
            if(i==7)assert(ag_warm_begin_home(&c,epoch));
            if(i==8)assert(ag_warm_stop(&c,epoch));
            ag_warm_action a=next(&c,kinds[i]);
            if(i==fail_at){assert(ag_warm_send_completed(&c,epoch,a.ticket,0));break;}
            assert(ag_warm_send_completed(&c,epoch,a.ticket,1));
            if(i==0||i==5){ack(&c);onrunning(&c);}
            else if(i==1||i==2||i==6)ack(&c);
            else if(i==3||i==9)reply(&c,"background");
        }
        assert_unknown(&c,fail_at>=7,AG_WARM_FAILURE_SEND);
    }
    /* Timeout/disconnect never manufacture admission, drain, clear or absence. */
    for(int reason=AG_WARM_FAILURE_SEND;reason<=AG_WARM_FAILURE_UNEXPECTED_EVENT;reason++) {
        ag_warm_controller c=fresh();send(&c,AG_WARM_ACTION_REGISTER_ZERO);
        ack(&c);assert(ag_warm_fail(&c,epoch,(ag_warm_failure)reason));
        assert_unknown(&c,0,(ag_warm_failure)reason);
        c=fresh();warm(&c,0,"background");
        assert(ag_warm_fail(&c,epoch,(ag_warm_failure)reason));
        assert_unknown(&c,0,(ag_warm_failure)reason);
        c=fresh();warm(&c,0,"background");assert(ag_warm_begin_home(&c,epoch));
        (void)next(&c,AG_WARM_ACTION_REQUEST_HOME);
        assert(ag_warm_fail(&c,epoch,(ag_warm_failure)reason));
        assert_unknown(&c,1,(ag_warm_failure)reason);
        c=fresh();warm(&c,0,"background");assert(ag_warm_begin_home(&c,epoch));
        send(&c,AG_WARM_ACTION_REQUEST_HOME);assert(ag_warm_stop(&c,epoch));
        send(&c,AG_WARM_ACTION_CLEAR_HOME);send(&c,AG_WARM_ACTION_STATUS_FINAL);reply(&c,"stopped");
        assert(ag_warm_fail(&c,epoch,(ag_warm_failure)reason));
        assert_unknown(&c,1,(ag_warm_failure)reason);assert(c.final_status_consumed);
    }
}
static void scope(void) {
    ag_warm_controller c,before;memset(&c,0x6b,sizeof(c));before=c;
    const char *bad[]={"launcher","SystemUI","arcglass.native.","arcglass.native.X", "arcglass.native.a/b"};
    for(size_t i=0;i<sizeof(bad)/sizeof(bad[0]);i++){
        assert(!ag_warm_init(&c,bad[i],strlen(bad[i]),epoch));assert(!memcmp(&c,&before,sizeof(c)));
    }
    assert(!ag_warm_init(&c,own,sizeof(own)-1,0));assert(!memcmp(&c,&before,sizeof(c)));
    c=fresh();ag_warm_action a=next(&c,AG_WARM_ACTION_REGISTER_ZERO);before=c;
    ag_csp_admission_view av=admission();ag_csp_running_view rv=running();
    assert(!ag_warm_on_admission(&c,epoch,&av));assert(!ag_warm_on_running(&c,epoch,&rv));
    assert(!ag_warm_send_completed(&c,epoch-1,a.ticket,1));
    assert(!ag_warm_send_completed(&c,epoch,a.ticket+1,1));
    assert(!ag_warm_send_completed(&c,epoch,a.ticket,2));
    assert(!memcmp(&c,&before,sizeof(c)));
    assert(ag_warm_send_completed(&c,epoch,a.ticket,1));before=c;
    assert(!ag_warm_send_completed(&c,epoch,a.ticket,1));
    av.application=(ag_csp_string_view){"launcher",8};assert(!ag_warm_on_admission(&c,epoch,&av));
    av=admission();av.metadata.message_word++;assert(!ag_warm_on_admission(&c,epoch,&av));
    av=admission();av.event=(ag_csp_string_view){"failed",6};assert(!ag_warm_on_admission(&c,epoch,&av));
    assert(!ag_warm_on_running(&c,epoch-1,&rv));rv.application.length--;
    assert(!ag_warm_on_running(&c,epoch,&rv));assert(!memcmp(&c,&before,sizeof(c)));
    ack(&c);before=c;av=admission();
    assert(ag_warm_on_admission(&c,epoch,&av));assert_unknown(&c,0,AG_WARM_FAILURE_UNEXPECTED_EVENT);
    c=before;onrunning(&c);before=c;rv=running();
    assert(ag_warm_on_running(&c,epoch,&rv));assert(!memcmp(&c,&before,sizeof(c)));
    c=fresh();c.application.bytes[200]=1;before=c;
    assert(!ag_warm_next_action(&c,epoch,&a));assert(!memcmp(&c,&before,sizeof(c)));
}
static void status_tests(void) {
    const char *known[]={"stopped","started","paused","resumed","background","failed"};
    for(size_t i=0;i<6;i++) {
        ag_warm_controller c=fresh();warm(&c,0,known[i]);finish(&c,known[5-i]);
        assert(c.warm_status_consumed&&c.final_status_consumed);
    }
    ag_warm_controller c=fresh();ag_csp_status_reply_view v=status("background");
    ag_warm_controller before=c;assert(ag_warm_on_status(&c,epoch,&v));
    assert_unknown(&c,0,AG_WARM_FAILURE_UNEXPECTED_EVENT);c=before;
    send(&c,AG_WARM_ACTION_REGISTER_ZERO);ack(&c);onrunning(&c);
    send(&c,AG_WARM_ACTION_REGISTER_ZERO);ack(&c);send(&c,AG_WARM_ACTION_REGISTER_ONE);ack(&c);
    ag_warm_action a=next(&c,AG_WARM_ACTION_STATUS_WARM);before=c;
    assert(!ag_warm_on_status(&c,epoch,&v));assert(!memcmp(&c,&before,sizeof(c)));
    assert(ag_warm_send_completed(&c,epoch,a.ticket,1));before=c;
    v.target=(ag_csp_string_view){"launcher",8};assert(!ag_warm_on_status(&c,epoch,&v));
    v=status("background");v.status=(ag_csp_string_view){"unknown",7};
    assert(!ag_warm_on_status(&c,epoch,&v));assert(!memcmp(&c,&before,sizeof(c)));
    reply(&c,"failed");before=c;v=status("background");
    assert(ag_warm_on_status(&c,epoch,&v));assert_unknown(&c,0,AG_WARM_FAILURE_UNEXPECTED_EVENT);c=before;
    send(&c,AG_WARM_ACTION_UNREGISTER_WARM);send(&c,AG_WARM_ACTION_REGISTER_ONE);
    ack(&c);onrunning(&c);send(&c,AG_WARM_ACTION_REGISTER_ONE);ack(&c);
    assert(ag_warm_begin_home(&c,epoch));send(&c,AG_WARM_ACTION_REQUEST_HOME);
    assert(ag_warm_stop(&c,epoch));a=next(&c,AG_WARM_ACTION_CLEAR_HOME);before=c;
    assert(!ag_warm_on_status(&c,epoch,&v));assert(!memcmp(&c,&before,sizeof(c)));
    assert(ag_warm_send_completed(&c,epoch,a.ticket,1));
    send(&c,AG_WARM_ACTION_STATUS_FINAL);reply(&c,"started");before=c;
    assert(ag_warm_on_status(&c,epoch,&v));
    assert_unknown(&c,1,AG_WARM_FAILURE_UNEXPECTED_EVENT);assert(c.final_status_consumed);
}
static void stop_tests(void) {
    ag_warm_controller c=fresh();warm(&c,0,"background");assert(ag_warm_begin_home(&c,epoch));
    ag_warm_action a=next(&c,AG_WARM_ACTION_REQUEST_HOME);
    assert(ag_warm_stop(&c,epoch)&&!c.producer_enabled);ag_warm_controller before=c;
    ag_warm_action out;assert(!ag_warm_next_action(&c,epoch,&out));
    assert(!ag_warm_stop(&c,epoch));assert(!memcmp(&c,&before,sizeof(c)));
    assert(ag_warm_send_completed(&c,epoch,a.ticket,1));
    assert(c.phase==AG_WARM_READY_CLEAR&&!c.producer_enabled);
    send(&c,AG_WARM_ACTION_CLEAR_HOME);send(&c,AG_WARM_ACTION_STATUS_FINAL);
    before=c;assert(!ag_warm_next_action(&c,epoch,&out));assert(!memcmp(&c,&before,sizeof(c)));
    reply(&c,"background");send(&c,AG_WARM_ACTION_UNREGISTER_FINAL);
    assert(c.phase==AG_WARM_EXIT_REQUIRED);
    c=fresh();warm(&c,0,"background");assert(ag_warm_begin_home(&c,epoch));
    send(&c,AG_WARM_ACTION_REQUEST_HOME);assert(c.producer_enabled);
    assert(ag_warm_fail(&c,epoch,AG_WARM_FAILURE_DISCONNECT));
    assert_unknown(&c,1,AG_WARM_FAILURE_DISCONNECT); /* No unregister is offered. */
}
static void argument_tests(void) {
    ag_warm_controller c=fresh();send(&c,AG_WARM_ACTION_REGISTER_ZERO);
    ag_csp_running_view rv=running();rv.argument=(ag_csp_string_view){"stale",5};
    assert(ag_warm_on_running(&c,epoch,&rv));
    assert_unknown(&c,0,AG_WARM_FAILURE_RUNNING_ARGUMENT);
    c=fresh();send(&c,AG_WARM_ACTION_REGISTER_ZERO);ack(&c);
    rv=running();rv.metadata.message_word=0x2867125d;rv.metadata.message_class=2;
    assert(ag_warm_on_running(&c,epoch,&rv));assert(c.phase==AG_WARM_READY_TAIL_BARRIER);
    send(&c,AG_WARM_ACTION_REGISTER_ZERO);ack(&c);send(&c,AG_WARM_ACTION_REGISTER_ONE);ack(&c);
    send(&c,AG_WARM_ACTION_STATUS_WARM);reply(&c,"stopped");
    send(&c,AG_WARM_ACTION_UNREGISTER_WARM);send(&c,AG_WARM_ACTION_REGISTER_ONE);ack(&c);
    rv.argument=(ag_csp_string_view){"\0",1};
    assert(ag_warm_on_running(&c,epoch,&rv));
    assert_unknown(&c,0,AG_WARM_FAILURE_RUNNING_ARGUMENT);
}
static void fault_running(const ag_warm_controller *original) {
    ag_warm_controller c=*original;ag_csp_running_view rv=running();
    assert(ag_warm_on_running(&c,epoch,&rv));
    assert(!memcmp(&c,original,sizeof(c)));
}
static void unexpected_tests(void) {
    ag_warm_controller c=fresh();fault_running(&c);
    send(&c,AG_WARM_ACTION_REGISTER_ZERO);ack(&c);onrunning(&c);fault_running(&c);
    send(&c,AG_WARM_ACTION_REGISTER_ZERO);fault_running(&c);ack(&c);fault_running(&c);
    send(&c,AG_WARM_ACTION_REGISTER_ONE);fault_running(&c);ack(&c);fault_running(&c);
    send(&c,AG_WARM_ACTION_STATUS_WARM);fault_running(&c);reply(&c,"background");fault_running(&c);
    send(&c,AG_WARM_ACTION_UNREGISTER_WARM);fault_running(&c);
    send(&c,AG_WARM_ACTION_REGISTER_ONE);onrunning(&c);
    ag_warm_controller duplicate=c;ag_csp_running_view rv=running();
    assert(ag_warm_on_running(&duplicate,epoch,&rv));
    assert(!memcmp(&duplicate,&c,sizeof(c)));
    ack(&c);fault_running(&c);send(&c,AG_WARM_ACTION_REGISTER_ONE);fault_running(&c);
    ack(&c);fault_running(&c);assert(ag_warm_begin_home(&c,epoch));
    send(&c,AG_WARM_ACTION_REQUEST_HOME);
    duplicate=c;
    assert(ag_warm_on_running(&c,epoch,&rv));
    assert(!memcmp(&duplicate,&c,sizeof(c)));
}
static void no_running(void) {
    ag_warm_controller c=fresh();
    send(&c,AG_WARM_ACTION_REGISTER_ZERO);ack(&c);
    assert(c.phase==AG_WARM_READY_TAIL_BARRIER&&!ag_warm_begin_home(&c,epoch));
    send(&c,AG_WARM_ACTION_REGISTER_ZERO);ack(&c);
    send(&c,AG_WARM_ACTION_REGISTER_ONE);ack(&c);
    send(&c,AG_WARM_ACTION_STATUS_WARM);reply(&c,"background");
    send(&c,AG_WARM_ACTION_UNREGISTER_WARM);
    send(&c,AG_WARM_ACTION_REGISTER_ONE);ack(&c);
    assert(c.phase==AG_WARM_READY_WATCH_BARRIER&&!ag_warm_begin_home(&c,epoch));
    send(&c,AG_WARM_ACTION_REGISTER_ONE);ack(&c);
    assert(c.phase==AG_WARM_PREPARED);finish(&c,"background");
}
int main(int argc,char **argv) {
    assert(argc==2);
    if(!strcmp(argv[1],"happy"))happy();else if(!strcmp(argv[1],"optional"))optional();
    else if(!strcmp(argv[1],"failures"))failures();else if(!strcmp(argv[1],"scope"))scope();
    else if(!strcmp(argv[1],"status"))status_tests();else if(!strcmp(argv[1],"stop"))stop_tests();
    else if(!strcmp(argv[1],"argument"))argument_tests();
    else if(!strcmp(argv[1],"unexpected"))unexpected_tests();
    else if(!strcmp(argv[1],"no-running"))no_running();
    else if(!strcmp(argv[1],"prearmed")){
        ag_warm_controller c;assert(ag_warm_init_prearmed(&c,own,sizeof(own)-1,epoch));
        assert(!ag_warm_begin_home(&c,epoch));send(&c,AG_WARM_ACTION_REGISTER_ONE);
        assert(!ag_warm_begin_home(&c,epoch));ack(&c);
        assert(c.phase==AG_WARM_READY_WATCH_BARRIER&&!ag_warm_begin_home(&c,epoch));
        send(&c,AG_WARM_ACTION_REGISTER_ONE);assert(!ag_warm_begin_home(&c,epoch));ack(&c);
        assert(c.phase==AG_WARM_PREPARED);assert(ag_warm_begin_home(&c,epoch));
        send(&c,AG_WARM_ACTION_REQUEST_HOME);finish(&c,"background");
    }
    else return 2;
    printf("passed %s\n",argv[1]);return 0;
}
'''


if __name__ == '__main__':
    unittest.main()
