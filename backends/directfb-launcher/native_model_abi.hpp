// SPDX-License-Identifier: MIT
// Runtime dual-family IPC queue (lmq / kmq) and Model-RPC (lomodelrpc /
// kimodelrpc) symbol resolution and native-RTTI dual observer wrappers.
// Enables one ARMv7 binary to run on both MTK9602 (lmq + lomodelrpc) and
// MTK9655 (kmq + kimodelrpc) firmwares while failing closed on incomplete ABIs.
#ifndef ALVIDAA_NATIVE_MODEL_ABI_HPP
#define ALVIDAA_NATIVE_MODEL_ABI_HPP

#include "native_model_interface.hpp"
#include <cstring>
#include <cxxabi.h>
#include <dlfcn.h>
#include <string>
#include <typeinfo>
#include <vector>

namespace native_model_abi {

enum class QueueFamily { Unknown = 0, Lmq, Kmq };
enum class Family { Unknown = 0, LoModelRpc, KiModelRpc };

typedef void* (*ResolveFn)(const char* symbol_name, void* ctx);
typedef void* (*DlopenFn)(const char* path, int flags, void* ctx);

inline void* default_resolve(const char* name, void*) {
    return dlsym(RTLD_DEFAULT, name);
}

inline void* default_dlopen(const char* path, int flags, void*) {
    return dlopen(path, flags);
}

template <class T>
inline T cast_sym(void* p) {
    return reinterpret_cast<T>(p);
}

inline QueueFamily parse_queue_preference(const char* value) {
    if (!value || !value[0] || std::strcmp(value, "auto") == 0) return QueueFamily::Unknown;
    if (std::strcmp(value, "lmq") == 0) return QueueFamily::Lmq;
    if (std::strcmp(value, "kmq") == 0) return QueueFamily::Kmq;
    return QueueFamily::Unknown;
}

inline Family parse_model_preference(const char* value) {
    if (!value || !value[0] || std::strcmp(value, "auto") == 0) return Family::Unknown;
    if (std::strcmp(value, "lomodelrpc") == 0 || std::strcmp(value, "lo") == 0) return Family::LoModelRpc;
    if (std::strcmp(value, "kimodelrpc") == 0 || std::strcmp(value, "ki") == 0) return Family::KiModelRpc;
    return Family::Unknown;
}

inline const char* queue_family_name(QueueFamily f) {
    switch (f) {
        case QueueFamily::Lmq: return "lmq";
        case QueueFamily::Kmq: return "kmq";
        case QueueFamily::Unknown:
        default: return "unknown";
    }
}

inline const char* model_family_name(Family f) {
    switch (f) {
        case Family::LoModelRpc: return "lomodelrpc";
        case Family::KiModelRpc: return "kimodelrpc";
        case Family::Unknown:
        default: return "unknown";
    }
}

struct QueueSymbols {
    QueueFamily family;
    const char* family_name;
    void (*proxy_ctor)(void*, const std::string&, const std::string&, bool);
    int (*proxy_init)(void*);
    void* (*proxy_get_server)(void*);
    void (*process_set_server)(void*, void*);

    QueueSymbols()
        : family(QueueFamily::Unknown),
          family_name("unknown"),
          proxy_ctor(nullptr),
          proxy_init(nullptr),
          proxy_get_server(nullptr),
          process_set_server(nullptr) {}

    bool valid() const {
        return family != QueueFamily::Unknown &&
               proxy_ctor != nullptr &&
               proxy_init != nullptr &&
               proxy_get_server != nullptr &&
               process_set_server != nullptr;
    }
};

inline QueueSymbols try_resolve_queue_family(QueueFamily target, ResolveFn resolve, void* ctx) {
    QueueSymbols s;
    if (!resolve) return s;
    if (target == QueueFamily::Lmq) {
        s.proxy_ctor = cast_sym<decltype(s.proxy_ctor)>(
            resolve("_ZN3lmq2r23tcp5ProxyC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESA_b", ctx));
        s.proxy_init = cast_sym<decltype(s.proxy_init)>(
            resolve("_ZN3lmq2r23tcp5Proxy10initializeEv", ctx));
        s.proxy_get_server = cast_sym<decltype(s.proxy_get_server)>(
            resolve("_ZN3lmq2r23tcp5Proxy9getServerEv", ctx));
        s.process_set_server = cast_sym<decltype(s.process_set_server)>(
            resolve("_ZN5frame7Process12setLmqServerEP17_lmqServer_struct", ctx));
        if (s.proxy_ctor && s.proxy_init && s.proxy_get_server && s.process_set_server) {
            s.family = QueueFamily::Lmq;
            s.family_name = "lmq";
        }
    } else if (target == QueueFamily::Kmq) {
        s.proxy_ctor = cast_sym<decltype(s.proxy_ctor)>(
            resolve("_ZN3kmq2r23tcp5ProxyC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESA_b", ctx));
        s.proxy_init = cast_sym<decltype(s.proxy_init)>(
            resolve("_ZN3kmq2r23tcp5Proxy10initializeEv", ctx));
        s.proxy_get_server = cast_sym<decltype(s.proxy_get_server)>(
            resolve("_ZN3kmq2r23tcp5Proxy9getServerEv", ctx));
        s.process_set_server = cast_sym<decltype(s.process_set_server)>(
            resolve("_ZN5frame7Process12setKmqServerEP17_kmqServer_struct", ctx));
        if (!s.process_set_server) {
            s.process_set_server = cast_sym<decltype(s.process_set_server)>(
                resolve("_ZN5frame7Process12setLmqServerEP17_lmqServer_struct", ctx));
        }
        if (s.proxy_ctor && s.proxy_init && s.proxy_get_server && s.process_set_server) {
            s.family = QueueFamily::Kmq;
            s.family_name = "kmq";
        }
    }
    return s;
}

inline QueueSymbols resolve_queue(ResolveFn resolve = default_resolve,
                                  void* ctx = nullptr,
                                  QueueFamily preferred = QueueFamily::Unknown) {
    if (preferred == QueueFamily::Lmq || preferred == QueueFamily::Kmq) {
        return try_resolve_queue_family(preferred, resolve, ctx);
    }
    QueueSymbols lo = try_resolve_queue_family(QueueFamily::Lmq, resolve, ctx);
    if (lo.valid()) return lo;
    QueueSymbols ki = try_resolve_queue_family(QueueFamily::Kmq, resolve, ctx);
    if (ki.valid()) return ki;
    return QueueSymbols();
}

inline QueueFamily open_queue_library(QueueFamily preferred = QueueFamily::Unknown,
                                      DlopenFn opener = default_dlopen,
                                      void* ctx = nullptr) {
    if (!opener) return QueueFamily::Unknown;
    const int flags = RTLD_NOW | RTLD_GLOBAL;
    if (preferred == QueueFamily::Lmq) {
        return opener("/usr/local/lib/libcsp-lmq-r2tcp.so", flags, ctx) ? QueueFamily::Lmq : QueueFamily::Unknown;
    }
    if (preferred == QueueFamily::Kmq) {
        return opener("/usr/local/lib/libcsp-kmq-r2tcp.so", flags, ctx) ? QueueFamily::Kmq : QueueFamily::Unknown;
    }
    if (opener("/usr/local/lib/libcsp-lmq-r2tcp.so", flags, ctx)) return QueueFamily::Lmq;
    if (opener("/usr/local/lib/libcsp-kmq-r2tcp.so", flags, ctx)) return QueueFamily::Kmq;
    return QueueFamily::Unknown;
}

struct ModelSymbols {
    Family family;
    const char* family_name;
    void* (*create_root)(void*);
    void (*destroy_root)(void*);
    int (*get_object_type)(void*, const std::string&);
    int (*connect_lo)(void*, const std::string&, lomodelapi::Observer*, void*&);
    void (*disconnect_lo)(void*, const std::string&, lomodelapi::Observer*, void*);
    int (*connect_ki)(void*, const std::string&, kimodelapi::Observer*, void*&);
    void (*disconnect_ki)(void*, const std::string&, kimodelapi::Observer*, void*);
    void (*get_string)(void*, std::string&);
    void (*set_string)(void*, const std::string&);
    int (*get_int)(void*);
    int (*get_min)(void*);
    int (*get_max)(void*);
    int (*set_int)(void*, int);
    long long (*get_int64)(void*);
    void (*get_vstr_size)(void*, int&);
    void (*get_vstr_vector)(void*, std::vector<std::string>&);
    void (*get_vint_size)(void*, int&);
    void (*get_vint_vector)(void*, std::vector<int>&);
    void (*invoke_action_lo)(void*, unsigned&, const std::vector<lomodelapi::Argument>&);
    void (*invoke_action_ki)(void*, unsigned&, const std::vector<kimodelapi::Argument>&);
    const __cxxabiv1::__class_type_info* rtti_observer;
    const __cxxabiv1::__class_type_info* rtti_observer_string;
    const __cxxabiv1::__class_type_info* rtti_observer_action;

    ModelSymbols()
        : family(Family::Unknown),
          family_name("unknown"),
          create_root(nullptr),
          destroy_root(nullptr),
          get_object_type(nullptr),
          connect_lo(nullptr),
          disconnect_lo(nullptr),
          connect_ki(nullptr),
          disconnect_ki(nullptr),
          get_string(nullptr),
          set_string(nullptr),
          get_int(nullptr),
          get_min(nullptr),
          get_max(nullptr),
          set_int(nullptr),
          get_int64(nullptr),
          get_vstr_size(nullptr),
          get_vstr_vector(nullptr),
          get_vint_size(nullptr),
          get_vint_vector(nullptr),
          invoke_action_lo(nullptr),
          invoke_action_ki(nullptr),
          rtti_observer(nullptr),
          rtti_observer_string(nullptr),
          rtti_observer_action(nullptr) {}

    bool valid_core() const {
        const bool has_family_ops =
            (family == Family::LoModelRpc && connect_lo && disconnect_lo && invoke_action_lo) ||
            (family == Family::KiModelRpc && connect_ki && disconnect_ki && invoke_action_ki);
        return has_family_ops &&
               create_root != nullptr &&
               destroy_root != nullptr &&
               get_object_type != nullptr &&
               get_string != nullptr &&
               get_int != nullptr &&
               rtti_observer != nullptr &&
               rtti_observer_action != nullptr;
    }

    int connect_observer(void* root, const std::string& key,
                         lomodelapi::Observer* lo, kimodelapi::Observer* ki,
                         void*& access) const {
        if (family == Family::KiModelRpc) {
            return connect_ki ? connect_ki(root, key, ki, access) : -1;
        }
        return connect_lo ? connect_lo(root, key, lo, access) : -1;
    }

    void disconnect_observer(void* root, const std::string& key,
                             lomodelapi::Observer* lo, kimodelapi::Observer* ki,
                             void* access) const {
        if (family == Family::KiModelRpc) {
            if (disconnect_ki) disconnect_ki(root, key, ki, access);
        } else {
            if (disconnect_lo) disconnect_lo(root, key, lo, access);
        }
    }

    void invoke_action(void* access, unsigned& request,
                       const std::vector<lomodelapi::Argument>& args) const {
        if (family == Family::KiModelRpc) {
            if (!invoke_action_ki) return;
            std::vector<kimodelapi::Argument> ki_args;
            ki_args.reserve(args.size());
            for (size_t i = 0; i < args.size(); ++i) {
                kimodelapi::Argument a(args[i].index, args[i].value);
                a.reserved_type = args[i].reserved_type;
                a.reserved_flags = args[i].reserved_flags;
                ki_args.push_back(a);
            }
            invoke_action_ki(access, request, ki_args);
        } else if (invoke_action_lo) {
            invoke_action_lo(access, request, args);
        }
    }
};

inline ModelSymbols try_resolve_model_family(Family target, ResolveFn resolve, void* ctx) {
    ModelSymbols s;
    if (!resolve) return s;
    if (target == Family::LoModelRpc) {
        s.create_root = cast_sym<decltype(s.create_root)>(
            resolve("_ZN10lomodelrpc30createRemoteModelRootInterfaceEP17_lmqServer_struct", ctx));
        s.destroy_root = cast_sym<decltype(s.destroy_root)>(
            resolve("_ZN10lomodelrpc31destroyRemoteModelRootInterfaceEPN10lomodelapi13RootInterfaceE", ctx));
        s.get_object_type = cast_sym<decltype(s.get_object_type)>(
            resolve("_ZN10lomodelrpc17RootInterfaceImpl13getObjectTypeERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE", ctx));
        s.connect_lo = cast_sym<decltype(s.connect_lo)>(
            resolve("_ZN10lomodelrpc17RootInterfaceImpl7connectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10lomodelapi8ObserverERPNS9_6AccessE", ctx));
        s.disconnect_lo = cast_sym<decltype(s.disconnect_lo)>(
            resolve("_ZN10lomodelrpc17RootInterfaceImpl10disconnectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10lomodelapi8ObserverEPNS9_6AccessE", ctx));
        s.get_string = cast_sym<decltype(s.get_string)>(
            resolve("_ZN10lomodelrpc16AccessStringImpl8getValueERNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE", ctx));
        s.set_string = cast_sym<decltype(s.set_string)>(
            resolve("_ZN10lomodelrpc16AccessStringImpl8setValueERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE", ctx));
        s.get_int = cast_sym<decltype(s.get_int)>(
            resolve("_ZN10lomodelrpc24AccessNumericIntegerImpl8getValueEv", ctx));
        s.get_min = cast_sym<decltype(s.get_min)>(
            resolve("_ZN10lomodelrpc24AccessNumericIntegerImpl6getMinEv", ctx));
        s.get_max = cast_sym<decltype(s.get_max)>(
            resolve("_ZN10lomodelrpc24AccessNumericIntegerImpl6getMaxEv", ctx));
        s.set_int = cast_sym<decltype(s.set_int)>(
            resolve("_ZN10lomodelrpc24AccessNumericIntegerImpl8setValueEi", ctx));
        s.get_int64 = cast_sym<decltype(s.get_int64)>(
            resolve("_ZN10lomodelrpc22AccessNumericInt64Impl8getValueEv", ctx));
        s.get_vstr_size = cast_sym<decltype(s.get_vstr_size)>(
            resolve("_ZN10lomodelrpc22AccessVectorStringImpl7getSizeERi", ctx));
        s.get_vstr_vector = cast_sym<decltype(s.get_vstr_vector)>(
            resolve("_ZN10lomodelrpc22AccessVectorStringImpl9getVectorERSt6vectorINSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESaIS7_EE", ctx));
        s.get_vint_size = cast_sym<decltype(s.get_vint_size)>(
            resolve("_ZN10lomodelrpc30AccessVectorNumericIntegerImpl7getSizeERi", ctx));
        s.get_vint_vector = cast_sym<decltype(s.get_vint_vector)>(
            resolve("_ZN10lomodelrpc30AccessVectorNumericIntegerImpl9getVectorERSt6vectorIiSaIiEE", ctx));
        s.invoke_action_lo = cast_sym<decltype(s.invoke_action_lo)>(
            resolve("_ZN10lomodelrpc16AccessActionImpl6invokeERjRKSt6vectorIN10lomodelapi8ArgumentESaIS4_EE", ctx));
        s.rtti_observer = cast_sym<decltype(s.rtti_observer)>(
            resolve("_ZTIN10lomodelapi8ObserverE", ctx));
        s.rtti_observer_string = cast_sym<decltype(s.rtti_observer_string)>(
            resolve("_ZTIN10lomodelapi14ObserverStringE", ctx));
        s.rtti_observer_action = cast_sym<decltype(s.rtti_observer_action)>(
            resolve("_ZTIN10lomodelapi14ObserverActionE", ctx));
        s.family = Family::LoModelRpc;
        s.family_name = "lomodelrpc";
        if (!s.valid_core()) return ModelSymbols();
    } else if (target == Family::KiModelRpc) {
        s.create_root = cast_sym<decltype(s.create_root)>(
            resolve("_ZN10kimodelrpc30createRemoteModelRootInterfaceEP17_kmqServer_struct", ctx));
        if (!s.create_root) {
            s.create_root = cast_sym<decltype(s.create_root)>(
                resolve("_ZN10kimodelrpc30createRemoteModelRootInterfaceEP17_lmqServer_struct", ctx));
        }
        s.destroy_root = cast_sym<decltype(s.destroy_root)>(
            resolve("_ZN10kimodelrpc31destroyRemoteModelRootInterfaceEPN10kimodelapi13RootInterfaceE", ctx));
        s.get_object_type = cast_sym<decltype(s.get_object_type)>(
            resolve("_ZN10kimodelrpc17RootInterfaceImpl13getObjectTypeERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE", ctx));
        s.connect_ki = cast_sym<decltype(s.connect_ki)>(
            resolve("_ZN10kimodelrpc17RootInterfaceImpl7connectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10kimodelapi8ObserverERPNS9_6AccessE", ctx));
        s.disconnect_ki = cast_sym<decltype(s.disconnect_ki)>(
            resolve("_ZN10kimodelrpc17RootInterfaceImpl10disconnectERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEPN10kimodelapi8ObserverEPNS9_6AccessE", ctx));
        s.get_string = cast_sym<decltype(s.get_string)>(
            resolve("_ZN10kimodelrpc16AccessStringImpl8getValueERNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE", ctx));
        s.set_string = cast_sym<decltype(s.set_string)>(
            resolve("_ZN10kimodelrpc16AccessStringImpl8setValueERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE", ctx));
        s.get_int = cast_sym<decltype(s.get_int)>(
            resolve("_ZN10kimodelrpc24AccessNumericIntegerImpl8getValueEv", ctx));
        s.get_min = cast_sym<decltype(s.get_min)>(
            resolve("_ZN10kimodelrpc24AccessNumericIntegerImpl6getMinEv", ctx));
        s.get_max = cast_sym<decltype(s.get_max)>(
            resolve("_ZN10kimodelrpc24AccessNumericIntegerImpl6getMaxEv", ctx));
        s.set_int = cast_sym<decltype(s.set_int)>(
            resolve("_ZN10kimodelrpc24AccessNumericIntegerImpl8setValueEi", ctx));
        s.get_int64 = cast_sym<decltype(s.get_int64)>(
            resolve("_ZN10kimodelrpc22AccessNumericInt64Impl8getValueEv", ctx));
        s.get_vstr_size = cast_sym<decltype(s.get_vstr_size)>(
            resolve("_ZN10kimodelrpc22AccessVectorStringImpl7getSizeERi", ctx));
        s.get_vstr_vector = cast_sym<decltype(s.get_vstr_vector)>(
            resolve("_ZN10kimodelrpc22AccessVectorStringImpl9getVectorERSt6vectorINSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESaIS7_EE", ctx));
        s.get_vint_size = cast_sym<decltype(s.get_vint_size)>(
            resolve("_ZN10kimodelrpc30AccessVectorNumericIntegerImpl7getSizeERi", ctx));
        s.get_vint_vector = cast_sym<decltype(s.get_vint_vector)>(
            resolve("_ZN10kimodelrpc30AccessVectorNumericIntegerImpl9getVectorERSt6vectorIiSaIiEE", ctx));
        s.invoke_action_ki = cast_sym<decltype(s.invoke_action_ki)>(
            resolve("_ZN10kimodelrpc16AccessActionImpl6invokeERjRKSt6vectorIN10kimodelapi8ArgumentESaIS4_EE", ctx));
        s.rtti_observer = cast_sym<decltype(s.rtti_observer)>(
            resolve("_ZTIN10kimodelapi8ObserverE", ctx));
        s.rtti_observer_string = cast_sym<decltype(s.rtti_observer_string)>(
            resolve("_ZTIN10kimodelapi14ObserverStringE", ctx));
        s.rtti_observer_action = cast_sym<decltype(s.rtti_observer_action)>(
            resolve("_ZTIN10kimodelapi14ObserverActionE", ctx));
        s.family = Family::KiModelRpc;
        s.family_name = "kimodelrpc";
        if (!s.valid_core()) return ModelSymbols();
    }
    return s;
}

inline ModelSymbols resolve_model(ResolveFn resolve = default_resolve,
                                  void* ctx = nullptr,
                                  Family preferred = Family::Unknown) {
    if (preferred == Family::LoModelRpc || preferred == Family::KiModelRpc) {
        return try_resolve_model_family(preferred, resolve, ctx);
    }
    ModelSymbols lo = try_resolve_model_family(Family::LoModelRpc, resolve, ctx);
    if (lo.valid_core()) return lo;
    ModelSymbols ki = try_resolve_model_family(Family::KiModelRpc, resolve, ctx);
    if (ki.valid_core()) return ki;
    return ModelSymbols();
}

// Native-RTTI dual-family observer adapters. Each embeds one lomodelapi
// observer and one kimodelapi observer so vendor __dynamic_cast matches the
// exact C++ type_info for whichever library family is loaded at runtime.
struct StringSink {
    virtual ~StringSink() = default;
    virtual void on_invalidated() = 0;
    virtual void on_changed(const std::string& value) = 0;
};

struct DualObserverString {
    struct Lo final : lomodelapi::ObserverString {
        StringSink& sink;
        explicit Lo(StringSink& s) : sink(s) {}
        void invalidated() override { sink.on_invalidated(); }
        void changed(const std::string& v) override { sink.on_changed(v); }
    } lo;
    struct Ki final : kimodelapi::ObserverString {
        StringSink& sink;
        explicit Ki(StringSink& s) : sink(s) {}
        void invalidated() override { sink.on_invalidated(); }
        void changed(const std::string& v) override { sink.on_changed(v); }
    } ki;

    explicit DualObserverString(StringSink& s) : lo(s), ki(s) {}

    bool verify_rtti(Family f,
                     const __cxxabiv1::__class_type_info* base,
                     const __cxxabiv1::__class_type_info* typed) {
        if (!base || !typed) return false;
        if (f == Family::KiModelRpc) {
            return __cxxabiv1::__dynamic_cast(&ki, base, typed, 0) == &ki;
        }
        return __cxxabiv1::__dynamic_cast(&lo, base, typed, 0) == &lo;
    }
};

struct Int64Sink {
    virtual ~Int64Sink() = default;
    virtual void on_invalidated() = 0;
    virtual void on_changed(long long value) = 0;
};

struct DualObserverInt64 {
    struct Lo final : lomodelapi::ObserverNumericInt64 {
        Int64Sink& sink;
        explicit Lo(Int64Sink& s) : sink(s) {}
        void invalidated() override { sink.on_invalidated(); }
        void changed(long long v) override { sink.on_changed(v); }
    } lo;
    struct Ki final : kimodelapi::ObserverNumericInt64 {
        Int64Sink& sink;
        explicit Ki(Int64Sink& s) : sink(s) {}
        void invalidated() override { sink.on_invalidated(); }
        void changed(long long v) override { sink.on_changed(v); }
    } ki;

    explicit DualObserverInt64(Int64Sink& s) : lo(s), ki(s) {}
};

struct ActionSink {
    virtual ~ActionSink() = default;
    virtual void on_invalidated() = 0;
    virtual void on_result(unsigned id, const std::vector<lomodelapi::Argument>& values) = 0;
    virtual void on_error(unsigned id, int code) = 0;
};

struct DualObserverAction {
    struct Lo final : lomodelapi::ObserverAction {
        ActionSink& sink;
        explicit Lo(ActionSink& s) : sink(s) {}
        void invalidated() override { sink.on_invalidated(); }
        void result(unsigned id, const std::vector<lomodelapi::Argument>& values) override {
            sink.on_result(id, values);
        }
        void error(unsigned id, int code) override { sink.on_error(id, code); }
    } lo;
    struct Ki final : kimodelapi::ObserverAction {
        ActionSink& sink;
        explicit Ki(ActionSink& s) : sink(s) {}
        void invalidated() override { sink.on_invalidated(); }
        void result(unsigned id, const std::vector<kimodelapi::Argument>& values) override {
            if (values.size() > 32) {
                sink.on_invalidated();
                return;
            }
            std::vector<lomodelapi::Argument> converted;
            converted.reserve(values.size());
            for (size_t i = 0; i < values.size(); ++i) {
                lomodelapi::Argument a(values[i].index, values[i].value);
                a.reserved_type = values[i].reserved_type;
                a.reserved_flags = values[i].reserved_flags;
                converted.push_back(a);
            }
            sink.on_result(id, converted);
        }
        void error(unsigned id, int code) override { sink.on_error(id, code); }
    } ki;

    explicit DualObserverAction(ActionSink& s) : lo(s), ki(s) {}

    bool verify_rtti(Family f,
                     const __cxxabiv1::__class_type_info* base,
                     const __cxxabiv1::__class_type_info* typed) {
        if (!base || !typed) return false;
        if (f == Family::KiModelRpc) {
            return __cxxabiv1::__dynamic_cast(&ki, base, typed, 0) == &ki;
        }
        return __cxxabiv1::__dynamic_cast(&lo, base, typed, 0) == &lo;
    }
};

}  // namespace native_model_abi

#endif
