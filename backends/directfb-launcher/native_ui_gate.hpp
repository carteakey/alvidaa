// SPDX-License-Identifier: MIT
#pragma once
#include "model.h"
#include <cstdint>
// A broker may interpret the UI but cannot invent an app-selection gesture.
// The native owned key route grants one short-lived token for an OK press.
class NativeUiGate {
    unsigned generation_=0,held_=0;
    uint64_t sequence_=0,select_=0,issued_=0;
public:
    uint64_t observe(unsigned generation,int key,int down,uint64_t now,bool select_on_release=false) {
        if(generation!=generation_){generation_=generation;held_=0;select_=0;}
        if(key<0||key>=LAUNCH_KEY_COUNT||(down!=0&&down!=1)||sequence_==UINT64_MAX)return 0;
        unsigned bit=1u<<unsigned(key);
        if(down){if(held_&bit)return 0;held_|=bit;}else{if(!(held_&bit))return 0;held_&=~bit;}
        ++sequence_;
        if(down){select_=key==LAUNCH_SELECT?sequence_:0;issued_=now;}
        // A short OK on a favorite activates on release. Reuse its original
        // press token, with the original expiry and normal replay protection.
        if(select_on_release&&!down&&key==LAUNCH_SELECT)return select_;
        return sequence_;
    }
    uint64_t observe_hotkey(unsigned generation,uint64_t now) {
        if(generation!=generation_){generation_=generation;held_=0;select_=0;}
        if(sequence_==UINT64_MAX)return 0;
        ++sequence_;select_=sequence_;issued_=now;
        return sequence_;
    }
    // Called only for a saved boot-app countdown from the owned native shell.
    uint64_t authorize_boot_app(unsigned generation,uint64_t now,bool owned) {
        if(!owned)return 0;
        return observe_hotkey(generation,now);
    }
    bool select(unsigned generation,uint64_t sequence,uint64_t now,bool owned) {
        bool ok=owned&&generation==generation_&&sequence&&sequence==select_&&now>=issued_&&now-issued_<=1500;
        select_=0;return ok;
    }
    void invalidate(){held_=0;select_=0;}
};
