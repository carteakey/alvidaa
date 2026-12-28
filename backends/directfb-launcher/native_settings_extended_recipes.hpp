// SPDX-License-Identifier: MIT
// Included after native_settings_contracts.hpp defines the fixed request vocabulary.
#pragma once
#include "native_settings_contracts.hpp"
namespace native_settings {
inline bool sourceToken(const std::string& token){if(token.empty()||token.size()>80)return false;for(char c:token)if(!((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;return true;}
inline bool boundedIdentity(const std::string& id){if(id.empty()||id.size()>160)return false;for(unsigned char c:id)if(c<32||c==127)return false;return true;}
inline const BluetoothDevice* bluetoothTarget(const Snapshot& s,const std::string& address){const BluetoothDevice* found=nullptr;if(s.bluetoothDevices.size()>128)return nullptr;for(const auto& d:s.bluetoothDevices)if(d.address==address){if(found)return nullptr;found=&d;}return found;}
inline const BroadcastChannel* channelTarget(const Snapshot& s,const std::string& uid){const BroadcastChannel* found=nullptr;if(s.channels.size()>1024)return nullptr;for(const auto& c:s.channels)if(c.uid==uid){if(found)return nullptr;found=&c;}return found;}
inline bool extendedRecipe(const Request& r,const Snapshot* s,std::vector<Step>& out){
 if(!s)return false;
 const auto* d=descriptor(r.id);if(!d)return false;
 if(r.id==Contract::ChangePin){
  if(!s->authorization||r.authorization!=s->authorization||!r.authorizedGeneration||!r.authorizedSequence||r.authorizedGeneration!=s->authorizedGeneration||r.authorizedSequence!=s->authorizedSequence||!r.secret||r.secretSize!=s->pinLength||r.secretSize<4||r.secretSize>12)return false;
  for(size_t i=0;i<r.secretSize;++i)if(r.secret[i]<'0'||r.secret[i]>'9')return false;
  out.push_back({StepType::SecretString,d->key,0,{}});return true;
 }
 if(r.id==Contract::InputLocks){
  if(!sourceToken(r.target)||s->inputSources.size()>128||s->lockedSources.size()>128)return false;
  unsigned matches=0;for(const auto& source:s->inputSources)if(source.id==r.target)++matches;if(matches!=1)return false;
  std::vector<std::string> tokens;for(const auto& id:s->lockedSources){if(!sourceToken(id))return false;if(id!=r.target)tokens.push_back(id);}if(r.enabled)tokens.push_back(r.target);
  std::string value;for(const auto& id:tokens){if(!value.empty())value+=',';value+=id;}out.push_back({StepType::String,d->key,0,{value}});return true;
 }
 if(r.id==Contract::InputRename){
  if(!sourceToken(r.target)||s->inputSources.size()>128||r.text.empty()||r.text.size()>18)return false;
  for(unsigned char c:r.text)if(c<32||c>126)return false;
  unsigned matches=0;for(const auto& source:s->inputSources)if(source.id==r.target)++matches;if(matches!=1)return false;
  out.push_back({StepType::Action,d->key,0,{r.target,r.text}});return true;
 }
 if(r.id==Contract::Bluetooth||r.id==Contract::BluetoothEnable||r.id==Contract::BluetoothDisable){out.push_back({StepType::Action,d->key,0,{}});return true;}
 if(r.id==Contract::BluetoothSelect||r.id==Contract::BluetoothDelete){
  const auto* device=bluetoothTarget(*s,r.target);if(!device||!boundedIdentity(r.target)||!manageableBluetoothProfile(device->profile)||device->state!=r.expectedState||device->state<0||device->state>2)return false;
  if(r.id==Contract::BluetoothDelete&&device->state==0)return false;
  out.push_back({StepType::Action,d->key,0,{r.target}});return true;
 }
 if(r.id==Contract::ChannelAttributeSet){
  const auto* channel=channelTarget(*s,r.target);if(!channel||!boundedIdentity(r.target))return false;int code=channelAttributeCode(channel->standard,r.attribute);if(code<0)return false;
  out.push_back({StepType::StringThenIntegers,d->key,0,{r.target},{code,r.enabled?1:0}});return true;
 }
 if(r.id==Contract::ManualTune||r.id==Contract::AutoTune){
  if(r.tunerProfile==TunerProfile::Unqualified||s->tunerProfile!=r.tunerProfile)return false;
  const int expectedSource=tunerProfileSource(r.tunerProfile);
  if(expectedSource<=0||s->tunerSource!=expectedSource)return false;
  if(r.tunerProfile==TunerProfile::AustralianDvbt&&s->country!="AUS")return false;
  if(r.id==Contract::ManualTune){
   // DVB-C/DVB-S manual tuning needs symbol-rate/QAM/polarisation forms; keep them AutoTune-only.
   if(r.tunerProfile==TunerProfile::DvbCable||r.tunerProfile==TunerProfile::DvbSatellite)return false;
   unsigned matches=0;if(s->tuningChannels.size()>256)return false;
   for(const auto& channel:s->tuningChannels)if(channel.id==r.target)++matches;
   if(matches!=1||!boundedIdentity(r.target))return false;
  }
  // Executor supplies a unique wall-clock-ms string and MUST observe exact source
  // resource admission before executing ANY later step. Timeout is a failure.
  out.push_back({StepType::SourceAdmission,"kilby.sl2.action.source.channel.search",0,{}});
  if(tunerProfileIsDvb(r.tunerProfile)){
   out.push_back({StepType::Action,"kilby.sl2.action.channel.search.network.set",0,{std::to_string(expectedSource),"-1","200"}});
   if(r.id==Contract::ManualTune){
    out.push_back({StepType::Integer,"kilby.sl2.i32.channel.search.dialog.manual.open",1,{}});
    out.push_back({StepType::Integer,"kilby.sl2.i32.servicemode.tunerinfo.enable",1,{}});
    out.push_back({StepType::String,"kilby.sl2.str.current.dvbt.channel.number",0,{r.target}});
   }
   out.push_back({StepType::Action,d->key,0,r.id==Contract::ManualTune?std::vector<std::string>{"1"}:std::vector<std::string>{"0","0","0"}});
   return true;
  }
  // ATSC (Antenna/Cable) and ISDB-T: channel number via kilby.sl2.i32.search.frequency; Start(["1"] / ["0"]).
  if(r.id==Contract::ManualTune){
   int chNum=0;
   if(r.target.empty()||r.target.size()>6)return false;
   for(char c:r.target){if(c<'0'||c>'9')return false;chNum=chNum*10+(c-'0');}
   if(chNum<=0)return false;
   out.push_back({StepType::Integer,"kilby.sl2.i32.channel.search.dialog.manual.open",1,{}});
   out.push_back({StepType::Integer,"kilby.sl2.i32.servicemode.tunerinfo.enable",1,{}});
   out.push_back({StepType::Integer,"kilby.sl2.i32.search.frequency",chNum,{}});
  }
  out.push_back({StepType::Action,d->key,0,r.id==Contract::ManualTune?std::vector<std::string>{"1"}:std::vector<std::string>{"0"}});
  return true;
 }
 return false;
}
inline bool bluetoothPairChoiceRecipe(bool accept,std::vector<Step>& out){out.clear();out.push_back({StepType::Action,"kilby.sl2.action.bluetooth.pair.choose",0,{accept?"1":"0"}});return true;}
// These are cleanup stages, not acknowledgements or a channel-database rollback.
// The parent must still observe settlement and restore any admitted prior state.
inline bool operationCleanupRecipe(Contract id,bool cancel,std::vector<Step>& out){
 out.clear();if(id==Contract::Bluetooth){out.push_back({StepType::Action,"kilby.sl2.action.bluetooth.search.stop",0,{}});return true;}
 if(id!=Contract::ManualTune&&id!=Contract::AutoTune)return false;
 if(cancel)out.push_back({StepType::Action,"kilby.sl2.action.channel.search.stop",0,{}});
 out.push_back({StepType::AwaitScanStopped,"kilby.sl2.i32.channel.search.running",0,{}});
 out.push_back({StepType::Action,"kilby.sl2.action.channel.search.finish",0,{}});
 out.push_back({StepType::AwaitScanFinished,"kilby.sl2.action.channel.search.finish",0,{}});
 if(id==Contract::ManualTune){out.push_back({StepType::Integer,"kilby.sl2.i32.channel.search.dialog.manual.open",0,{}});out.push_back({StepType::Integer,"kilby.sl2.i32.servicemode.tunerinfo.enable",0,{}});}return true;
}
}
