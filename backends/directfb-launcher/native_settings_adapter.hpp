// SPDX-License-Identifier: MIT
#pragma once
#include "native_settings_contracts.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace native_settings {
// Trusted parent configuration, not UI/JSON/command metadata. Neither fact has
// been qualified for this shared RPC root on target; production defaults OFF.
struct RpcQualification {
    bool serializedWorkerReads=false;
    bool legacyScalarObservedWrites=false;
    bool pictureSoundScalarObservedWrites=false;
    bool systemCecAccessibilityScalarObservedWrites=false;
    bool inputLockWrites=false;
    bool inputRenameWorkflows=false;
    bool channelEditWorkflows=false;
    bool networkWorkflows=false;
    bool bluetoothWorkflows=false;
    bool resetWorkflows=false;
    bool tuningWorkflows=false;
    bool eagerCapabilityDiscovery=false;
    uint64_t bluetoothDiscoveryMs=6000;
    uint64_t tuningGraceMs=1500;
    uint64_t tuningTimeoutMs=180000;
};
inline uint64_t settingsMonotonicMs(){return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}

// A single worker owns RPC execution; callbacks only manipulate bounded cached
// state. Transport is NativeSettingsRpc in production, the same ABI fake in tests.
// PIN/prohibited contracts remain strictly refused; admitted workflows
// require explicit parent qualification flags.
template<class Transport> class NativeSettingsAdapter {
    struct Cache {Snapshot snapshot;uint64_t epoch=0,refreshSeq=0;unsigned source=0;bool policy=false,wanted=false;};
    Transport& rpc_;const RpcQualification qualification_;
    std::mutex mutex_;std::condition_variable wake_,readDone_;std::thread worker_;
    std::array<Cache,unsigned(Contract::Count)> cache_;
    bool stop_=false,ready_=false,owned_=false,pending_=false,cancel_=false,mutated_=false,inFlight_=false,rollbackSent_=false,terminal_=false;
    uint64_t epoch_=0,lease_=0,revision_=0,lastGeneration_=0,lastSequence_=0,operationEpoch_=0,capabilityExpires_=0,readbackDeadline_=0,sweepEpoch_=0;
    unsigned operationSource_=0;Request request_;Snapshot before_,verified_;Completion completion_;
    int setterStatus_=0;bool hasVerified_=false;
    bool actionPending_=false;typename Transport::Tag actionTag_;
    Secret pendingSecret_;
    unsigned workflowStage_=0;
    bool workflowDispatched_=false,workflowActionDone_=false,cleanupSent_=false;
    uint64_t discoveryUntil_=0,pairChallengeSeq_=0,pairChallenge_=0,stageDeadline_=0,scanGraceUntil_=0,cleanupDeadline_=0;
    std::string pairCode_;
    bool pairChoicePending_=false,pairChoiceAccept_=false,pairChoiceSent_=false,pairRejected_=false;
    bool scanSawRunning_=false,scanTimedOut_=false,tuningCleanupActive_=false,progressDirty_=false;
    int progress_=-1;
    std::vector<Step> cleanupSteps_;
    size_t cleanupIndex_=0;
    static bool legacy(Contract id){const auto* d=descriptor(id);return d&&d->legacy>=0;}
    bool writableContract(Contract id)const{
        return (legacy(id)&&qualification_.legacyScalarObservedWrites)||
               (pictureSoundScalar(id)&&qualification_.pictureSoundScalarObservedWrites)||
               (systemCecAccessibilityScalar(id)&&qualification_.systemCecAccessibilityScalarObservedWrites)||
               (inputLockContract(id)&&qualification_.inputLockWrites)||
               (inputRenameContract(id)&&qualification_.inputRenameWorkflows)||
               (channelEditContract(id)&&qualification_.channelEditWorkflows)||
               (networkWorkflowContract(id)&&qualification_.networkWorkflows)||
               (bluetoothWorkflowContract(id)&&qualification_.bluetoothWorkflows)||
               (resetWorkflowContract(id)&&qualification_.resetWorkflows)||
               (tuningWorkflowContract(id)&&qualification_.tuningWorkflows);
    }
    bool owner(uint64_t epoch){std::lock_guard<std::mutex> l(mutex_);return owned_&&epoch_==epoch&&lease_>settingsMonotonicMs();}
    void clearWorkflowTransientLocked(){
        pendingSecret_.clear();
        workflowStage_=0;workflowDispatched_=false;workflowActionDone_=false;cleanupSent_=false;
        discoveryUntil_=0;stageDeadline_=0;scanGraceUntil_=0;cleanupDeadline_=0;
        pairChallenge_=0;pairCode_.clear();pairChoicePending_=false;pairChoiceAccept_=false;pairChoiceSent_=false;pairRejected_=false;
        scanSawRunning_=false;scanTimedOut_=false;tuningCleanupActive_=false;progressDirty_=false;progress_=-1;
        cleanupSteps_.clear();cleanupIndex_=0;
    }
    void finish(Result result){
        std::lock_guard<std::mutex> l(mutex_);
        if(inFlight_||(result==Result::Succeeded&&cancel_))return;
        pendingSecret_.clear();
        pairChallenge_=0;pairCode_.clear();pairChoicePending_=false;
        progressDirty_=false;
        completion_.generation=request_.generation;completion_.sequence=request_.sequence;completion_.result=result;completion_.setterStatus=setterStatus_;completion_.settled=true;terminal_=true;mutated_=false;
    }
    void refresh(Contract id){
        uint64_t epoch;{std::lock_guard<std::mutex> l(mutex_);epoch=epoch_;}
        Snapshot value;unsigned source=0;
        const bool available=rpc_.read(id,value),allowed=available&&rpc_.policy(),sourceOk=rpc_.ownership(source);
        const bool sup=available?true:(sourceOk?rpc_.supported(id):true);
        std::lock_guard<std::mutex> l(mutex_);Cache& c=cache_[unsigned(id)];
        auto done=[&]{++c.refreshSeq;readDone_.notify_all();};
        if(!sourceOk||!owned_||epoch!=epoch_||lease_<=settingsMonotonicMs()){c.snapshot=Snapshot();done();return;}
        if(!available){
            c.snapshot=Snapshot();
            if(!sup){
                c.snapshot.unsupported=true;
                c.snapshot.expires=settingsMonotonicMs()+10000;
                c.epoch=epoch;c.source=source;c.policy=allowed;
            }
            done();return;
        }
        auto store=[&](Contract slot,Snapshot snap){
            Cache& dst=cache_[unsigned(slot)];
            if(slot==Contract::BluetoothSelect&&pending_&&!terminal_&&request_.id==Contract::BluetoothSelect&&pairChallenge_&&!pairCode_.empty()){
                snap.challenge=pairChallenge_;snap.challengeGeneration=request_.generation;snap.challengeSequence=request_.sequence;snap.pairingCode=pairCode_;
            }
            const bool same=dst.snapshot.available&&dst.epoch==epoch&&dst.source==source&&dst.policy==allowed&&
                dst.snapshot.value==snap.value&&dst.snapshot.minimum==snap.minimum&&dst.snapshot.maximum==snap.maximum&&
                dst.snapshot.choices==snap.choices&&dst.snapshot.display==snap.display&&dst.snapshot.networkMode==snap.networkMode&&
                dst.snapshot.inputSources==snap.inputSources&&dst.snapshot.lockedSources==snap.lockedSources&&
                dst.snapshot.channels==snap.channels&&
                dst.snapshot.bluetoothDevices==snap.bluetoothDevices&&dst.snapshot.securityModes==snap.securityModes&&
                dst.snapshot.tunerProfile==snap.tunerProfile&&dst.snapshot.country==snap.country&&
                dst.snapshot.tunerSource==snap.tunerSource&&dst.snapshot.tuningChannels==snap.tuningChannels&&
                dst.snapshot.challenge==snap.challenge&&dst.snapshot.pairingCode==snap.pairingCode;
            if(!same&&revision_==UINT64_MAX){dst.snapshot=Snapshot();return;}
            snap.revision=same?dst.snapshot.revision:++revision_;
            snap.expires=settingsMonotonicMs()+5000;
            const auto* d=descriptor(slot);
            snap.qualified=writableContract(slot)&&allowed&&(d&&d->kind==Kind::Scalar?scalarDomain(slot,snap,snap.value):true);
            dst.snapshot=snap;dst.epoch=epoch;dst.source=source;dst.policy=allowed;
        };
        store(id,value);
        if(id==Contract::Bluetooth){
            for(Contract sub:{Contract::BluetoothEnable,Contract::BluetoothDisable,Contract::BluetoothSelect,Contract::BluetoothDelete})
                store(sub,value);
        }else if(id==Contract::ChannelEdit){
            store(Contract::ChannelAttributeSet,value);
        }else if(id==Contract::ChannelAttributeSet){
            store(Contract::ChannelEdit,value);
        }
        done();
    }
    void workflowOperation(Request r,Snapshot prior,bool cancel,bool mutated,bool rollbackSent,uint64_t epoch,uint64_t expires,unsigned source){
        if(cancel&&!mutated){finish(Result::Cancelled);return;}
        if(!owner(epoch)){if(!mutated)finish(Result::Rejected);return;}
        unsigned observedSource=0;
        if(!rpc_.ownership(observedSource)||observedSource!=source||!rpc_.policy()){if(!mutated)finish(Result::Rejected);return;}
        if(!owner(epoch))return;

        // Stage execution phase: run fixed recipe steps sequentially, awaiting
        // any intermediate Action / SourceAdmission callback before advancing.
        if(!workflowDispatched_){
            if(actionPending_){
                typename Transport::Observation ev;
                bool settled=false;
                while(rpc_.pollAction(actionTag_,ev)){
                    rpc_.releaseAction();actionPending_=false;settled=true;
                    if(ev.error){
                        {std::lock_guard<std::mutex> l(mutex_);setterStatus_=ev.code?ev.code:-1;}
                        finish(Result::Failed);return;
                    }
                    break;
                }
                if(!settled){
                    if(settingsMonotonicMs()>=stageDeadline_){
                        rpc_.releaseAction();actionPending_=false;
                        finish(Result::Failed);
                    }
                    return;
                }
            }
            Snapshot fresh;
            if(!rpc_.read(r.id,fresh)){if(!mutated)finish(Result::Rejected);else finish(Result::Failed);return;}
            if(!owner(epoch))return;
            if(!mutated){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                if(expires<=settingsMonotonicMs()){finish(Result::Rejected);return;}
                if(r.id==Contract::InputLocks&&(fresh.inputSources!=prior.inputSources||fresh.lockedSources!=prior.lockedSources)){finish(Result::Rejected);return;}
                if(r.id==Contract::InputRename&&fresh.inputSources!=prior.inputSources){finish(Result::Rejected);return;}
                if(r.id==Contract::ChannelAttributeSet&&fresh.channels!=prior.channels){finish(Result::Rejected);return;}
                if((r.id==Contract::BluetoothSelect||r.id==Contract::BluetoothDelete)&&fresh.bluetoothDevices!=prior.bluetoothDevices){finish(Result::Rejected);return;}
            }else if(cancel){
                // Cancelling before the final Action step leaves active config untouched.
                // For ManualTune, restore any already-set manual dialog/tunerinfo flags.
                if(r.id==Contract::ManualTune&&workflowStage_>2){
                    const auto restoreFlag=[&](const char* key,unsigned stg){
                        Step z(StepType::Integer,key,0,{});
                        typename Transport::Tag ztag;ztag.generation=r.generation;ztag.sequence=r.sequence;ztag.stage=stg;
                        const auto zadmit=[&](){
                            unsigned cs=0;
                            if(!rpc_.ownership(cs)||cs!=source||!rpc_.policy())return false;
                            std::lock_guard<std::mutex> l(mutex_);
                            if(!pending_||terminal_||inFlight_||!owned_||epoch_!=epoch||lease_<=settingsMonotonicMs())return false;
                            inFlight_=true;return true;
                        };
                        try {rpc_.executeAuxiliaryStep(z,ztag,zadmit);}
                        catch(...) {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;throw;}
                        {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;}
                    };
                    restoreFlag("kilby.sl2.i32.channel.search.dialog.manual.open",98);
                    restoreFlag("kilby.sl2.i32.servicemode.tunerinfo.enable",99);
                }
                finish(Result::Cancelled);return;
            }
            fresh.available=true;fresh.qualified=true;fresh.revision=r.revision;fresh.expires=settingsMonotonicMs()+1000;
            Request execReq=r;
            if(r.id==Contract::WifiConnect){
                std::lock_guard<std::mutex> l(mutex_);
                execReq.secret=pendingSecret_.size()?pendingSecret_.data():nullptr;
                execReq.secretSize=pendingSecret_.size();
            }
            std::vector<Step> plan;
            if(!validateRequest(execReq,fresh,settingsMonotonicMs())||!recipe(execReq,plan,&fresh)||workflowStage_>=plan.size()){
                if(!mutated)finish(Result::Rejected);else finish(Result::Failed);return;
            }
            const Step& step=plan[workflowStage_];
            const bool isAction=(step.type==StepType::Action||step.type==StepType::SourceAdmission||step.type==StepType::StringThenIntegers);
            {std::lock_guard<std::mutex> l(mutex_);if(!owned_||epoch_!=epoch||lease_<=settingsMonotonicMs())return;if(cancel_)return;}
            unsigned finalSource=0;
            if(!rpc_.ownership(finalSource)||finalSource!=source||!rpc_.policy()||!owner(epoch)){if(!mutated)finish(Result::Rejected);return;}
            typename Transport::Tag tag;tag.generation=r.generation;tag.sequence=r.sequence;tag.stage=workflowStage_;
            bool admitted=false;
            const auto admit=[&](){
                unsigned currentSource=0;
                if(!rpc_.ownership(currentSource)||currentSource!=source||!rpc_.policy())return false;
                std::lock_guard<std::mutex> l(mutex_);const uint64_t now=settingsMonotonicMs();
                if(!pending_||terminal_||inFlight_||!owned_||epoch_!=epoch||operationEpoch_!=epoch||lease_<=now||
                   request_.generation!=r.generation||request_.sequence!=r.sequence||request_.id!=r.id||request_.revision!=r.revision||
                   cancel_||(!mutated&&capabilityExpires_<=now))return false;
                admitted=true;inFlight_=true;mutated_=true;return true;
            };
            bool sent=false;int status=0;
            try {sent=rpc_.execute(execReq,fresh,settingsMonotonicMs(),workflowStage_,tag,admit,&status);}
            catch(...) {std::lock_guard<std::mutex> l(mutex_);pendingSecret_.clear();inFlight_=false;throw;}
            {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;setterStatus_=status;}
            if(!sent){
                if(admitted&&status!=0)finish(Result::Failed);
                else if(!admitted&&!mutated)finish(Result::Rejected);
                else finish(Result::Failed);
                return;
            }
            if(isAction){actionPending_=true;actionTag_=tag;stageDeadline_=settingsMonotonicMs()+10000;}
            ++workflowStage_;
            if(workflowStage_>=plan.size()){
                const uint64_t now=settingsMonotonicMs();
                {std::lock_guard<std::mutex> l(mutex_);pendingSecret_.clear();}
                workflowDispatched_=true;
                if(r.id==Contract::InputLocks)readbackDeadline_=now+2000;
                else if(r.id==Contract::InputRename||r.id==Contract::ChannelAttributeSet)readbackDeadline_=now+5000;
                else if(r.id==Contract::NetworkScan)readbackDeadline_=now+15000;
                else if(r.id==Contract::WifiConnect)readbackDeadline_=now+25000;
                else if(r.id==Contract::WiredDhcp||r.id==Contract::WiredStatic||r.id==Contract::WirelessMode)readbackDeadline_=now+15000;
                else if(r.id==Contract::Bluetooth){discoveryUntil_=now+qualification_.bluetoothDiscoveryMs;readbackDeadline_=discoveryUntil_+5000;}
                else if(r.id==Contract::BluetoothSelect)readbackDeadline_=now+15000;
                else if(resetWorkflowContract(r.id))readbackDeadline_=now+5000;
                else if(tuningWorkflowContract(r.id)){scanGraceUntil_=now+qualification_.tuningGraceMs;readbackDeadline_=now+qualification_.tuningTimeoutMs;}
                else readbackDeadline_=now+8000;
            }
            return;
        }

        // Settlement & cleanup phase.
        const uint64_t now=settingsMonotonicMs();
        if(actionPending_){
            typename Transport::Observation ev;
            while(rpc_.pollAction(actionTag_,ev)){
                rpc_.releaseAction();actionPending_=false;
                if(ev.error){
                    {std::lock_guard<std::mutex> l(mutex_);setterStatus_=ev.code?ev.code:-1;}
                    finish(Result::Failed);return;
                }
                if(!cleanupSent_&&!tuningCleanupActive_&&!pairChoiceSent_)workflowActionDone_=true;
                break;
            }
        }

        if(r.id==Contract::InputLocks){
            Snapshot fresh;
            if(!rpc_.read(Contract::InputLocks,fresh))return;
            const bool wantLocked=rollbackSent?!r.enabled:r.enabled;
            const bool isLocked=std::find(fresh.lockedSources.begin(),fresh.lockedSources.end(),r.target)!=fresh.lockedSources.end();
            if(isLocked==wantLocked){
                if(!cancel||rollbackSent){
                    if(owner(epoch)){
                        {std::lock_guard<std::mutex> l(mutex_);verified_=fresh;verified_.available=true;hasVerified_=!cancel;}
                        finish(cancel?Result::Cancelled:Result::Succeeded);
                    }
                    return;
                }
                // Rollback once on cancel after mutation.
                Request rb=r;rb.enabled=!r.enabled;
                fresh.available=true;fresh.qualified=true;fresh.revision=rb.revision;fresh.expires=now+1000;
                typename Transport::Tag tag;tag.generation=rb.generation;tag.sequence=rb.sequence;tag.stage=0;
                bool admitted=false;
                const auto admit=[&](){
                    unsigned currentSource=0;
                    if(!rpc_.ownership(currentSource)||currentSource!=source||!rpc_.policy())return false;
                    std::lock_guard<std::mutex> l(mutex_);
                    if(!pending_||terminal_||inFlight_||!owned_||epoch_!=epoch||lease_<=settingsMonotonicMs()||rollbackSent_)return false;
                    admitted=true;inFlight_=true;rollbackSent_=true;return true;
                };
                bool sent=false;
                try {sent=rpc_.execute(rb,fresh,now,0,tag,admit);}
                catch(...) {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;throw;}
                {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;readbackDeadline_=settingsMonotonicMs()+2000;}
                if(!sent&&!admitted)finish(Result::Failed);
                return;
            }
            if(now>=readbackDeadline_)finish(Result::Failed);
            return;
        }

        if(r.id==Contract::NetworkScan){
            Snapshot fresh;
            if(!rpc_.read(Contract::NetworkScan,fresh))return;
            if((cancel||now>=readbackDeadline_)&&!cleanupSent_){
                std::vector<Step> stopSteps;
                if(scanCancellationRecipe(Contract::NetworkScan,1,stopSteps)&&!stopSteps.empty()){
                    typename Transport::Tag tag;tag.generation=r.generation;tag.sequence=r.sequence;tag.stage=1;
                    int status=0;
                    const auto admit=[&](){
                        unsigned currentSource=0;
                        if(!rpc_.ownership(currentSource)||currentSource!=source||!rpc_.policy())return false;
                        std::lock_guard<std::mutex> l(mutex_);
                        if(!pending_||terminal_||inFlight_||!owned_||epoch_!=epoch||lease_<=settingsMonotonicMs())return false;
                        inFlight_=true;return true;
                    };
                    bool sent=false;
                    try {sent=rpc_.executeAuxiliaryStep(stopSteps[0],tag,admit,&status);}
                    catch(...) {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;throw;}
                    {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;setterStatus_=status;}
                    cleanupSent_=true;readbackDeadline_=settingsMonotonicMs()+3000;
                    if(!sent)finish(Result::Failed);
                    return;
                }
            }
            if(cleanupSent_){
                if(fresh.value!=1){finish(cancel?Result::Cancelled:Result::Failed);return;}
                if(now>=readbackDeadline_)finish(Result::Failed);
                return;
            }
            if(fresh.value!=1){
                std::vector<AccessPoint> aps;
                if(!rpc_.readAccessPoints(aps)){finish(Result::Failed);return;}
                if(owner(epoch)){
                    {std::lock_guard<std::mutex> l(mutex_);completion_.networks=aps;}
                    finish(Result::Succeeded);
                }
                return;
            }
            return;
        }

        if(r.id==Contract::WiredDhcp||r.id==Contract::WiredStatic||r.id==Contract::WirelessMode||r.id==Contract::WifiConnect){
            if(workflowActionDone_&&!actionPending_){
                int netMode=-1,ipCfg=-1,link=-1;std::string ip,ssid;
                if(rpc_.readNetworkState(netMode,ipCfg,link,ip,ssid)){
                    bool ok=false,failed=false;
                    if(r.id==Contract::WirelessMode)ok=(netMode==2);
                    else if(r.id==Contract::WiredDhcp)ok=(netMode==1&&ipCfg==0);
                    else if(r.id==Contract::WiredStatic)ok=(ipCfg==1&&ip==r.network.address);
                    else if(r.id==Contract::WifiConnect){
                        if(link==0||link==10||link==11)ok=(ssid.empty()||ssid==r.network.ssid);
                        else if(link==3||link==6||link==9)failed=true;
                    }
                    if(failed){finish(Result::Failed);return;}
                    if(ok&&owner(epoch)){finish(cancel?Result::Cancelled:Result::Succeeded);return;}
                }
            }
            if(now>=readbackDeadline_){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                finish(Result::Failed);
            }
            return;
        }

        if(r.id==Contract::BluetoothEnable||r.id==Contract::BluetoothDisable){
            if(workflowActionDone_&&!actionPending_){
                Snapshot fresh;
                if(rpc_.read(Contract::Bluetooth,fresh)){
                    const int desired=r.id==Contract::BluetoothEnable?0:1;
                    if(fresh.value==desired&&owner(epoch)){
                        {std::lock_guard<std::mutex> l(mutex_);verified_=fresh;verified_.available=true;hasVerified_=!cancel;}
                        finish(cancel?Result::Cancelled:Result::Succeeded);return;
                    }
                }
            }
            if(now>=readbackDeadline_){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                finish(Result::Failed);
            }
            return;
        }

        if(r.id==Contract::Bluetooth){
            if(!cleanupSent_){
                if(workflowActionDone_&&!actionPending_&&(cancel||now>=discoveryUntil_)){
                    std::vector<Step> stopSteps;
                    if(operationCleanupRecipe(Contract::Bluetooth,cancel,stopSteps)&&!stopSteps.empty()){
                        typename Transport::Tag tag;tag.generation=r.generation;tag.sequence=r.sequence;tag.stage=1;
                        const auto admit=[&](){
                            unsigned currentSource=0;
                            if(!rpc_.ownership(currentSource)||currentSource!=source||!rpc_.policy())return false;
                            std::lock_guard<std::mutex> l(mutex_);
                            if(!pending_||terminal_||inFlight_||!owned_||epoch_!=epoch||lease_<=settingsMonotonicMs())return false;
                            inFlight_=true;return true;
                        };
                        bool sent=false;
                        try {sent=rpc_.executeAuxiliaryStep(stopSteps[0],tag,admit);}
                        catch(...) {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;throw;}
                        {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;}
                        cleanupSent_=true;
                        if(sent){actionPending_=true;actionTag_=tag;readbackDeadline_=settingsMonotonicMs()+3000;}
                        else finish(Result::Failed);
                    }
                    return;
                }
                if(now>=readbackDeadline_){
                    if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                    finish(Result::Failed);
                }
                return;
            }
            if(!actionPending_){
                Snapshot fresh;
                if(rpc_.read(Contract::Bluetooth,fresh)&&owner(epoch)){
                    {std::lock_guard<std::mutex> l(mutex_);verified_=fresh;verified_.available=true;hasVerified_=!cancel;}
                }
                finish(cancel?Result::Cancelled:Result::Succeeded);return;
            }
            if(now>=readbackDeadline_){
                rpc_.releaseAction();actionPending_=false;finish(Result::Failed);
            }
            return;
        }

        if(r.id==Contract::BluetoothSelect){
            bool sendPairChoice=false,acceptPair=false;
            {std::lock_guard<std::mutex> l(mutex_);if(pairChoicePending_&&!pairChoiceSent_){sendPairChoice=true;acceptPair=pairChoiceAccept_;}}
            if(sendPairChoice){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                std::vector<Step> pairSteps;
                if(bluetoothPairChoiceRecipe(acceptPair,pairSteps)&&!pairSteps.empty()){
                    typename Transport::Tag tag;tag.generation=r.generation;tag.sequence=r.sequence;tag.stage=2;
                    const auto admit=[&](){
                        unsigned currentSource=0;
                        if(!rpc_.ownership(currentSource)||currentSource!=source||!rpc_.policy())return false;
                        std::lock_guard<std::mutex> l(mutex_);
                        if(!pending_||terminal_||inFlight_||!owned_||epoch_!=epoch||lease_<=settingsMonotonicMs())return false;
                        inFlight_=true;return true;
                    };
                    bool sent=false;
                    try {sent=rpc_.executeAuxiliaryStep(pairSteps[0],tag,admit);}
                    catch(...) {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;throw;}
                    {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;pairChoicePending_=false;pairChoiceSent_=true;pairRejected_=!acceptPair;pairChallenge_=0;pairCode_.clear();}
                    if(sent){actionPending_=true;actionTag_=tag;readbackDeadline_=settingsMonotonicMs()+8000;}
                    else finish(Result::Failed);
                }
                return;
            }
            // Observe 6-digit pairing passkey challenge while BluetoothSelect is running.
            bool needChallenge=false;
            {std::lock_guard<std::mutex> l(mutex_);needChallenge=!pairChoiceSent_&&!pairChallenge_;}
            if(needChallenge){
                std::string code;
                if(rpc_.readBluetoothPasskey(code)){
                    {std::lock_guard<std::mutex> l(mutex_);pairChallenge_=++pairChallengeSeq_;pairCode_=code;}
                    refresh(Contract::BluetoothSelect);
                }
            }
            if(workflowActionDone_&&!actionPending_){
                if(pairRejected_){finish(Result::Cancelled);return;}
                Snapshot fresh;
                if(rpc_.read(Contract::Bluetooth,fresh)){
                    const auto* dev=bluetoothTarget(fresh,r.target);
                    bool ok=false;
                    if(r.expectedState==2)ok=(!dev||dev->state!=2);
                    else if(r.expectedState==1)ok=(dev&&dev->state==2);
                    else if(r.expectedState==0)ok=(dev&&(dev->state==1||dev->state==2));
                    if(ok&&owner(epoch)){
                        {std::lock_guard<std::mutex> l(mutex_);verified_=fresh;verified_.available=true;hasVerified_=!cancel;}
                        finish(cancel?Result::Cancelled:Result::Succeeded);return;
                    }
                }
            }
            if(now>=readbackDeadline_){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                finish(Result::Failed);
            }
            return;
        }

        if(r.id==Contract::BluetoothDelete){
            if(workflowActionDone_&&!actionPending_){
                Snapshot fresh;
                if(rpc_.read(Contract::Bluetooth,fresh)){
                    const auto* dev=bluetoothTarget(fresh,r.target);
                    if((!dev||dev->state==0)&&owner(epoch)){
                        {std::lock_guard<std::mutex> l(mutex_);verified_=fresh;verified_.available=true;hasVerified_=!cancel;}
                        finish(cancel?Result::Cancelled:Result::Succeeded);return;
                    }
                }
            }
            if(now>=readbackDeadline_){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                finish(Result::Failed);
            }
            return;
        }

        if(r.id==Contract::InputRename){
            if(workflowActionDone_&&!actionPending_){
                Snapshot fresh;
                if(rpc_.read(Contract::InputRename,fresh)){
                    bool matched=false;
                    for(const auto& src:fresh.inputSources)if(src.id==r.target&&src.label==r.text){matched=true;break;}
                    if(matched&&owner(epoch)){
                        {std::lock_guard<std::mutex> l(mutex_);verified_=fresh;verified_.available=true;hasVerified_=!cancel;}
                        finish(cancel?Result::Cancelled:Result::Succeeded);return;
                    }
                }
            }
            if(now>=readbackDeadline_){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                finish(Result::Failed);
            }
            return;
        }

        if(r.id==Contract::ChannelAttributeSet){
            if(workflowActionDone_&&!actionPending_){
                Snapshot fresh;
                if(rpc_.read(Contract::ChannelEdit,fresh)){
                    const auto* ch=channelTarget(fresh,r.target);
                    bool ok=false;
                    if(ch){
                        if(r.attribute==ChannelAttribute::Lock)ok=(ch->locked==r.enabled);
                        else if(r.attribute==ChannelAttribute::Skip)ok=(ch->skipped==r.enabled);
                        else if(r.attribute==ChannelAttribute::Favourite)ok=(ch->favourite==r.enabled);
                    }
                    if(ok&&owner(epoch)){
                        {std::lock_guard<std::mutex> l(mutex_);verified_=fresh;verified_.available=true;hasVerified_=!cancel;}
                        finish(cancel?Result::Cancelled:Result::Succeeded);return;
                    }
                }
            }
            if(now>=readbackDeadline_){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                finish(Result::Failed);
            }
            return;
        }

        if(resetWorkflowContract(r.id)){
            if(workflowActionDone_&&!actionPending_){
                finish(cancel?Result::Cancelled:Result::Succeeded);return;
            }
            if(now>=readbackDeadline_){
                if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                finish(Result::Failed);
            }
            return;
        }

        if(tuningWorkflowContract(r.id)){
            if(!tuningCleanupActive_){
                if(!workflowActionDone_||actionPending_){
                    if(now>=stageDeadline_){
                        if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                        finish(Result::Failed);
                    }
                    return;
                }
                int running=-1,pct=-1;
                if(rpc_.readTuningProgress(running,pct)){
                    if(pct>=0&&pct<=100){
                        std::lock_guard<std::mutex> l(mutex_);
                        if(pct!=progress_){progress_=pct;progressDirty_=true;}
                    }
                    if(running==1)scanSawRunning_=true;
                }
                const bool timedOut=now>=readbackDeadline_;
                const bool finishedNaturally=(running==0)&&(scanSawRunning_||now>=scanGraceUntil_);
                if(cancel||timedOut||finishedNaturally){
                    scanTimedOut_=timedOut&&!cancel&&!finishedNaturally;
                    if(!operationCleanupRecipe(r.id,cancel||scanTimedOut_,cleanupSteps_)||cleanupSteps_.empty()){
                        finish(Result::Failed);return;
                    }
                    tuningCleanupActive_=true;cleanupIndex_=0;cleanupDeadline_=now+15000;
                }else{
                    return;
                }
            }
            // Run explicit tuning cleanup sequence step-by-step.
            if(actionPending_){
                if(now>=cleanupDeadline_){
                    rpc_.releaseAction();actionPending_=false;
                    finish(Result::Failed);
                }
                return;
            }
            while(cleanupIndex_<cleanupSteps_.size()){
                const Step& cs=cleanupSteps_[cleanupIndex_];
                if(cs.type==StepType::AwaitScanStopped){
                    int running=-1,pct=-1;
                    if(rpc_.readTuningProgress(running,pct)&&running==0){++cleanupIndex_;continue;}
                    if(now>=cleanupDeadline_)finish(Result::Failed);
                    return;
                }
                if(cs.type==StepType::AwaitScanFinished){
                    // Action callback for channel.search.finish already settled (!actionPending_).
                    ++cleanupIndex_;continue;
                }
                typename Transport::Tag tag;tag.generation=r.generation;tag.sequence=r.sequence;tag.stage=100+unsigned(cleanupIndex_);
                int status=0;
                const auto admit=[&](){
                    unsigned currentSource=0;
                    if(!rpc_.ownership(currentSource)||currentSource!=source||!rpc_.policy())return false;
                    std::lock_guard<std::mutex> l(mutex_);
                    if(!pending_||terminal_||inFlight_||!owned_||epoch_!=epoch||lease_<=settingsMonotonicMs())return false;
                    inFlight_=true;return true;
                };
                bool sent=false;
                try {sent=rpc_.executeAuxiliaryStep(cs,tag,admit,&status);}
                catch(...) {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;throw;}
                {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;setterStatus_=status;}
                if(!sent){finish(Result::Failed);return;}
                ++cleanupIndex_;
                if(cs.type==StepType::Action){
                    actionPending_=true;actionTag_=tag;cleanupDeadline_=settingsMonotonicMs()+10000;
                    return;
                }
            }
            finish(cancel?Result::Cancelled:(scanTimedOut_?Result::Failed:Result::Succeeded));
            return;
        }
    }
    void operation(){
        Request r;Snapshot prior;bool cancel,mutated,rollbackSent;uint64_t epoch,expires;unsigned source;
        {std::lock_guard<std::mutex> l(mutex_);if(!pending_||terminal_)return;r=request_;prior=before_;cancel=cancel_;mutated=mutated_;rollbackSent=rollbackSent_;epoch=operationEpoch_;expires=capabilityExpires_;source=operationSource_;}
        const auto* desc=descriptor(r.id);
        if(desc&&desc->kind==Kind::Workflow){workflowOperation(r,prior,cancel,mutated,rollbackSent,epoch,expires,source);return;}
        if(cancel&&!mutated){finish(Result::Cancelled);return;}
        if(!owner(epoch)){if(!mutated)finish(Result::Rejected);return;} // forced loss after write quarantines
        unsigned observedSource=0;Snapshot fresh;
        if(!rpc_.ownership(observedSource)||observedSource!=source||!rpc_.policy()||!rpc_.read(r.id,fresh)){
            if(!mutated)finish(Result::Rejected);
            return;
        }
        if(!owner(epoch))return;
        if(mutated){
            // This is observed state, not proof of causation. Qualification must
            // establish readback ordering and absence of later setter effects.
            if(actionPending_){
                typename Transport::Observation ev;
                while(rpc_.pollAction(actionTag_,ev)){
                    rpc_.releaseAction();actionPending_=false;
                    if(ev.error){
                        {std::lock_guard<std::mutex> l(mutex_);setterStatus_=ev.code?ev.code:-1;}
                        finish(Result::Failed);return;
                    }
                    break;
                }
            }
            const int desired=rollbackSent?prior.value:r.value;
            // Stock bar for admitted Picture/Sound scalars: a getter after the setter
            // or action must return the requested value within the bounded readback window.
            if(fresh.value!=desired){
                if(writableContract(r.id)&&settingsMonotonicMs()>=readbackDeadline_){
                    if(actionPending_){rpc_.releaseAction();actionPending_=false;}
                    finish(Result::Failed);
                }
                return;
            }
            if(actionPending_){rpc_.releaseAction();actionPending_=false;}
            if(!cancel||rollbackSent){
                unsigned finalSource=0;
                if(owner(epoch)&&rpc_.ownership(finalSource)&&finalSource==source&&rpc_.policy()){
                    {std::lock_guard<std::mutex> l(mutex_);verified_=fresh;verified_.available=true;hasVerified_=!cancel;}
                    finish(cancel?Result::Cancelled:Result::Succeeded);
                }
                return;
            }
            // Do not mistake an old baseline sample for cancellation while an
            // apply may still be in flight. Observe apply first, send exactly
            // one restore, then separately observe restoration.
            r.value=prior.value;
        }else {
            if(actionPending_){rpc_.releaseAction();actionPending_=false;}
            if(expires<=settingsMonotonicMs()||fresh.value!=prior.value||fresh.minimum!=prior.minimum||fresh.maximum!=prior.maximum||fresh.choices!=prior.choices){finish(Result::Rejected);return;}
            if(r.value==prior.value){finish(Result::Succeeded);return;}
        }
        fresh.available=true;fresh.qualified=true;fresh.revision=r.revision;fresh.expires=settingsMonotonicMs()+1000;
        std::vector<Step> plan;
        if(!validateRequest(r,fresh,settingsMonotonicMs())||!recipe(r,plan,&fresh)||plan.size()!=1){if(!mutated)finish(Result::Rejected);return;}
        const bool isAction=plan[0].type==StepType::Action;
        {std::lock_guard<std::mutex> l(mutex_);if(!owned_||epoch_!=epoch||lease_<=settingsMonotonicMs())return;if(cancel_&&!mutated)return;}
        unsigned finalSource=0;
        if(!rpc_.ownership(finalSource)||finalSource!=source||!rpc_.policy()||!owner(epoch)){if(!mutated)finish(Result::Rejected);return;}
        typename Transport::Tag tag;tag.generation=r.generation;tag.sequence=r.sequence;tag.stage=0;
        bool admitted=false;
        const auto admit=[&](){
            // Transport holds its RPC gate and has acquired the access object.
            // Never hold the UI state mutex while consulting vendor state.
            unsigned currentSource=0;
            if(!rpc_.ownership(currentSource)||currentSource!=source||!rpc_.policy())return false;
            std::lock_guard<std::mutex> l(mutex_);const uint64_t now=settingsMonotonicMs();
            if(!pending_||terminal_||inFlight_||!owned_||epoch_!=epoch||operationEpoch_!=epoch||lease_<=now||
               request_.generation!=r.generation||request_.sequence!=r.sequence||request_.id!=r.id||request_.revision!=r.revision||
               mutated_!=mutated||(!mutated&&(cancel_||capabilityExpires_<=now))||
               (mutated&&(!cancel_||rollbackSent_)))return false;
            // This reservation is the mutation boundary. Revocation can return
            // immediately, but cannot acknowledge quiescence after this point.
            admitted=true;inFlight_=true;mutated_=true;
            if(mutated)rollbackSent_=true;
            return true;
        };
        bool sent=false;int status=0;
        try {sent=rpc_.execute(r,fresh,settingsMonotonicMs(),0,tag,admit,&status);}
        catch(...) {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;throw;}
        if(sent&&isAction){actionPending_=true;actionTag_=tag;}
        {std::lock_guard<std::mutex> l(mutex_);inFlight_=false;setterStatus_=status;readbackDeadline_=settingsMonotonicMs()+(isAction?2500:1500);}
        // An exception stays uncertain (worker stops, close keeps refusing).
        // A returned non-zero numeric setter status on an admitted scalar is the
        // stock failure bar: settled Failed, previous value is shown again.
        if(!sent&&admitted&&status!=0&&writableContract(r.id))finish(Result::Failed);
        else if(!sent&&!admitted&&!mutated)finish(Result::Rejected);
    }
    void run(){
        try {
            if(!rpc_.initializeWorker())return;
            {std::lock_guard<std::mutex> l(mutex_);ready_=true;}
            for(;;){
                int readId=-1;
                {std::unique_lock<std::mutex> l(mutex_);
                 auto hasWanted=[&]{for(const auto& c:cache_)if(c.wanted)return true;return false;};
                 if(!stop_&&!hasWanted())wake_.wait_for(l,std::chrono::milliseconds(20));
                 if(stop_)return;
                 for(unsigned i=0;i<cache_.size();++i)if(cache_[i].wanted){readId=int(i);cache_[i].wanted=false;break;}}
                operation();if(readId>=0)refresh(Contract(readId));
            }
        } catch(...) {
            // No exception content, request data, PIN or password is logged.
            // Uncertain accepted work stays pending and close continues refusing.
            std::lock_guard<std::mutex> l(mutex_);pendingSecret_.clear();ready_=false;readDone_.notify_all();
        }
    }
public:
    NativeSettingsAdapter(Transport& rpc,RpcQualification q=RpcQualification()):rpc_(rpc),qualification_(q){if(q.serializedWorkerReads)worker_=std::thread(&NativeSettingsAdapter::run,this);}
    ~NativeSettingsAdapter(){
        // Owner must obtain successful UI close before destruction. This join is
        // not cancellation/recovery and is never used from render polling.
        {std::lock_guard<std::mutex> l(mutex_);stop_=true;pendingSecret_.clear();}wake_.notify_one();readDone_.notify_all();if(worker_.joinable())worker_.join();
    }
    NativeSettingsAdapter(const NativeSettingsAdapter&)=delete;NativeSettingsAdapter& operator=(const NativeSettingsAdapter&)=delete;
    bool enabled()const{return qualification_.serializedWorkerReads;}
    // UI-thread capability snapshot; worker never reads Session/Application/UI.
    // A loss increments the local epoch; an old request cannot regain authority.
    // False means admitted/uncertain mutation is NOT quiescent. Ignoring the
    // result means only revocation was requested, never settlement. True on
    // revocation acknowledges no outstanding mutation and blocks new admission
    // until a newer epoch is explicitly granted. This never waits on RPC.
    bool ownership(bool owned,uint64_t epoch){
        std::lock_guard<std::mutex> l(mutex_);
        if(!owned||epoch!=epoch_){for(auto& c:cache_){c.snapshot=Snapshot();c.wanted=false;}pendingSecret_.clear();}
        // A revoked epoch may never be resurrected, even by a caller mistake.
        if(owned&&(epoch<epoch_||(!owned_&&epoch<=epoch_)))owned=false;
        owned_=owned;if(epoch>epoch_)epoch_=epoch;lease_=owned?settingsMonotonicMs()+500:0;
        if(qualification_.eagerCapabilityDiscovery&&owned_&&epoch_!=sweepEpoch_){
            sweepEpoch_=epoch_;
            for(const auto& d:descriptors())if(!internalContract(d.id))cache_[unsigned(d.id)].wanted=true;
        }
        wake_.notify_one();if(!owned_)readDone_.notify_all();return !inFlight_&&!mutated_;
    }
    bool read(Contract id,Snapshot& out){
        out=Snapshot();unsigned i=unsigned(id);if(i>=cache_.size())return false;
        std::lock_guard<std::mutex> l(mutex_);if(!ready_||!owned_||lease_<=settingsMonotonicMs())return false;
        Cache& c=cache_[i];if(c.snapshot.expires<=settingsMonotonicMs()+4500){c.wanted=true;wake_.notify_one();}
        if(c.snapshot.expires<=settingsMonotonicMs())return false;
        out=c.snapshot;return out.available;
    }
    // Bounded wait for a fresh snapshot on direct Volume/Mute hotkeys when away
    // from TV settings (cache expired). Worker still owns all RPC calls.
    bool waitFresh(Contract id,uint64_t timeoutMs){
        unsigned i=unsigned(id);if(i>=cache_.size())return false;
        std::unique_lock<std::mutex> l(mutex_);
        const uint64_t now=settingsMonotonicMs();
        if(!ready_||!owned_||lease_<=now)return false;
        Cache& c=cache_[i];
        if(c.snapshot.expires>now+4250){
            if(c.snapshot.expires<=now+4500){c.wanted=true;wake_.notify_one();}
            return c.snapshot.available;
        }
        if(c.snapshot.unsupported&&c.snapshot.expires>now)return false;
        const uint64_t seq=c.refreshSeq;
        c.wanted=true;
        wake_.notify_one();
        const uint64_t bounded=std::min<uint64_t>(timeoutMs,lease_>now?lease_-now:0);
        if(bounded)readDone_.wait_for(l,std::chrono::milliseconds(bounded),[&]{return stop_||!ready_||!owned_||c.refreshSeq!=seq;});
        const uint64_t after=settingsMonotonicMs();
        return ready_&&owned_&&lease_>after&&c.snapshot.expires>after&&c.snapshot.available;
    }
    bool submit(const Request& r,bool physical){
        const auto* desc=descriptor(r.id);
        if(!physical||!desc||!writableContract(r.id)||r.target.size()>160)return false;
        const bool allowWifiSecret=(r.id==Contract::WifiConnect&&qualification_.networkWorkflows);
        if(!allowWifiSecret&&r.secretSize)return false;
        const bool allowNetwork=(r.id==Contract::WifiConnect||r.id==Contract::WiredStatic);
        if(!allowNetwork&&(!r.network.ssid.empty()||!r.network.bssid.empty()||!r.network.address.empty()||!r.network.mask.empty()||!r.network.gateway.empty()||!r.network.dns1.empty()||!r.network.dns2.empty()))return false;
        const bool allowText=(r.id==Contract::InputRename&&qualification_.inputRenameWorkflows);
        if(!allowText&&!r.text.empty())return false;
        if(allowText&&r.text.size()>18)return false;
        std::lock_guard<std::mutex> l(mutex_);const uint64_t now=settingsMonotonicMs();
        if(!ready_||!owned_||lease_<=now||pending_||r.generation<lastGeneration_||(r.generation==lastGeneration_&&r.sequence<=lastSequence_))return false;
        Cache& c=cache_[unsigned(r.id)];std::vector<Step> steps;
        if(c.epoch!=epoch_||!validateRequest(r,c.snapshot,now)||!recipe(r,steps,&c.snapshot))return false;
        clearWorkflowTransientLocked();
        request_=Request();request_.id=r.id;request_.generation=r.generation;request_.sequence=r.sequence;request_.revision=r.revision;request_.value=r.value;
        if(desc->kind==Kind::Workflow){
            request_.target=r.target;request_.enabled=r.enabled;request_.expectedState=r.expectedState;request_.attribute=r.attribute;request_.tunerProfile=r.tunerProfile;
            if(allowText)request_.text=r.text;
            if(allowNetwork)request_.network=r.network;
            if(allowWifiSecret&&r.secretSize){
                if(!r.secret||r.secretSize>63){pendingSecret_.clear();return false;}
                for(size_t i=0;i<r.secretSize;++i)if(!pendingSecret_.append(r.secret[i])){pendingSecret_.clear();return false;}
            }
        }
        before_=c.snapshot;operationEpoch_=epoch_;operationSource_=c.source;capabilityExpires_=now+250;
        lastGeneration_=r.generation;lastSequence_=r.sequence;pending_=true;terminal_=cancel_=mutated_=rollbackSent_=hasVerified_=false;setterStatus_=0;completion_=Completion();wake_.notify_one();return true;
    }
    bool poll(uint64_t generation,uint64_t sequence,Completion& out){
        std::lock_guard<std::mutex> l(mutex_);
        if(!pending_||generation!=request_.generation||sequence!=request_.sequence)return false;
        if(!terminal_){
            if(progressDirty_&&progress_>=0&&progress_<=100){
                out=Completion();out.generation=generation;out.sequence=sequence;out.result=Result::Pending;out.progress=progress_;
                progressDirty_=false;return true;
            }
            return false;
        }
        out=completion_;pending_=false;
        const Contract cacheId=(request_.id==Contract::BluetoothEnable||request_.id==Contract::BluetoothDisable||request_.id==Contract::BluetoothSelect||request_.id==Contract::BluetoothDelete)?Contract::Bluetooth:(request_.id==Contract::ChannelAttributeSet?Contract::ChannelEdit:request_.id);
        Cache& c=cache_[unsigned(cacheId)];
        // Keep the verified post-setter getter result so the UI shows the read
        // value at once; any other terminal result forces a fresh read.
        if(completion_.result==Result::Succeeded&&hasVerified_&&owned_&&c.epoch==epoch_&&revision_!=UINT64_MAX){
            Snapshot v=verified_;v.revision=++revision_;v.expires=settingsMonotonicMs()+5000;
            const auto* d=descriptor(cacheId);
            v.qualified=writableContract(cacheId)&&c.policy&&(d&&d->kind==Kind::Scalar?scalarDomain(cacheId,v,v.value):true);c.snapshot=v;
        }else c.snapshot=Snapshot();
        if(cacheId==Contract::Bluetooth){
            const bool keep=c.snapshot.available;
            for(Contract sub:{Contract::BluetoothEnable,Contract::BluetoothDisable,Contract::BluetoothSelect,Contract::BluetoothDelete}){
                Cache& dst=cache_[unsigned(sub)];
                if(keep&&revision_!=UINT64_MAX){
                    Snapshot sv=c.snapshot;sv.revision=++revision_;sv.qualified=writableContract(sub)&&c.policy;
                    dst.snapshot=sv;dst.epoch=c.epoch;dst.source=c.source;dst.policy=c.policy;
                }else dst.snapshot=Snapshot();
            }
            if(!keep){c.wanted=true;wake_.notify_one();}
        }else if(cacheId==Contract::ChannelEdit){
            const bool keep=c.snapshot.available;
            Cache& dst=cache_[unsigned(Contract::ChannelAttributeSet)];
            if(keep&&revision_!=UINT64_MAX){
                Snapshot sv=c.snapshot;sv.revision=++revision_;sv.qualified=writableContract(Contract::ChannelAttributeSet)&&c.policy;
                dst.snapshot=sv;dst.epoch=c.epoch;dst.source=c.source;dst.policy=c.policy;
            }else dst.snapshot=Snapshot();
            if(!keep){c.wanted=true;wake_.notify_one();}
        }else if(cacheId!=request_.id)cache_[unsigned(request_.id)].snapshot=Snapshot();
        if(completion_.result==Result::Succeeded&&resetWorkflowContract(request_.id)){
            const Category cat=(request_.id==Contract::ResetSound||request_.id==Contract::ResetEqualizer)?Category::Sound:Category::Picture;
            for(const auto& d:descriptors())if(d.category==cat){cache_[unsigned(d.id)].snapshot=Snapshot();cache_[unsigned(d.id)].wanted=true;}
            wake_.notify_one();
        }
        hasVerified_=false;clearWorkflowTransientLocked();return true;
    }
    bool cancel(uint64_t generation,uint64_t sequence){
        std::lock_guard<std::mutex> l(mutex_);
        if(!pending_)return generation==lastGeneration_&&sequence==lastSequence_&&completion_.settled&&completion_.result!=Result::Succeeded;
        if(generation!=request_.generation||sequence!=request_.sequence)return false;
        if(terminal_){
            if(completion_.result==Result::Succeeded)return false; // poll the truthful applied result
            pending_=false;cache_[unsigned(request_.id)].snapshot=Snapshot();clearWorkflowTransientLocked();return completion_.settled;
        }
        cancel_=true;pendingSecret_.clear();wake_.notify_one();return false;
    }
    // No grant can be issued while PIN verification is unqualified; revocation
    // is synchronously idempotent.
    void revoke(uint64_t){}
    bool pairChoice(uint64_t generation,uint64_t sequence,uint64_t challenge,bool accept){
        std::lock_guard<std::mutex> l(mutex_);
        if(!pending_||terminal_||request_.id!=Contract::BluetoothSelect||
           request_.generation!=generation||request_.sequence!=sequence||
           !pairChallenge_||pairChallenge_!=challenge||pairChoicePending_||pairChoiceSent_)return false;
        pairChoicePending_=true;pairChoiceAccept_=accept;
        wake_.notify_one();return true;
    }
    // Physical confirmation is scoped to this UI callback, never a worker read.
    // Receives the requested contract so a key gate can be scoped to admitted rows.
    typedef bool (*PhysicalCheck)(void*,Contract);
private:
    PhysicalCheck physical_=nullptr;void* physicalContext_=nullptr;
public:
    Adapter callbacks(PhysicalCheck physical,void* context){
        physical_=physical;physicalContext_=context;Adapter a;a.context=this;
        a.read=[](void* p,Contract id,Snapshot& s){try{return static_cast<NativeSettingsAdapter*>(p)->read(id,s);}catch(...){return false;}};
        a.submit=[](void* p,const Request& r){auto& self=*static_cast<NativeSettingsAdapter*>(p);try{return self.submit(r,self.physical_&&self.physical_(self.physicalContext_,r.id));}catch(...){return false;}};
        a.poll=[](void* p,uint64_t g,uint64_t s,Completion& c){return static_cast<NativeSettingsAdapter*>(p)->poll(g,s,c);};
        a.cancel=[](void* p,uint64_t g,uint64_t s){return static_cast<NativeSettingsAdapter*>(p)->cancel(g,s);};
        a.revoke=[](void* p,uint64_t token){static_cast<NativeSettingsAdapter*>(p)->revoke(token);};
        a.pairChoice=[](void* p,uint64_t g,uint64_t s,uint64_t c,bool accept){return static_cast<NativeSettingsAdapter*>(p)->pairChoice(g,s,c,accept);};return a;
    }
};
}
