// SPDX-License-Identifier: MIT
#pragma once
#include "native_model_abi.hpp"
#include <atomic>
#include <memory>
#include <mutex>

// Internal transport lease, not action authority. Only the root owner revokes it.
// The shared gate outlives the owner if a retired adapter still holds a lease.
struct NativeModelBorrowedRoot {
    struct Abi {
        void* root=nullptr;
        native_model_abi::Family family=native_model_abi::Family::LoModelRpc;
        int (*type)(void*,const std::string&)=nullptr;
        int (*connect)(void*,const std::string&,lomodelapi::Observer*,void*&)=nullptr;
        void (*disconnect)(void*,const std::string&,lomodelapi::Observer*,void*)=nullptr;
        int (*connect_ki)(void*,const std::string&,kimodelapi::Observer*,void*&)=nullptr;
        void (*disconnect_ki)(void*,const std::string&,kimodelapi::Observer*,void*)=nullptr;
        void (*get)(void*,std::string&)=nullptr;
        int (*integer)(void*)=nullptr;
        void (*size)(void*,int&)=nullptr;
        void (*vector)(void*,std::vector<std::string>&)=nullptr;
        void (*invoke)(void*,unsigned&,const std::vector<lomodelapi::Argument>&)=nullptr;
        void (*invoke_ki)(void*,unsigned&,const std::vector<kimodelapi::Argument>&)=nullptr;
        const __cxxabiv1::__class_type_info* rtti_observer=nullptr;
        const __cxxabiv1::__class_type_info* rtti_observer_string=nullptr;
        const __cxxabiv1::__class_type_info* rtti_observer_action=nullptr;
    } abi;
    struct Attachment {
        virtual ~Attachment()=default;
        virtual void retire(const Abi&)=0; // Gate held; callback locks released before vendor calls.
    };
    const std::shared_ptr<std::recursive_mutex> gate;
    std::atomic<bool> invalid{false};
    bool revoked=false; // gate protected
private:
    std::vector<std::shared_ptr<Attachment>> attachments_;
public:
    explicit NativeModelBorrowedRoot(std::shared_ptr<std::recursive_mutex> sharedGate):gate(std::move(sharedGate)){}
    NativeModelBorrowedRoot(const NativeModelBorrowedRoot&)=delete;
    NativeModelBorrowedRoot& operator=(const NativeModelBorrowedRoot&)=delete;
    bool live() const {return !revoked&&!invalid.load()&&abi.root; } // gate held
    void retain(const std::shared_ptr<Attachment>& attachment) {
        // Neither disconnect nor destroyRoot is a proven callback barrier. Keep
        // inert observer objects until process exit; no owner/UI/Rpc references
        // may be reachable from them. Intentionally not a static destructor.
        static auto* mutex=new std::mutex;
        static auto* retained=new std::vector<std::shared_ptr<Attachment>>;
        std::lock_guard<std::mutex> lock(*mutex);
        retained->push_back(attachment);
        attachments_.push_back(attachment);
    }
    // Publish before waiting: a blocked pre-admission read must not get to launch
    // merely because shutdown is queued behind its vendor-call gate.
    void request_revocation() {invalid.store(true);}
    void revoke() {
        request_revocation();
        std::lock_guard<std::recursive_mutex> lock(*gate);
        if(revoked)return;
        revoked=true;invalid=true;
        for(const auto& attachment:attachments_)attachment->retire(abi);
        attachments_.clear();abi.root=nullptr;
    }
};
