"""Host tests for dual lmq/kmq + lomodelrpc/kimodelrpc ABI and observers."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent

FIXTURE = r'''
#include "native_model_abi.hpp"
#include "native_settings_rpc.hpp"
#include "native_source_rpc.hpp"
#include <cassert>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <typeinfo>
#include <vector>

namespace {

struct FakeResolver {
    std::map<std::string, void*> syms;
    static void* resolve(const char* name, void* ctx) {
        auto* self = static_cast<FakeResolver*>(ctx);
        auto it = self->syms.find(name);
        return it == self->syms.end() ? nullptr : it->second;
    }
};

struct FakeDlopen {
    std::map<std::string, void*> libs;
    static void* open(const char* path, int, void* ctx) {
        auto* self = static_cast<FakeDlopen*>(ctx);
        auto it = self->libs.find(path);
        return it == self->libs.end() ? nullptr : it->second;
    }
};

void dummy_fn() {}

// Fake KiModelRpc backend to verify end-to-end KiModelRpc execution through
// both NativeSettingsRpc and native_source::Rpc.
struct FakeAccess {
    virtual ~FakeAccess() {}
    std::string key;
    int type = 0;
    int int_value = 0;
    int min_value = 0;
    int max_value = 100;
    std::string str_value;
};

struct FakeKiBackend {
    static FakeKiBackend* active;
    std::map<std::string, FakeAccess> accesses;
    kimodelapi::Observer* last_observer = nullptr;
    std::string last_disconnected_key;
    int connect_calls = 0;
    int disconnect_calls = 0;
    int invoke_calls = 0;
    std::vector<kimodelapi::Argument> last_args;
    unsigned next_req = 41;

    static int get_type(void*, const std::string& key) {
        auto it = active->accesses.find(key);
        return it == active->accesses.end() ? 0 : it->second.type;
    }
    static int connect_ki(void*, const std::string& key, kimodelapi::Observer* obs, void*& access) {
        auto it = active->accesses.find(key);
        if (it == active->accesses.end()) return -1;
        ++active->connect_calls;
        active->last_observer = obs;
        access = &it->second;
        return 0;
    }
    static void disconnect_ki(void*, const std::string& key, kimodelapi::Observer*, void*) {
        ++active->disconnect_calls;
        active->last_disconnected_key = key;
    }
    static void get_string(void* access, std::string& out) {
        out = static_cast<FakeAccess*>(access)->str_value;
    }
    static int get_int(void* access) { return static_cast<FakeAccess*>(access)->int_value; }
    static int get_min(void* access) { return static_cast<FakeAccess*>(access)->min_value; }
    static int get_max(void* access) { return static_cast<FakeAccess*>(access)->max_value; }
    static int set_int(void* access, int value) {
        static_cast<FakeAccess*>(access)->int_value = value;
        return 0;
    }
    static void invoke_ki(void*, unsigned& req, const std::vector<kimodelapi::Argument>& args) {
        ++active->invoke_calls;
        req = ++active->next_req;
        active->last_args = args;
        if (active->last_observer) {
            auto* act = dynamic_cast<kimodelapi::ObserverAction*>(active->last_observer);
            assert(act != nullptr);
            std::vector<kimodelapi::Argument> reply;
            reply.emplace_back(int8_t(0), std::string("ok"));
            act->result(req, reply);
        }
    }
};
FakeKiBackend* FakeKiBackend::active = nullptr;

struct TestStringSink final : native_model_abi::StringSink {
    std::string last;
    int changes = 0;
    int invalidations = 0;
    void on_invalidated() override { ++invalidations; }
    void on_changed(const std::string& v) override { last = v; ++changes; }
};

struct TestInt64Sink final : native_model_abi::Int64Sink {
    long long last = 0;
    int changes = 0;
    int invalidations = 0;
    void on_invalidated() override { ++invalidations; }
    void on_changed(long long v) override { last = v; ++changes; }
};

struct TestActionSink final : native_model_abi::ActionSink {
    unsigned last_id = 0;
    std::vector<lomodelapi::Argument> last_vals;
    int last_err = 0;
    int results = 0;
    int errors = 0;
    int invalidations = 0;
    void on_invalidated() override { ++invalidations; }
    void on_result(unsigned id, const std::vector<lomodelapi::Argument>& vals) override {
        last_id = id;
        last_vals = vals;
        ++results;
    }
    void on_error(unsigned id, int code) override {
        last_id = id;
        last_err = code;
        ++errors;
    }
};

void add_lmq_syms(FakeResolver& r) {
    void* p = reinterpret_cast<void*>(&dummy_fn);
    r.syms["_ZN3lmq2r23tcp5ProxyC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESA_b"] = p;
    r.syms["_ZN3lmq2r23tcp5Proxy10initializeEv"] = p;
    r.syms["_ZN3lmq2r23tcp5Proxy9getServerEv"] = p;
    r.syms["_ZN5frame7Process12setLmqServerEP17_lmqServer_struct"] = p;
}

void add_kmq_syms(FakeResolver& r, bool use_kmq_setter) {
    void* p = reinterpret_cast<void*>(&dummy_fn);
    r.syms["_ZN3kmq2r23tcp5ProxyC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESA_b"] = p;
    r.syms["_ZN3kmq2r23tcp5Proxy10initializeEv"] = p;
    r.syms["_ZN3kmq2r23tcp5Proxy9getServerEv"] = p;
    if (use_kmq_setter) {
        r.syms["_ZN5frame7Process12setKmqServerEP17_kmqServer_struct"] = p;
    } else {
        r.syms["_ZN5frame7Process12setLmqServerEP17_lmqServer_struct"] = p;
    }
}

void add_lo_model_syms(FakeResolver& r) {
    void* p = reinterpret_cast<void*>(&dummy_fn);
    r.syms["_ZN10lomodelrpc30createRemoteModelRootInterfaceEP17_lmqServer_struct"] = p;
    r.syms["_ZN10lomodelrpc31destroyRemoteModelRootInterfaceEPN10lomodelapi13RootInterfaceE"] = p;
    r.syms["_ZN10lomodelrpc17RootInterfaceImpl13getObjectTypeERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"] = p;
    r.syms["_ZN10lomodelrpc17RootInterfaceImpl7connectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10lomodelapi8ObserverERPNS9_6AccessE"] = p;
    r.syms["_ZN10lomodelrpc17RootInterfaceImpl10disconnectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10lomodelapi8ObserverEPNS9_6AccessE"] = p;
    r.syms["_ZN10lomodelrpc16AccessStringImpl8getValueERNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"] = p;
    r.syms["_ZN10lomodelrpc24AccessNumericIntegerImpl8getValueEv"] = p;
    r.syms["_ZN10lomodelrpc16AccessActionImpl6invokeERjRKSt6vectorIN10lomodelapi8ArgumentESaIS4_EE"] = p;
    r.syms["_ZTIN10lomodelapi8ObserverE"] = const_cast<void*>(static_cast<const void*>(&typeid(lomodelapi::Observer)));
    r.syms["_ZTIN10lomodelapi14ObserverStringE"] = const_cast<void*>(static_cast<const void*>(&typeid(lomodelapi::ObserverString)));
    r.syms["_ZTIN10lomodelapi14ObserverActionE"] = const_cast<void*>(static_cast<const void*>(&typeid(lomodelapi::ObserverAction)));
}

void add_ki_model_syms(FakeResolver& r) {
    void* p = reinterpret_cast<void*>(&dummy_fn);
    r.syms["_ZN10kimodelrpc30createRemoteModelRootInterfaceEP17_kmqServer_struct"] = p;
    r.syms["_ZN10kimodelrpc31destroyRemoteModelRootInterfaceEPN10kimodelapi13RootInterfaceE"] = p;
    r.syms["_ZN10kimodelrpc17RootInterfaceImpl13getObjectTypeERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"] = p;
    r.syms["_ZN10kimodelrpc17RootInterfaceImpl7connectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10kimodelapi8ObserverERPNS9_6AccessE"] = p;
    r.syms["_ZN10kimodelrpc17RootInterfaceImpl10disconnectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10kimodelapi8ObserverEPNS9_6AccessE"] = p;
    r.syms["_ZN10kimodelrpc16AccessStringImpl8getValueERNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"] = p;
    r.syms["_ZN10kimodelrpc24AccessNumericIntegerImpl8getValueEv"] = p;
    r.syms["_ZN10kimodelrpc16AccessActionImpl6invokeERjRKSt6vectorIN10kimodelapi8ArgumentESaIS4_EE"] = p;
    r.syms["_ZTIN10kimodelapi8ObserverE"] = const_cast<void*>(static_cast<const void*>(&typeid(kimodelapi::Observer)));
    r.syms["_ZTIN10kimodelapi14ObserverStringE"] = const_cast<void*>(static_cast<const void*>(&typeid(kimodelapi::ObserverString)));
    r.syms["_ZTIN10kimodelapi14ObserverActionE"] = const_cast<void*>(static_cast<const void*>(&typeid(kimodelapi::ObserverAction)));
}

}  // namespace

int main() {
    using namespace native_model_abi;

    // 1. Preference parsing
    assert(parse_queue_preference(nullptr) == QueueFamily::Unknown);
    assert(parse_queue_preference("auto") == QueueFamily::Unknown);
    assert(parse_queue_preference("lmq") == QueueFamily::Lmq);
    assert(parse_queue_preference("kmq") == QueueFamily::Kmq);
    assert(parse_queue_preference("bogus") == QueueFamily::Unknown);

    assert(parse_model_preference(nullptr) == Family::Unknown);
    assert(parse_model_preference("auto") == Family::Unknown);
    assert(parse_model_preference("lomodelrpc") == Family::LoModelRpc);
    assert(parse_model_preference("lo") == Family::LoModelRpc);
    assert(parse_model_preference("kimodelrpc") == Family::KiModelRpc);
    assert(parse_model_preference("ki") == Family::KiModelRpc);

    // 2. open_queue_library auto & preferred
    {
        FakeDlopen dl;
        int dummy_handle = 1;
        assert(open_queue_library(QueueFamily::Unknown, &FakeDlopen::open, &dl) == QueueFamily::Unknown);
        dl.libs["/usr/local/lib/libcsp-kmq-r2tcp.so"] = &dummy_handle;
        assert(open_queue_library(QueueFamily::Unknown, &FakeDlopen::open, &dl) == QueueFamily::Kmq);
        assert(open_queue_library(QueueFamily::Lmq, &FakeDlopen::open, &dl) == QueueFamily::Unknown);
        dl.libs["/usr/local/lib/libcsp-lmq-r2tcp.so"] = &dummy_handle;
        assert(open_queue_library(QueueFamily::Unknown, &FakeDlopen::open, &dl) == QueueFamily::Lmq);
        assert(open_queue_library(QueueFamily::Kmq, &FakeDlopen::open, &dl) == QueueFamily::Kmq);
    }

    // 3. resolve_queue for lmq, kmq (with setKmqServer and fallback setLmqServer), and partial fail-closed
    {
        FakeResolver r;
        assert(!resolve_queue(&FakeResolver::resolve, &r).valid());
        add_lmq_syms(r);
        QueueSymbols q = resolve_queue(&FakeResolver::resolve, &r);
        assert(q.valid() && q.family == QueueFamily::Lmq && std::strcmp(q.family_name, "lmq") == 0);

        FakeResolver rk;
        add_kmq_syms(rk, true);
        QueueSymbols qk = resolve_queue(&FakeResolver::resolve, &rk);
        assert(qk.valid() && qk.family == QueueFamily::Kmq && std::strcmp(qk.family_name, "kmq") == 0);
        assert(!resolve_queue(&FakeResolver::resolve, &rk, QueueFamily::Lmq).valid());

        FakeResolver rk_fallback;
        add_kmq_syms(rk_fallback, false);
        QueueSymbols qkf = resolve_queue(&FakeResolver::resolve, &rk_fallback);
        assert(qkf.valid() && qkf.family == QueueFamily::Kmq);

        // Partial kmq table must fail closed
        rk.syms.erase("_ZN3kmq2r23tcp5Proxy9getServerEv");
        assert(!resolve_queue(&FakeResolver::resolve, &rk).valid());
    }

    // 4. resolve_model for lomodelrpc, kimodelrpc, explicit preference, and partial fail-closed
    {
        FakeResolver r;
        assert(!resolve_model(&FakeResolver::resolve, &r).valid_core());
        add_lo_model_syms(r);
        ModelSymbols lo = resolve_model(&FakeResolver::resolve, &r);
        assert(lo.valid_core() && lo.family == Family::LoModelRpc && std::strcmp(lo.family_name, "lomodelrpc") == 0);
        assert(!resolve_model(&FakeResolver::resolve, &r, Family::KiModelRpc).valid_core());

        FakeResolver rk;
        add_ki_model_syms(rk);
        ModelSymbols ki = resolve_model(&FakeResolver::resolve, &rk);
        assert(ki.valid_core() && ki.family == Family::KiModelRpc && std::strcmp(ki.family_name, "kimodelrpc") == 0);

        // Both present: auto chooses LoModelRpc, preference KiModelRpc chooses KiModelRpc
        add_ki_model_syms(r);
        assert(resolve_model(&FakeResolver::resolve, &r).family == Family::LoModelRpc);
        assert(resolve_model(&FakeResolver::resolve, &r, Family::KiModelRpc).family == Family::KiModelRpc);

        // Missing RTTI symbol fails closed
        rk.syms.erase("_ZTIN10kimodelapi14ObserverActionE");
        assert(!resolve_model(&FakeResolver::resolve, &rk).valid_core());
    }

    // 5. Dual observer RTTI & callback dispatch for both families
    {
        auto* lo_obs = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(lomodelapi::Observer));
        auto* lo_str = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(lomodelapi::ObserverString));
        auto* lo_act = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(lomodelapi::ObserverAction));
        auto* ki_obs = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(kimodelapi::Observer));
        auto* ki_str = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(kimodelapi::ObserverString));
        auto* ki_act = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(kimodelapi::ObserverAction));

        TestStringSink ssink;
        DualObserverString dstr(ssink);
        assert(dstr.verify_rtti(Family::LoModelRpc, lo_obs, lo_str));
        assert(dstr.verify_rtti(Family::KiModelRpc, ki_obs, ki_str));
        assert(!dstr.verify_rtti(Family::LoModelRpc, ki_obs, ki_str));
        assert(!dstr.verify_rtti(Family::KiModelRpc, lo_obs, lo_str));
        dstr.lo.changed("alpha");
        assert(ssink.changes == 1 && ssink.last == "alpha");
        dstr.ki.changed("beta");
        assert(ssink.changes == 2 && ssink.last == "beta");
        dstr.ki.invalidated();
        assert(ssink.invalidations == 1);

        TestInt64Sink isink;
        DualObserverInt64 di64(isink);
        di64.lo.changed(100);
        di64.ki.changed(200);
        di64.ki.invalidated();
        assert(isink.changes == 2 && isink.last == 200 && isink.invalidations == 1);

        TestActionSink asink;
        DualObserverAction dact(asink);
        assert(dact.verify_rtti(Family::LoModelRpc, lo_obs, lo_act));
        assert(dact.verify_rtti(Family::KiModelRpc, ki_obs, ki_act));
        assert(!dact.verify_rtti(Family::KiModelRpc, lo_obs, lo_act));
        std::vector<kimodelapi::Argument> ki_args;
        ki_args.emplace_back(int8_t(0), std::string("ki-val"));
        dact.ki.result(77, ki_args);
        assert(asink.results == 1 && asink.last_id == 77 && asink.last_vals.size() == 1 && asink.last_vals[0].value == "ki-val");
        dact.ki.error(78, -5);
        assert(asink.errors == 1 && asink.last_id == 78 && asink.last_err == -5);
        // Oversized (>32) Ki result invalidates
        std::vector<kimodelapi::Argument> huge(33, kimodelapi::Argument(0, "x"));
        dact.ki.result(79, huge);
        assert(asink.invalidations == 1);
    }

    // 6. NativeSettingsRpc under Family::KiModelRpc (read scalar + action invoke + pollAction)
    {
        FakeKiBackend backend;
        FakeKiBackend::active = &backend;
        backend.accesses["kilby.sl2.i32.video.backlight"] = FakeAccess{};
        backend.accesses["kilby.sl2.i32.video.backlight"].type = 1;
        backend.accesses["kilby.sl2.i32.video.backlight"].int_value = 55;
        backend.accesses["kilby.sl2.i32.video.backlight"].min_value = 0;
        backend.accesses["kilby.sl2.i32.video.backlight"].max_value = 100;
        backend.accesses["kilby.sl2.action.video.reset.picture.settings"] = FakeAccess{};
        backend.accesses["kilby.sl2.action.video.reset.picture.settings"].type = 5;

        int dummy_root = 1;
        std::recursive_mutex gate;
        NativeSettingsRpc::Abi abi;
        abi.root = &dummy_root;
        abi.family = Family::KiModelRpc;
        abi.type = &FakeKiBackend::get_type;
        abi.connect_ki = &FakeKiBackend::connect_ki;
        abi.disconnect_ki = &FakeKiBackend::disconnect_ki;
        abi.integer = &FakeKiBackend::get_int;
        abi.minimum = &FakeKiBackend::get_min;
        abi.maximum = &FakeKiBackend::get_max;
        abi.setInteger = &FakeKiBackend::set_int;
        abi.invoke_ki = &FakeKiBackend::invoke_ki;

        NativeSettingsRpc rpc(abi, gate);
        native_settings::Snapshot snap;
        assert(rpc.supported(native_settings::Contract::Backlight));
        assert(rpc.read(native_settings::Contract::Backlight, snap));
        assert(snap.available && snap.value == 55 && snap.minimum == 0 && snap.maximum == 100);

        native_settings::Snapshot resetSnap;
        assert(rpc.read(native_settings::Contract::ResetPicture, resetSnap));
        resetSnap.qualified = true;
        resetSnap.revision = 1;
        resetSnap.expires = 5000;
        native_settings::Request req;
        req.id = native_settings::Contract::ResetPicture;
        req.generation = 3;
        req.sequence = 9;
        req.revision = 1;
        NativeSettingsRpc::Tag tag;
        tag.generation = 3;
        tag.sequence = 9;
        tag.stage = 0;
        assert(rpc.execute(req, resetSnap, 1100, 0, tag, []() { return true; }));
        assert(backend.invoke_calls == 1);
        NativeSettingsRpc::Observation obs;
        assert(rpc.pollAction(tag, obs) && !obs.error && obs.code == 1);
        rpc.releaseAction();
        assert(backend.disconnect_calls >= 2);
    }

    // 7. native_source::Rpc under Family::KiModelRpc
    {
        FakeKiBackend backend;
        FakeKiBackend::active = &backend;
        auto add_str = [&](const char* k, const char* v) {
            backend.accesses[k] = FakeAccess{};
            backend.accesses[k].type = 2;
            backend.accesses[k].str_value = v;
        };
        auto add_int = [&](const char* k, int v) {
            backend.accesses[k] = FakeAccess{};
            backend.accesses[k].type = 1;
            backend.accesses[k].int_value = v;
        };
        add_str("kilby.sl2.str.source.input.current", "HDMI1");
        add_str("kilby.sl2.str.source.current.path", "HDMI1");
        add_str("kilby.sl2.str.source.app.current", "{\"sourceName\":\"launcher\"}");
        add_str("kilby.sl2.str.source.app.status", "{\"appStatus\":\"registered\"}");
        add_str("kilby.sl2.str.parental.lock.inputSource", "");
        add_str("kilby.sl2.str.hotelmode.source.lock", "");
        add_int("kilby.sl2.i32.parental.lock.switch.mode", 0);
        add_int("kilby.sl2.i32.hotelmode.hotel.mode", 0);
        add_int("kilby.sl2.i32.basic.settings.eula.dpp.general", 1);
        add_int("kilby.sl2.i32.basic.settings.eula.dpp.eula", 1);
        add_int("kilby.sl2.hdr.player.state", 0);
        add_int("kilby.sl2.hdr.recorder.permanent.expand", 0);
        backend.accesses["kilby.sl2.vstr.source.input.name"] = FakeAccess{};
        backend.accesses["kilby.sl2.vstr.source.input.name"].type = 4;
        backend.accesses["kilby.sl2.action.source.switch"] = FakeAccess{};
        backend.accesses["kilby.sl2.action.source.switch"].type = 5;

        auto vstr_size = [](void*, int& out) { out = 4; };
        auto vstr_vec = [](void*, std::vector<std::string>& out) {
            out = {"HDMI1", "HDMI 1", "HDMI 1", "1"};
        };

        int dummy_root = 1;
        auto borrowed = std::make_shared<NativeModelBorrowedRoot>(std::make_shared<std::recursive_mutex>());
        borrowed->abi.root = &dummy_root;
        borrowed->abi.family = Family::KiModelRpc;
        borrowed->abi.type = &FakeKiBackend::get_type;
        borrowed->abi.connect_ki = &FakeKiBackend::connect_ki;
        borrowed->abi.disconnect_ki = &FakeKiBackend::disconnect_ki;
        borrowed->abi.get = &FakeKiBackend::get_string;
        borrowed->abi.integer = &FakeKiBackend::get_int;
        borrowed->abi.size = vstr_size;
        borrowed->abi.vector = vstr_vec;
        borrowed->abi.invoke_ki = &FakeKiBackend::invoke_ki;
        borrowed->abi.rtti_observer = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(kimodelapi::Observer));
        borrowed->abi.rtti_observer_string = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(kimodelapi::ObserverString));
        borrowed->abi.rtti_observer_action = static_cast<const __cxxabiv1::__class_type_info*>(&typeid(kimodelapi::ObserverAction));

        native_source::Rpc srpc(borrowed, [](std::string& out) { out = "ok"; return true; });
        assert(srpc.healthy());
        native_source::Snapshot snap;
        assert(srpc.read(1, 1000, snap));
        assert(snap.input == "HDMI1" && snap.inputs.size() == 4);
        std::vector<lomodelapi::Argument> args;
        args.emplace_back(int8_t(0), std::string("1000"));
        args.emplace_back(int8_t(1), std::string("9"));
        args.emplace_back(int8_t(2), std::string("HDMI1"));
        args.emplace_back(int8_t(3), std::string("1"));
        auto res = srpc.submit(1, 1001, args,
            [](const native_source::Snapshot&) { return true; },
            [](const native_source::Snapshot&) { return true; });
        assert(res.status == native_source::SubmitResult::Submitted && res.attempted);
        assert(backend.invoke_calls == 1 && backend.last_args.size() == 4 && backend.last_args[2].value == "HDMI1");
    }

    // 7. Complete 100U7SAU (MTK9655 / V02.09.50U.Q0311) confirmed .dynsym symbol table
    {
        FakeResolver r100;
        void* p = reinterpret_cast<void*>(&dummy_fn);
        // libcsp-kmq-r2tcp.so + libframe.so
        r100.syms["_ZN3kmq2r23tcp5ProxyC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESA_b"] = p;
        r100.syms["_ZN3kmq2r23tcp5Proxy10initializeEv"] = p;
        r100.syms["_ZN3kmq2r23tcp5Proxy9getServerEv"] = p;
        r100.syms["_ZN5frame7Process12setKmqServerEP17_kmqServer_struct"] = p;
        // libmodel-rpc-client.so
        r100.syms["_ZN10kimodelrpc30createRemoteModelRootInterfaceEP17_kmqServer_struct"] = p;
        r100.syms["_ZN10kimodelrpc31destroyRemoteModelRootInterfaceEPN10kimodelapi13RootInterfaceE"] = p;
        r100.syms["_ZN10kimodelrpc17RootInterfaceImpl13getObjectTypeERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"] = p;
        r100.syms["_ZN10kimodelrpc17RootInterfaceImpl7connectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10kimodelapi8ObserverERPNS9_6AccessE"] = p;
        r100.syms["_ZN10kimodelrpc17RootInterfaceImpl10disconnectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10kimodelapi8ObserverEPNS9_6AccessE"] = p;
        r100.syms["_ZN10kimodelrpc16AccessStringImpl8getValueERNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"] = p;
        r100.syms["_ZN10kimodelrpc16AccessStringImpl8setValueERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"] = p;
        r100.syms["_ZN10kimodelrpc24AccessNumericIntegerImpl8getValueEv"] = p;
        r100.syms["_ZN10kimodelrpc24AccessNumericIntegerImpl6getMinEv"] = p;
        r100.syms["_ZN10kimodelrpc24AccessNumericIntegerImpl6getMaxEv"] = p;
        r100.syms["_ZN10kimodelrpc24AccessNumericIntegerImpl8setValueEi"] = p;
        r100.syms["_ZN10kimodelrpc22AccessNumericInt64Impl8getValueEv"] = p;
        r100.syms["_ZN10kimodelrpc22AccessVectorStringImpl7getSizeERi"] = p;
        r100.syms["_ZN10kimodelrpc22AccessVectorStringImpl9getVectorERSt6vectorINSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESaIS7_EE"] = p;
        r100.syms["_ZN10kimodelrpc30AccessVectorNumericIntegerImpl7getSizeERi"] = p;
        r100.syms["_ZN10kimodelrpc30AccessVectorNumericIntegerImpl9getVectorERSt6vectorIiSaIiEE"] = p;
        r100.syms["_ZN10kimodelrpc16AccessActionImpl6invokeERjRKSt6vectorIN10kimodelapi8ArgumentESaIS4_EE"] = p;
        r100.syms["_ZTIN10kimodelapi8ObserverE"] = const_cast<void*>(static_cast<const void*>(&typeid(kimodelapi::Observer)));
        r100.syms["_ZTIN10kimodelapi14ObserverStringE"] = const_cast<void*>(static_cast<const void*>(&typeid(kimodelapi::ObserverString)));
        r100.syms["_ZTIN10kimodelapi14ObserverActionE"] = const_cast<void*>(static_cast<const void*>(&typeid(kimodelapi::ObserverAction)));

        QueueSymbols q100 = resolve_queue(&FakeResolver::resolve, &r100);
        assert(q100.valid() && q100.family == QueueFamily::Kmq);
        ModelSymbols m100 = resolve_model(&FakeResolver::resolve, &r100);
        assert(m100.valid_core() && m100.family == Family::KiModelRpc);
        assert(m100.set_string && m100.get_min && m100.get_max && m100.set_int);
        assert(m100.get_int64 && m100.get_vstr_size && m100.get_vstr_vector);
        assert(m100.get_vint_size && m100.get_vint_vector);
        assert(m100.rtti_observer && m100.rtti_observer_string && m100.rtti_observer_action);
    }

    return 0;
}
'''


class NativeModelAbiTests(unittest.TestCase):
    def test_dual_abi_and_observers(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        if not compiler:
            self.skipTest("no host C++ compiler available")
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test_abi.cpp"
            exe = Path(tmp) / "test_abi"
            src.write_text(FIXTURE, encoding="utf-8")
            cmd = [
                compiler,
                "-std=c++11",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-I",
                str(HERE),
                str(src),
                "-o",
                str(exe),
                "-ldl",
                "-pthread",
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, f"binary failed:\n{run.stderr}\n{run.stdout}")


if __name__ == "__main__":
    unittest.main()
