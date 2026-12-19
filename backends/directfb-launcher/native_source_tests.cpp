// SPDX-License-Identifier: MIT
#include "native_source_supervisor.hpp"
#include "native_source_rpc.hpp" // Compile only: no vendor library is loaded.
#include "native_session.hpp"
#include <iostream>
#include <stdexcept>
#include <memory>
#include <utility>
using namespace native_source;
#define CHECK(value) do {if(!(value))throw std::runtime_error(std::string(__func__)+":"+std::to_string(__LINE__)+": " #value);} while(0)

struct FakeIO final : IO {
    Snapshot state;
    unsigned request=17,invocations=0;
    bool good=true,stale=false,send_good=true;
    std::function<void()> after_invoke;
    unsigned reads=0;
    std::function<void(unsigned)> after_read;
    std::vector<lomodelapi::Argument> arguments;
    FakeIO() {
        state.revision=5;state.input="HDMI3";state.path="synthetic-input";
        state.app="synthetic-idle";state.status="synthetic-stopped";state.resources="synthetic-memory-floor";
        state.parental=state.hotel=state.player=state.permanent_shift=0;state.consent=state.eula=1;
        for(const auto* id:{"TV","AVS","HDMI1","HDMI2","HDMI3","HDMI4"})
            for(const auto& part:{std::string(id),std::string("2"),std::string{},std::string("synthetic-type")})state.inputs.push_back(part);
    }
    bool read(unsigned g,uint64_t now,Snapshot& out) override {
        out=state;out.generation=g;out.captured_ms=stale?now-1:now;
        ++reads;if(after_read)after_read(reads);return good;
    }
    SubmitResult submit(unsigned generation,uint64_t now,const std::vector<lomodelapi::Argument>& args,
                        const Validate& validate,const Admission& admit) override {
        SubmitResult result;Snapshot snapshot;
        if(!read(generation,now,snapshot)||!validate(snapshot)||!good||state.revision!=snapshot.revision)return result;
        result.status=SubmitResult::Uncertain;
        if(!admit(snapshot)){result.status=SubmitResult::Rejected;return result;}
        if(!good||state.revision!=snapshot.revision)return result;
        result.attempted=true;++invocations;arguments=args;result.request=request;
        if(after_invoke)after_invoke();
        if(send_good&&good)result.status=SubmitResult::Submitted;
        return result;
    }
    void activate(){state.input="HDMI1";state.revision++;state.input_revision=state.revision;state.observed_input=state.input;}
};
// Exercise the actual generalized controller; no source-to-Plex name shim.
struct SessionShim : NativeSession {
    explicit SessionShim(Emit emit):NativeSession(std::move(emit),100,[](const std::string& route){return route=="42"||route=="source:HDMI1"||route=="source:HDMI2";}){}
};
struct Rig {
    uint64_t now=10;
    FakeIO io;
    Model model;
    std::unique_ptr<Supervisor<SessionShim>> supervisor;
    unsigned displays=0,closes=0,reservations=0;
    bool owner_available=true;
    std::string failure;
    std::function<void(const std::string&)> on_emit;
    SessionShim session;
    Rig():model(io),session([this](const char* action,unsigned g,const char* detail){
        const std::string op=action;
        if(op=="display")++displays;
        if(op=="close-display")++closes;
        if(op=="failure")failure=detail;
        if(supervisor)supervisor->event(action,g,detail);
        if(on_emit)on_emit(op);
    }) {
        supervisor.reset(new Supervisor<SessionShim>(session,model,[this]{return now;},[this]{return now+1000;},
            [this](unsigned,const std::string&,const Snapshot&){if(!owner_available)return false;++reservations;return true;},50,5));
        session.start(true);
    }
    bool select(const std::string& selection="source:HDMI1"){return supervisor->select(selection);}
    void release(bool clean=true){session.released(session.generation(),clean,now);}
    void launch(){CHECK(select());release();}
    void poll(){now+=5;supervisor->tick();}
    void activate(){io.activate();poll();CHECK(session.state()==NativeSession::Native);}
    bool blocked() const{return session.state()==NativeSession::Blocked;}
};
void round_trip() {
    Rig r;CHECK(r.select());CHECK(r.closes==1);CHECK(r.io.invocations==0);CHECK(r.session.state()==NativeSession::Releasing);
    r.release();CHECK(r.io.invocations==1);CHECK(r.session.state()==NativeSession::Activating);
    const auto& a=r.io.arguments;CHECK(a.size()==4);CHECK(a[0].value=="1010");CHECK(a[1].value=="9");CHECK(a[2].value=="HDMI1");CHECK(a[3].value=="1");
    for(size_t i=0;i<a.size();++i)CHECK(a[i].index==int(i));
    r.poll();CHECK(r.session.state()==NativeSession::Activating); // Current source still HDMI3.
    r.activate();CHECK(r.displays==1);CHECK(r.model.active_snapshot().input=="HDMI1");
    CHECK(r.supervisor->home());CHECK(r.session.state()==NativeSession::Drawing);CHECK(r.displays==2);
    CHECK(r.session.generation()==2);CHECK(!r.supervisor->active());CHECK(!r.model.recovery_required());
    CHECK(!r.supervisor->home()); // Already returned.
    // Selecting the input that is already current is the stock no-op switch.
    r.io.request=18;++r.now;r.launch();CHECK(r.session.state()==NativeSession::Native);CHECK(r.io.invocations==2);
    CHECK(r.supervisor->home());CHECK(r.session.generation()==3);
}
void refused_without_release() {
    auto refused=[](std::function<void(FakeIO&)> setup,const char* selection="source:HDMI1"){
        Rig r;setup(r.io);CHECK(!r.select(selection));
        CHECK(r.session.state()==NativeSession::Drawing&&r.closes==0&&r.io.invocations==0&&!r.supervisor->active());
        return true;
    };
    CHECK(refused([](FakeIO& io){io.state.parental=1;}));
    CHECK(refused([](FakeIO& io){io.state.hotel=1;}));
    CHECK(refused([](FakeIO& io){io.state.parental_sources="HDMI1";}));
    CHECK(refused([](FakeIO& io){io.state.hotel_sources="unknown-lock-format";}));
    CHECK(refused([](FakeIO& io){io.state.consent=0;}));
    CHECK(refused([](FakeIO& io){io.state.player=2;}));
    CHECK(refused([](FakeIO& io){io.state.release_supported=true;io.state.release_request=1;}));
    CHECK(refused([](FakeIO& io){io.state.resources.clear();})); // Memory floor not met.
    CHECK(refused([](FakeIO& io){io.state.inputs.resize(8);})); // HDMI1 absent from the model list.
    CHECK(refused([](FakeIO& io){io.good=false;}));
    CHECK(refused([](FakeIO&){},"source:HDMI9"));
    CHECK(refused([](FakeIO&){},"42"));
    // A refused admission sent nothing; another input may be chosen in the same generation.
    Rig retry;retry.io.state.parental_sources="HDMI1";CHECK(!retry.select());CHECK(retry.select("source:HDMI2"));
    CHECK(retry.session.state()==NativeSession::Releasing);
}
void released_admission_and_timeouts() {
    Rig release;CHECK(release.select());release.release(false);CHECK(release.blocked());CHECK(release.io.invocations==0);
    Rig changed;CHECK(changed.select());changed.io.state.player=2;changed.release();CHECK(changed.blocked());CHECK(changed.io.invocations==0);
    Rig locked;CHECK(locked.select());locked.io.state.parental_sources="HDMI1";locked.release();CHECK(locked.blocked());CHECK(locked.io.invocations==0);
    Rig slow;slow.io.after_read=[&](unsigned n){if(n==3)slow.now=111;};slow.launch();CHECK(slow.blocked());CHECK(slow.io.invocations==0);
    Rig never;never.launch();for(int i=0;i<9;++i){never.poll();}CHECK(never.session.state()==NativeSession::Activating);
    never.poll();CHECK(never.blocked());CHECK(never.failure=="source-activation-timeout");CHECK(never.displays==1);
    Rig late;late.launch();late.io.activate();late.now=60;late.supervisor->tick();CHECK(late.blocked());CHECK(late.displays==1);
    Rig error;error.launch();error.supervisor->action_error(18);CHECK(!error.blocked());error.supervisor->action_error(17);CHECK(error.blocked());
    Rig invalid;invalid.launch();invalid.supervisor->invalidated();CHECK(invalid.blocked());
    // Failed/stale activation reads are retried only within the activation bound.
    Rig stale;stale.launch();stale.io.stale=true;stale.poll();CHECK(stale.session.state()==NativeSession::Activating);
    stale.io.stale=false;stale.io.activate();stale.poll();CHECK(stale.session.state()==NativeSession::Native);
    Rig unlisted;unlisted.launch();unlisted.io.state.inputs.resize(8);unlisted.io.activate();
    for(int i=0;i<10;++i){unlisted.poll();}
    CHECK(unlisted.blocked());CHECK(unlisted.failure=="source-activation-timeout");
}
void home_route() {
    Rig r;CHECK(!r.supervisor->home());r.launch();CHECK(!r.supervisor->home()); // Activating is not Native.
    CHECK(r.session.state()==NativeSession::Activating);r.activate();
    r.session.fail("unrelated");CHECK(!r.supervisor->home());CHECK(r.displays==1);
    // A shared return sequence from a prior app does not reject the next source return.
    Rig app;app.session.select("42",app.now);unsigned g=app.session.generation();
    app.session.admission(g,true,app.now);app.release();
    app.session.observation(g,"none",50,true,app.now);app.session.launched(g,true,app.now);
    app.session.observation(g,"42",51,true,app.now);app.session.returned(g,"42",100,true);
    CHECK(app.session.state()==NativeSession::Drawing&&app.displays==2);
    app.launch();app.activate();CHECK(app.supervisor->home());CHECK(app.session.return_sequence()==101&&app.displays==3);
}
void immediate_submission_policy() {
    FakeIO io;Model model(io);Snapshot baseline;
    CHECK(model.prepare(1,"source:HDMI1",10));CHECK(model.baseline(1,10,baseline));
    io.state.parental_sources="HDMI1";
    CHECK(model.submit(1,1000,10,[](const Snapshot&){return true;}).status==SubmitResult::Rejected);CHECK(io.invocations==0);
    io.state.parental_sources.clear();
    CHECK(model.submit(1,1000,10,[](const Snapshot&){return false;}).status==SubmitResult::Rejected);CHECK(io.invocations==0);
    CHECK(model.submit(1,0,10,[](const Snapshot&){return true;}).status==SubmitResult::Rejected);CHECK(io.invocations==0);
    CHECK(model.submit(2,1000,10,[](const Snapshot&){return true;}).status==SubmitResult::Rejected);CHECK(io.invocations==0);
    CHECK(!model.prepare(2,"source:HDMI2",10)); // unfinished prior transaction
    CHECK(model.submit(1,1000,10,[](const Snapshot&){return true;}).status==SubmitResult::Submitted);CHECK(io.invocations==1);
    CHECK(model.submit(1,1001,10,[](const Snapshot&){return true;}).status==SubmitResult::Rejected);CHECK(io.invocations==1);
    CHECK(source_id("source:HDMI1")=="HDMI1");CHECK(source_id("source:hdmi1").empty());
    CHECK(source_id("source:HDMI9").empty());CHECK(source_id("42").empty());
}
void mixed_lifecycles() {
    for(bool after_source:{false,true}) {
        Rig r;
        if(after_source){r.launch();r.activate();CHECK(r.supervisor->home());CHECK(r.session.state()==NativeSession::Drawing);}
        r.session.select("42",r.now);const unsigned g=r.session.generation();
        CHECK(r.session.state()==NativeSession::Preparing);
        CHECK(!r.select()); // Source and app lifecycles are mutually exclusive.
        r.session.admission(g,true,r.now);r.release();
        r.session.observation(g,"none",50,true,r.now);r.session.launched(g,true,r.now);
        r.session.observation(g,"42",51,true,r.now);CHECK(r.session.state()==NativeSession::Native);
        r.supervisor->tick();r.supervisor->action_error(17);r.supervisor->invalidated();
        CHECK(!r.supervisor->home());CHECK(!r.supervisor->event("state",g,""));
        CHECK(r.session.state()==NativeSession::Native);
        r.session.returned(g,"42",2,true);CHECK(r.session.state()==NativeSession::Drawing);
    }
    // A source prepare the supervisor did not admit (e.g. a direct session select) fails closed.
    Rig direct;direct.session.select("source:HDMI1",direct.now);CHECK(direct.blocked());CHECK(direct.failure=="source-unadmitted-prepare");
    CHECK(direct.io.invocations==0);
}
void final_owner_admission() {
    Rig lost;lost.io.after_read=[&](unsigned reads){if(reads==3)lost.owner_available=false;};lost.launch();
    CHECK(lost.blocked());CHECK(lost.io.invocations==0);CHECK(lost.reservations==0);
    CHECK(lost.failure=="source-submit-rejected");CHECK(!lost.model.recovery_required());CHECK(lost.displays==1);
    FakeIO io;Model model(io);Snapshot baseline;
    CHECK(model.prepare(1,"source:HDMI1",10));CHECK(model.baseline(1,10,baseline));
    unsigned reserved=0;
    auto result=model.submit(1,1000,10,[&](const Snapshot&){++reserved;++io.state.revision;return true;});
    CHECK(result.status==SubmitResult::Uncertain&&!result.attempted);CHECK(reserved==1&&io.invocations==0);
    CHECK(model.recovery_required());CHECK(!model.prepare(2,"source:HDMI1",11));
    CHECK(model.submit(1,1001,11,[](const Snapshot&){return true;}).status==SubmitResult::Uncertain);
    CHECK(io.invocations==0);
}
void admitted_failure_barrier() {
    for(int mode=0;mode<3;++mode){
        Rig r;
        if(mode==0)r.io.send_good=false;
        if(mode==1)r.io.request=0;
        if(mode==2)r.io.after_invoke=[&]{r.io.good=false;};
        r.launch();CHECK(r.io.invocations==1&&r.reservations==1);CHECK(r.blocked());
        CHECK(r.failure=="source-submit-uncertain");CHECK(r.model.recovery_required());
        CHECK(r.model.submit_result().attempted);CHECK(r.model.submission().timestamp==1010);
        CHECK(r.model.submit(1,1011,11,[](const Snapshot&){return true;}).status==SubmitResult::Uncertain);
        CHECK(r.io.invocations==1);CHECK(!r.model.prepare(2,"source:HDMI1",11));
        r.io.good=true;r.io.activate();Snapshot s;bool active=false;
        CHECK(!r.model.activation(1,r.now,s,active)&&!active);CHECK(!r.supervisor->home());
        CHECK(r.displays==1&&r.blocked());
    }
}
void reused_request_barrier() {
    Rig r;r.launch();r.activate();CHECK(r.supervisor->home());CHECK(r.session.state()==NativeSession::Drawing&&r.displays==2);
    ++r.now;r.io.state.input="HDMI3";
    r.launch();CHECK(r.blocked()&&r.model.recovery_required());CHECK(r.io.invocations==2&&r.reservations==2);
    CHECK(r.model.submit_result().attempted&&r.model.submit_result().request==17);
    CHECK(r.failure=="source-submit-uncertain");
    CHECK(!r.supervisor->home());CHECK(r.displays==2);CHECK(!r.model.prepare(3,"source:HDMI1",12));
}
void model_reentrancy() {
    FakeIO io;Model model(io);Snapshot baseline;
    CHECK(model.prepare(1,"source:HDMI1",10));CHECK(model.baseline(1,10,baseline));
    auto result=model.submit(1,1000,10,[&](const Snapshot&){
        const auto nested=model.submit(1,1001,10,[](const Snapshot&){return true;});
        CHECK(nested.status==SubmitResult::Rejected&&!nested.attempted);CHECK(io.invocations==0);
        CHECK(!model.prepare(2,"source:HDMI1",11));return true;
    });
    CHECK(result.status==SubmitResult::Submitted&&io.invocations==1);
}
void no_false_clean_return() {
    Rig error;error.launch();error.supervisor->action_error(17);
    CHECK(error.model.recovery_required());CHECK(error.blocked()&&error.reservations==1);
    error.io.activate();CHECK(!error.supervisor->home());CHECK(error.displays==1);
    Rig timeout;timeout.io.after_invoke=[&]{timeout.now=111;};timeout.launch();
    CHECK(timeout.blocked()&&timeout.model.recovery_required()&&timeout.io.invocations==1);
    CHECK(timeout.displays==1&&timeout.reservations==1);
}
void completed_return_isolation() {
    Rig r;r.launch();r.activate();CHECK(r.supervisor->home());CHECK(r.session.state()==NativeSession::Drawing&&r.displays==2);
    CHECK(!r.model.recovery_required());
    r.session.select("42",r.now);r.session.fail("unrelated-app-failure");r.supervisor->tick();
    CHECK(r.blocked()&&!r.model.recovery_required()); // Completed source is not retroactively poisoned.
    r.io.state.input="HDMI3";
    CHECK(r.model.prepare(2,"source:HDMI1",r.now));
}
int main(){
    CHECK(physical("HDMI3")&&physical("HDMI4")&&!physical("HDMI5"));
    try{round_trip();refused_without_release();released_admission_and_timeouts();home_route();immediate_submission_policy();mixed_lifecycles();
        final_owner_admission();admitted_failure_barrier();reused_request_barrier();model_reentrancy();no_false_clean_return();
        completed_return_isolation();
        std::cout<<"native_source: 12 test groups passed (synthetic stock-bar lifecycle)\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
