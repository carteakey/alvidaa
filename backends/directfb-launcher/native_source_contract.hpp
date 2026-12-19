// SPDX-License-Identifier: MIT
#pragma once
#include "native_model_interface.hpp"
#include <functional>
#include <string>
#include <vector>

namespace native_source {
// Owner decision (stock VIDAA bar): input switching is enabled. Success is the
// stock normal-start request followed by a later current-source read equal to
// the target; Home returns to the launcher in the same process. There is no
// resource-grant, hardware-completion or release receipt (releasePathForResource
// is a no-op). Consent, parental/hotel/input locks, final owner/memory admission
// after blocking reads and the submission barriers remain. This is the single
// production switch for native source authority.
constexpr bool switching_enabled=true;
inline bool physical(const std::string& id) {
    return id=="TV"||id=="AVS"||id=="HDMI1"||id=="HDMI2"||id=="HDMI3"||id=="HDMI4";
}
inline std::string route(const std::string& id) { return "source:"+id; }
inline std::string source_id(const std::string& selection) {
    if(selection.compare(0,7,"source:")!=0)return {};
    const auto id=selection.substr(7);return physical(id)?id:std::string{};
}
// Raw, freshly read evidence, not an authorization cached by the UI. The
// resources field is the owning controller's memory-floor check, never catalog
// metadata and never a vendor resource grant.
struct Snapshot {
    unsigned generation=0;
    uint64_t revision=0, input_revision=0, captured_ms=0;
    std::string observed_input;
    std::string input,path,app,status,parental_sources,hotel_sources,resources;
    std::vector<std::string> inputs;
    int parental=-1,hotel=-1,consent=-1,eula=-1,player=-1,permanent_shift=-1;
    int release_request=-1;
    bool release_supported=false;
};
struct Submission {
    unsigned generation=0,request=0;
    uint64_t timestamp=0;
    std::string source;
};
// Rejected means no reservation and no invoke. Uncertain means a reservation
// may exist and MUST remain held for recovery, even when attempted is false.
// Submitted is a correlated send only; activation is a later current-source read.
struct SubmitResult {
    enum Status { Rejected, Uncertain, Submitted } status=Rejected;
    unsigned request=0;
    bool attempted=false;
};
using Validate=std::function<bool(const Snapshot&)>;
// Nonblocking final owner/resource reservation, AFTER all blocking reads and
// local validation. False must reserve nothing. True retains ownership until the
// source lifecycle returns to the launcher or fails, NOT merely until the send.
// No vendor calls, waits, or clean-cancellation side effects in this callback.
using Admission=std::function<bool(const Snapshot&)>;
// Model/Supervisor stay owner-thread confined. A vendor-backed submit holds the
// shared root gate across fresh read, validate, admit and invocation. After admit
// it rechecks local revision/revocation only: no vendor reads and no callback
// mutex held over invoke. Post-admission failure must return Uncertain, not false.
struct IO {
    virtual ~IO()=default;
    virtual bool read(unsigned generation,uint64_t now,Snapshot& out)=0;
    virtual SubmitResult submit(unsigned generation,uint64_t now,
        const std::vector<lomodelapi::Argument>& args,const Validate& validate,const Admission& admit)=0;
};
}
