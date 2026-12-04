// SPDX-License-Identifier: MIT
// Recovered P1015 ARM C++11 model ABI, not a portable SDK.
#ifndef ALVIDAA_NATIVE_MODEL_INTERFACE_HPP
#define ALVIDAA_NATIVE_MODEL_INTERFACE_HPP
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
namespace lomodelapi {
// libdtv_model_access.so: constructor 0x53068; decimal conversion 0x528a4.
// Scalars are textual. Index is a signed byte, NOT a numeric/string type tag.
// libmodel-rpc-client.so 0x41989cd8 copies the first two shorts and string data.
struct Argument {
    int16_t reserved_type;
    int8_t index;
    uint8_t reserved_flags;
    std::string value;
    Argument(int8_t position,const std::string& text)
        : reserved_type(0),index(position),reserved_flags(0),value(text) {}
};
// Shipped Observer vtable: two destructors, then a no-argument void hook.
// Treat that hook as invalidation; never acknowledge continued availability.
class Observer {
public:
    virtual ~Observer() = default;
    virtual void invalidated() = 0;
};
class ObserverString : public Observer {
public:
    virtual void changed(const std::string&) = 0;
};
// AccessNumericInt64Impl callback at 0x41952738: slot 0xc, value in r2/r3.
class ObserverNumericInt64 : public Observer {
public:
    virtual void changed(long long) = 0;
};
class ObserverAction : public Observer {
public:
    // AccessActionImpl::initObserverNotificationReLocks: offsets 0xc/0x10.
    virtual void result(unsigned request,const std::vector<Argument>&) = 0;
    virtual void error(unsigned request,int code) = 0;
};
#if defined(__arm__)
static_assert(sizeof(Argument)==28 && offsetof(Argument,value)==4,"P1015 Argument ABI");
static_assert(sizeof(Observer)==4 && sizeof(ObserverString)==4 && sizeof(ObserverNumericInt64)==4 && sizeof(ObserverAction)==4,"P1015 observer ABI");
#endif
}
// MTK9655 (e.g. 100U7SAU V02.09.50U.Q0311) renames lomodelapi/lomodelrpc to
// kimodelapi/kimodelrpc while preserving the same observer/argument design.
// Keeping distinct namespaces gives vendor __dynamic_cast native C++ RTTI for
// both families in one binary without undefined casts.
namespace kimodelapi {
struct Argument {
    int16_t reserved_type;
    int8_t index;
    uint8_t reserved_flags;
    std::string value;
    Argument(int8_t position,const std::string& text)
        : reserved_type(0),index(position),reserved_flags(0),value(text) {}
};
class Observer {
public:
    virtual ~Observer() = default;
    virtual void invalidated() = 0;
};
class ObserverString : public Observer {
public:
    virtual void changed(const std::string&) = 0;
};
class ObserverNumericInt64 : public Observer {
public:
    virtual void changed(long long) = 0;
};
class ObserverAction : public Observer {
public:
    virtual void result(unsigned request,const std::vector<Argument>&) = 0;
    virtual void error(unsigned request,int code) = 0;
};
#if defined(__arm__)
static_assert(sizeof(Argument)==28 && offsetof(Argument,value)==4,"kimodelapi Argument ABI");
static_assert(sizeof(Observer)==4 && sizeof(ObserverString)==4 && sizeof(ObserverNumericInt64)==4 && sizeof(ObserverAction)==4,"kimodelapi observer ABI");
#endif
}
#endif
