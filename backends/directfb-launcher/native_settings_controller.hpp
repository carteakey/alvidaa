// SPDX-License-Identifier: MIT
#pragma once
#include "native_settings_contracts.hpp"
#include <algorithm>
namespace native_settings {
struct ViewRow {std::string label,value,hint;};
// Native, presentation-independent dialog state. Nothing here is checkpointed.
class Controller {
public:
 enum class Screen { Categories, Items, Scalar, NetworkForm, Networks, TuneForm, PinInfo, Editor, Confirm, Pending, Message, ManagedList, ManagedActions, PairDialog };
private:
 Adapter adapter_;Screen screen_=Screen::Categories,return_=Screen::Items,editReturn_=Screen::NetworkForm;
 Category category_=Category::Picture;Contract selected_=Contract::Volume;
 Snapshot snapshot_;Network network_;Secret password_,entry_;
 Contract management_=Contract::InputLocks;std::string target_,pairingCode_,renameText_;bool enabled_=false,changePinFlow_=false;int expectedState_=-1,pinStage_=0;ChannelAttribute attribute_=ChannelAttribute::Lock;
 uint64_t authorization_=0,authorizedGeneration_=0,authorizedSequence_=0,bluetoothChallenge_=0;
 std::vector<AccessPoint> networks_;std::vector<Contract> items_;
 uint64_t generation_=1,sequence_=0,now_=0,deadline_=0;bool pending_=false,quarantined_=false,cancelTried_=false;
 int candidate_=0,editField_=0;std::string message_;unsigned pinLength_=0;uint64_t challenge_=0;
 // Immediate legacy-scalar step state: the latest settled step result and a short UI notice.
 bool direct_=false,directKeepScreen_=false,stepDone_=false;Screen directReturn_=Screen::Categories;Result stepResult_=Result::Pending;int stepStatus_=0;std::string notice_;
 static std::string valueText(Contract id,const Snapshot& s,int value){for(const auto& c:s.choices)if(c.value==value)return c.label;const auto* d=descriptor(id);return d&&d->legacy>=0&&controls[d->legacy].toggle?(value?"On":"Off"):std::to_string(value);}
 static bool safeText(const std::string& s,size_t max){if(s.size()>max)return false;for(unsigned char c:s)if(c<32||c==127)return false;return true;}
 bool read(Contract id,Snapshot& s)const {s=Snapshot();return adapter_.read&&adapter_.read(adapter_.context,id,s)&&s.available&&s.display.size()<=160&&safeText(s.display,160);}
 bool probeUnsupported(Contract id)const {if(!adapter_.read)return false;Snapshot s;return !adapter_.read(adapter_.context,id,s)&&s.unsupported;}
 void clearSecrets(){entry_.clear();password_.clear();pinLength_=0;challenge_=0;pairingCode_.clear();bluetoothChallenge_=0;if(authorization_&&adapter_.revoke)adapter_.revoke(adapter_.context,authorization_);authorization_=0;authorizedGeneration_=authorizedSequence_=0;}
 void message(const std::string& text,Screen back=Screen::Items){message_=text;return_=back;screen_=Screen::Message;}
 bool syncItems(){
  std::vector<Contract> next;
  for(const auto& d:descriptors())if(d.category==category_&&!internalContract(d.id)&&!probeUnsupported(d.id))next.push_back(d.id);
  if(next==items_)return false;
  items_=std::move(next);
  return true;
 }
 std::vector<Category> visibleCategories()const{
  std::vector<Category> categories={Category::Picture,Category::Sound,Category::Network};
  if(adapter_.read&&!probeUnsupported(Contract::Bluetooth))categories.push_back(Category::Bluetooth);
  categories.insert(categories.end(),{Category::Channels,Category::Parental,Category::Inputs,Category::Accessibility,Category::System,Category::Support});
  return categories;
 }
 void listItems(){syncItems();screen_=Screen::Items;}
 bool writable(const Descriptor& d,const Snapshot& s)const{return d.kind!=Kind::Prohibited&&d.kind!=Kind::Unqualified&&validSnapshot(s,now_)&&adapter_.submit&&adapter_.poll&&adapter_.cancel&&(d.id!=Contract::ChangePin||adapter_.revoke)&&(d.id!=Contract::BluetoothSelect||adapter_.pairChoice);}
 void open(Contract id){
  clearSecrets();renameText_.clear();changePinFlow_=false;pinStage_=0;selected_=id;const auto* d=descriptor(id);if(!d)return;
  if(d->kind==Kind::Prohibited){message("Prohibited: software update, reset and reboot are never available.");return;}
  if(id==Contract::WiredStatic||id==Contract::WifiConnect){network_=Network();read(id,snapshot_);screen_=Screen::NetworkForm;return;}
  if(id==Contract::ManualTune||id==Contract::AutoTune){read(id,snapshot_);target_=snapshot_.tuningChannels.empty()?"":snapshot_.tuningChannels.front().id;screen_=Screen::TuneForm;return;}
  if(id==Contract::ChangePin){changePinFlow_=true;selected_=Contract::PinConfirm;screen_=Screen::PinInfo;return;}
  if(id==Contract::InputLocks||id==Contract::InputRename||id==Contract::Bluetooth||id==Contract::ChannelEdit){management_=id;if(!read(id,snapshot_)){message("No current device list is available.",category_==Category::Bluetooth?Screen::Categories:Screen::Items);return;}screen_=Screen::ManagedList;return;}
  if(id==Contract::PinConfirm){clearSecrets();screen_=Screen::PinInfo;return;}
  if(d->kind==Kind::Unqualified){message(std::string("Not qualified: ")+d->evidence);return;}
  Snapshot s;if(!read(id,s)){message("Unavailable: no fresh native model snapshot.");return;}
  if(d->kind==Kind::ReadOnly){message(s.display.empty()?"No information reported":s.display);return;}
  if(!writable(*d,s)){message("Not qualified or policy blocked. No change was submitted.");return;}
  snapshot_=s;
  if(d->kind==Kind::Scalar){if(!scalarDomain(id,s,s.value)){message("Value domain is not qualified for this firmware.");return;}candidate_=s.value;screen_=Screen::Scalar;}
  else {return_=Screen::Items;screen_=Screen::Confirm;}
 }
 void edit(int field){editField_=field;entry_.clear();editReturn_=screen_;screen_=Screen::Editor;}
 void finishEdit(){
  if(editReturn_==Screen::PinInfo){
   if(entry_.size()!=pinLength_){entry_.clear();return;}
   if(pinStage_==1){password_.assign(entry_);entry_.clear();pinStage_=2;return;}
   if(pinStage_==2){unsigned difference=unsigned(entry_.size()^password_.size());for(size_t i=0;i<entry_.size();++i)difference|=unsigned(entry_.data()[i]^password_.data()[i]);if(difference){clearSecrets();changePinFlow_=false;message("New PIN entries differ. Restart parental authorization.");return;}}
   else password_.assign(entry_);
   entry_.clear();return_=Screen::PinInfo;screen_=Screen::Confirm;return;
  }
  if(selected_==Contract::InputRename){
   std::string value(entry_.data(),entry_.size());entry_.clear();
   if(value.empty()||value.size()>18){message("Input name must be 1 to 18 printable characters.",Screen::ManagedList);return;}
   renameText_=value;beginConfirm(Screen::ManagedList);return;
  }
  if(editField_==2&&selected_==Contract::WifiConnect)password_.assign(entry_);
  else {std::string value(entry_.data(),entry_.size());if(selected_==Contract::WifiConnect){if(editField_==0)network_.ssid=value;else network_.bssid=value;}else{std::string* fields[]={&network_.address,&network_.mask,&network_.gateway,&network_.dns1,&network_.dns2};if(editField_>=0&&editField_<5)*fields[editField_]=value;}}
  entry_.clear();screen_=editReturn_;
 }
 void submit(){
  if(pending_){clearSecrets();message("Previous operation has not been settled.");return;}
  const auto* d=descriptor(selected_);Snapshot fresh;
  if(!d||!read(selected_,fresh)||!writable(*d,fresh)||fresh.revision!=snapshot_.revision){clearSecrets();message("Settings or policy changed. Reopen this dialog before trying again.");return;}
  if(d->kind==Kind::Scalar&&!scalarDomain(selected_,fresh,candidate_)){clearSecrets();message("Requested value is no longer supported.");return;}
  if(selected_==Contract::PinConfirm&&(fresh.challenge!=challenge_||fresh.pinLength!=pinLength_)){clearSecrets();message("Parental challenge expired. Request a new challenge.");return;}
  if(sequence_==UINT64_MAX||generation_==UINT64_MAX||now_>UINT64_MAX-120000){clearSecrets();message("Settings session exhausted; no operation submitted.");return;}
  Request request;request.id=selected_;request.generation=generation_;request.sequence=++sequence_;request.revision=fresh.revision;request.challenge=challenge_;request.value=candidate_;if(selected_==Contract::WifiConnect||selected_==Contract::WiredStatic)request.network=network_;request.target=target_;if(selected_==Contract::InputRename)request.text=renameText_;request.enabled=enabled_;request.expectedState=expectedState_;request.attribute=attribute_;request.tunerProfile=fresh.tunerProfile;request.authorization=authorization_;request.authorizedGeneration=authorizedGeneration_;request.authorizedSequence=authorizedSequence_;request.secret=password_.data();request.secretSize=password_.size();
  std::vector<Step> plan;if(!validateRequest(request,fresh,now_)||!recipe(request,plan,&fresh)){clearSecrets();message("Unsupported or invalid parameters. No change was submitted.",selected_==Contract::WifiConnect?Screen::NetworkForm:Screen::Items);return;}
  const bool accepted=adapter_.submit(adapter_.context,request);clearSecrets();
  if(!accepted){message("Operation rejected. No completion was confirmed.");return;}
  pending_=true;quarantined_=false;cancelTried_=false;deadline_=now_+120000;screen_=Screen::Pending;message_="Waiting for verified model result";
 }
 void beginConfirm(Screen back){
  const auto* d=descriptor(selected_);Snapshot s;
  if(!d||!read(selected_,s)||!writable(*d,s)){clearSecrets();message("This operation is not qualified or is policy blocked.",back);return;}
  snapshot_=s;return_=back;screen_=Screen::Confirm;
 }
 bool tuningReady()const{
  if(snapshot_.tunerProfile==TunerProfile::Unqualified)return false;
  const int expectedSource=tunerProfileSource(snapshot_.tunerProfile);
  if(expectedSource<=0||snapshot_.tunerSource!=expectedSource)return false;
  if(snapshot_.tunerProfile==TunerProfile::AustralianDvbt&&snapshot_.country!="AUS")return false;
  if(selected_==Contract::ManualTune&&(snapshot_.tunerProfile==TunerProfile::DvbCable||snapshot_.tunerProfile==TunerProfile::DvbSatellite))return false;
  return validSnapshot(snapshot_,now_)&&snapshot_.tuningChannels.size()<=256;
 }
 std::vector<ViewRow> managedRows()const{
  std::vector<ViewRow> out;
  if(screen_==Screen::ManagedList){
   if(management_==Contract::InputLocks){if(snapshot_.inputSources.size()>128)return {{"Invalid input list","","Back to return"}};for(const auto& source:snapshot_.inputSources){bool locked=std::find(snapshot_.lockedSources.begin(),snapshot_.lockedSources.end(),source.id)!=snapshot_.lockedSources.end();out.push_back({source.label,locked?"Locked":"Unlocked",source.id});}}
   else if(management_==Contract::InputRename){if(snapshot_.inputSources.size()>128)return {{"Invalid input list","","Back to return"}};for(const auto& source:snapshot_.inputSources)out.push_back({source.id,source.label.empty()?"(default)":source.label,"OK: rename input (max 18 chars)"});}
   else if(management_==Contract::Bluetooth){out.push_back({"Scan for devices",snapshot_.display,"Put your accessory in pairing mode, then press OK"});out.push_back({"Enable Bluetooth",snapshot_.value==0?"On":"","Turn Bluetooth on"});out.push_back({"Disable Bluetooth",snapshot_.value==1?"Off":"","Disconnects Bluetooth devices"});if(snapshot_.bluetoothDevices.size()>128)return {{"Invalid Bluetooth list","","Back to return"}};for(const auto& device:snapshot_.bluetoothDevices)out.push_back({device.label,device.state==2?"Connected":device.state==1?"Paired":device.state==0?"Available":"Busy",std::string(bluetoothProfileName(device.profile))+" · "+device.address});}
   else {if(snapshot_.channels.size()>1024)return {{"Invalid channel list","","Back to return"}};for(const auto& channel:snapshot_.channels)out.push_back({channel.label,channel.locked?"Locked":channel.skipped?"Skipped":channel.favourite?"Favourite":"",channel.uid});}
   if(out.empty())out.push_back({"No entries reported","","Back to return"});
   return out;
  }
  if(management_==Contract::Bluetooth){const auto* device=bluetoothTarget(snapshot_,target_);if(!device)return {{"Device no longer available","","Back to refresh"}};out.push_back({device->state==2?"Disconnect":device->state==1?"Connect":"Pair",device->label,"Requires fresh address, profile and state match"});if(device->state==1||device->state==2)out.push_back({"Forget device","","Remove pairing for this device"});}
  else {const auto* channel=channelTarget(snapshot_,target_);if(!channel)return {{"Channel no longer available","","Back to refresh"}};out.push_back({channel->locked?"Unlock channel":"Lock channel","","Fresh parental authorization required"});if(channelAttributeCode(channel->standard,ChannelAttribute::Skip)>=0)out.push_back({channel->skipped?"Unskip channel":"Skip channel","","Does not delete the service"});if(channelAttributeCode(channel->standard,ChannelAttribute::Favourite)>=0)out.push_back({channel->favourite?"Remove favourite":"Add favourite","","ATSC favourite attribute"});}
  return out;
 }
 void activateManaged(size_t index){
  if(screen_==Screen::ManagedList){
   if(management_==Contract::InputLocks){if(snapshot_.inputSources.size()>128||index>=snapshot_.inputSources.size())return;target_=snapshot_.inputSources[index].id;enabled_=std::find(snapshot_.lockedSources.begin(),snapshot_.lockedSources.end(),target_)==snapshot_.lockedSources.end();selected_=management_;beginConfirm(Screen::ManagedList);return;}
   if(management_==Contract::InputRename){if(snapshot_.inputSources.size()>128||index>=snapshot_.inputSources.size())return;target_=snapshot_.inputSources[index].id;selected_=Contract::InputRename;edit(0);for(char c:snapshot_.inputSources[index].label)if(entry_.size()<18)entry_.append(c);return;}
   if(management_==Contract::Bluetooth){if(index<3){selected_=index==0?Contract::Bluetooth:index==1?Contract::BluetoothEnable:Contract::BluetoothDisable;beginConfirm(Screen::ManagedList);return;}index-=3;if(snapshot_.bluetoothDevices.size()>128||index>=snapshot_.bluetoothDevices.size())return;const auto& device=snapshot_.bluetoothDevices[index];if(!manageableBluetoothProfile(device.profile)||device.state<0||device.state>2){message("This Bluetooth profile/state is not qualified.",Screen::ManagedList);return;}target_=device.address;}
   else {if(snapshot_.channels.size()>1024||index>=snapshot_.channels.size())return;target_=snapshot_.channels[index].uid;}
   screen_=Screen::ManagedActions;return;
  }
  if(management_==Contract::Bluetooth){const auto* device=bluetoothTarget(snapshot_,target_);if(!device||index>1||(index==1&&device->state==0))return;expectedState_=device->state;selected_=index?Contract::BluetoothDelete:Contract::BluetoothSelect;}
  else {const auto* channel=channelTarget(snapshot_,target_);if(!channel)return;if(index==0){attribute_=ChannelAttribute::Lock;enabled_=!channel->locked;}else if(index==1&&channelAttributeCode(channel->standard,ChannelAttribute::Skip)>=0){attribute_=ChannelAttribute::Skip;enabled_=!channel->skipped;}else if(index==2&&channelAttributeCode(channel->standard,ChannelAttribute::Favourite)>=0){attribute_=ChannelAttribute::Favourite;enabled_=!channel->favourite;}else return;selected_=Contract::ChannelAttributeSet;}
  beginConfirm(Screen::ManagedActions);
 }
public:
 explicit Controller(Adapter adapter=Adapter()):adapter_(adapter){}
 // Owners must settle suspend() before destruction. Destruction only wipes local
 // buffers; it never invokes callbacks into a possibly already-destroyed adapter.
 ~Controller()=default;
 Controller(const Controller&)=delete;Controller& operator=(const Controller&)=delete;
 // Adapter replacement is forbidden while an operation is unresolved.
 bool adapter(Adapter a){if(pending_)return false;clearSecrets();adapter_=a;screen_=Screen::Categories;++generation_;return true;}
 void enter(uint64_t now){now_=now;clearSecrets();screen_=pending_?Screen::Pending:Screen::Categories;}
 Screen screen()const{return screen_;}Category category()const{return category_;}
 Contract selected()const{return selected_;}bool pending()const{return pending_;}
 bool editing()const{return screen_==Screen::Editor;}
 bool pinEditing()const{return editing()&&editReturn_==Screen::PinInfo;}
 std::string title()const{
  if(screen_==Screen::PairDialog)return "Confirm Bluetooth pairing";
  if(screen_==Screen::Categories)return "TV settings";
  if(screen_==Screen::Items)return categoryName(category_);
  if(screen_==Screen::ManagedList&&management_==Contract::Bluetooth)return "Bluetooth";
  if(screen_==Screen::ManagedActions&&management_==Contract::Bluetooth){const auto* device=bluetoothTarget(snapshot_,target_);return device?device->label:"Bluetooth device";}
  if(screen_==Screen::Networks)return "Wireless networks";
  if(screen_==Screen::Editor)return pinEditing()?(pinStage_==1?"Enter new parental PIN":pinStage_==2?"Repeat new parental PIN":"Enter parental PIN"):selected_==Contract::InputRename?("Rename input: "+target_):editField_==2&&selected_==Contract::WifiConnect?"Wireless password":"Enter network value";
  const auto* d=descriptor(selected_);return d?d->label:"TV settings";
 }
 std::string editorDisplay()const{
  if(pinEditing()||(editField_==2&&selected_==Contract::WifiConnect))return std::string(entry_.size(),'*');
  return std::string(entry_.data(),entry_.size());
 }
 std::string keyboard()const{return pinEditing()?"0123456789":"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";}
 size_t keyboardSize()const{return keyboard().size()+3;}
 std::string keyboardLabel(size_t i)const{std::string keys=keyboard();return i<keys.size()?(keys[i]==' '?"SPACE":std::string(1,keys[i])):i==keys.size()?"DELETE":i==keys.size()+1?"CLEAR":"DONE";}
 void typeDigit(unsigned digit){if(pinEditing()&&digit<10&&entry_.size()<pinLength_)entry_.append(char('0'+digit));}
 bool sensitive()const{return editing()||screen_==Screen::PairDialog;}
 bool networkStatus(Snapshot& snapshot)const{return read(Contract::NetworkStatus,snapshot); }
 bool bluetoothStatus(Snapshot& snapshot)const{return read(Contract::Bluetooth,snapshot); }
 bool hasAdapter()const{return adapter_.read!=nullptr;}
 int itemLegacy(size_t index)const{if(screen_!=Screen::Items||index>=items_.size())return -1;const auto* d=descriptor(items_[index]);return d?d->legacy:-1;}
 bool itemStepable(size_t index)const{if(screen_!=Screen::Items||index>=items_.size())return false;const auto* d=descriptor(items_[index]);return d&&d->kind==Kind::Scalar&&(d->legacy>=0||pictureSoundScalar(d->id)||systemCecAccessibilityScalar(d->id));}
 bool current(Contract id,Snapshot& s)const{return read(id,s);}
 // Stock-style immediate step on legacy scalars and admitted Picture/Sound/System/CEC/Accessibility rows.
 // Uses the same fresh-read, submit, Pending, cancel and suspend barriers as
 // the reviewed Confirm path; nothing else is reachable here.
 bool step(size_t index,int direction){
  if(pending_||screen_!=Screen::Items||index>=items_.size()||(direction!=-1&&direction!=1))return false;
  const auto* d=descriptor(items_[index]);if(!d||d->kind!=Kind::Scalar||(d->legacy<0&&!pictureSoundScalar(d->id)&&!systemCecAccessibilityScalar(d->id)))return false;
  Snapshot s;int value=0;
  if(!read(d->id,s)||!writable(*d,s)){notice_=std::string(d->label)+" cannot be changed now";return false;}
  if(d->legacy>=0){
   if(!native_settings::next(unsigned(d->legacy),s.value,s.minimum,s.maximum,direction,value)){notice_=std::string(d->label)+" cannot be changed now";return false;}
  }else if(!s.choices.empty()){
   size_t at=s.choices.size();for(size_t i=0;i<s.choices.size();++i)if(s.choices[i].value==s.value){at=i;break;}
   if(at>=s.choices.size()){notice_=std::string(d->label)+" cannot be changed now";return false;}
   if(s.choices.size()==2)value=s.choices[(at+1)%2].value;
   else {int next=int(at)+direction;if(next<0||size_t(next)>=s.choices.size())return false;value=s.choices[size_t(next)].value;}
  }else {
   int64_t next=int64_t(s.value)+direction;if(next<s.minimum||next>s.maximum)return false;value=int(next);
  }
  if(!scalarDomain(d->id,s,value)){notice_=std::string(d->label)+" cannot be changed now";return false;}
  if(value==s.value)return false;
  clearSecrets();changePinFlow_=false;selected_=d->id;snapshot_=s;candidate_=value;direct_=true;directKeepScreen_=true;directReturn_=Screen::Items;stepDone_=false;
  submit();if(pending_){screen_=Screen::Items;return true;}
  direct_=false;directKeepScreen_=false;notice_=std::string(d->label)+" change was not accepted; value unchanged";screen_=Screen::Items;return false;
 }
 // Direct remote Volume/Mute hotkey step without navigating into TV settings.
 bool stepContract(Contract id,int direction){
  if(pending_||(id!=Contract::Volume&&id!=Contract::Mute)||(direction!=-1&&direction!=1))return false;
  const auto* d=descriptor(id);if(!d||d->kind!=Kind::Scalar||d->legacy<0)return false;
  Snapshot s;int value=0;
  if(!read(id,s)||!writable(*d,s)){notice_=std::string(d->label)+" cannot be changed now";return false;}
  if(!native_settings::next(unsigned(d->legacy),s.value,s.minimum,s.maximum,direction,value)||!scalarDomain(id,s,value)){notice_=std::string(d->label)+" cannot be changed now";return false;}
  if(value==s.value){notice_=std::string(d->label)+" "+valueText(id,s,s.value);return false;}
  const Screen previous=screen_;
  clearSecrets();changePinFlow_=false;selected_=id;snapshot_=s;candidate_=value;direct_=true;directKeepScreen_=true;directReturn_=previous;stepDone_=false;
  submit();
  if(pending_){screen_=previous;return true;}
  direct_=false;directKeepScreen_=false;screen_=previous;notice_=std::string(d->label)+" change was not accepted; value unchanged";return false;
 }
 std::string takeNotice(){std::string text;text.swap(notice_);return text;}
 bool stepResult(Result& result,int& setterStatus)const{if(!stepDone_)return false;result=stepResult_;setterStatus=stepStatus_;return true;}
 std::vector<ViewRow> rows()const{
  std::vector<ViewRow> out;
  if(screen_==Screen::Categories){for(Category c:visibleCategories())out.push_back({categoryName(c),"",c==Category::Bluetooth?"Scan, pair and manage devices":"Open native settings"});}
  else if(screen_==Screen::Items){for(Contract id:items_){const auto* d=descriptor(id);Snapshot s;bool available=read(id,s);std::string state=d->kind==Kind::Prohibited?"Prohibited":d->kind==Kind::Unqualified?"Not qualified":!available?"Unavailable":s.display.empty()?valueText(id,s,s.value):s.display;out.push_back({d->label,state,d->kind==Kind::Scalar&&(d->legacy>=0||pictureSoundScalar(id)||systemCecAccessibilityScalar(id))?"Left / right: change now; OK: edit and review":d->kind==Kind::Scalar?"OK: edit; changes require fresh policy approval":d->evidence});}if(out.empty())out.push_back({"No supported settings on this TV","","Back to return"});}
  else if(screen_==Screen::Scalar){out.push_back({"Value",std::to_string(candidate_),"Left / right changes the draft; OK reviews"});for(const auto& c:snapshot_.choices)if(c.value==candidate_)out[0].value=c.label;out.push_back({"Review change","","Nothing is written until confirmation"});out.push_back({"Cancel","","Keep current device value"});}
  else if(screen_==Screen::NetworkForm){if(selected_==Contract::WifiConnect){out.push_back({"Network name (SSID)",network_.ssid,"Select a discovered network or enter its exact SSID"});out.push_back({"Access point (BSSID)",network_.bssid,"Exact MAC address; not a display label"});out.push_back({"Password",password_.size()?"Entered":"Not entered","Never stored in home preferences or view checkpoints"});out.push_back({"Security",wirelessSecurityName(network_.security),"OK: cycle independently qualified security modes"});out.push_back({"Review connection","","Requires wireless mode, owned interface and rollback admission"});}
   else {const std::string values[]={network_.address,network_.mask,network_.gateway,network_.dns1,network_.dns2};const char* labels[]={"IP address","Subnet mask","Gateway","Primary DNS","Secondary DNS"};for(int i=0;i<5;++i)out.push_back({labels[i],values[i],"IPv4 dotted decimal; all five values required"});out.push_back({"Review manual IPv4","","Requires an owned Ethernet interface and rollback admission"});}out.push_back({"Cancel","","Discard network draft"});}
  else if(screen_==Screen::Networks){for(const auto& ap:networks_)out.push_back({ap.ssid,wirelessSecurityName(ap.security),ap.bssid});if(out.empty())out.push_back({"No access points reported","","Back to network settings"});}
  else if(screen_==Screen::TuneForm&&tuningReady()){out.push_back({"Tuner",tunerProfileName(snapshot_.tunerProfile),"Configured broadcast tuner profile from live model state"});if(selected_==Contract::ManualTune)out.push_back({"Channel",target_,"Left/right selects a firmware-reported channel"});out.push_back({"Review scan","","Requires owned source admission; channel list may change"});out.push_back({"Cancel","","No scan was submitted"});}
  else if(screen_==Screen::TuneForm){out.push_back({"Tuner / broadcast standard","Not qualified","Regional source enum and hotel lock require device evidence"});out.push_back({"Frequency / bandwidth / symbol rate","Not qualified","Units and supported domains must be established first"});out.push_back({"Recording / timeshift resources","Required","No recording or timeshift session will be stopped by this UI"});out.push_back({"Start tuning","Disabled","Search preparation, rollback and stop/finish semantics unqualified"});out.push_back({"Cancel","","No tuner changes were made"});}
  else if(screen_==Screen::ManagedList||screen_==Screen::ManagedActions)return managedRows();
  else if(screen_==Screen::PairDialog){out.push_back({"Compare the code on both devices",pairingCode_,"Approve only if both devices show the same code"});out.push_back({"Codes match","","Allow this pairing challenge"});out.push_back({"Reject pairing","","Do not pair with this device"});}
  else if(screen_==Screen::PinInfo){out.push_back({"Enter PIN for current challenge","","Only an active vendor-verifiable challenge can be confirmed"});out.push_back({"Cancel","","No stored PIN is ever read or compared locally"});}
  else if(screen_==Screen::Confirm){std::string summary="Physical OK submits once; device policy is checked again",value;const auto* d=descriptor(selected_);if(d&&d->kind==Kind::Scalar){value=valueText(selected_,snapshot_,snapshot_.value)+" -> "+valueText(selected_,snapshot_,candidate_);for(const auto& c:snapshot_.choices)if(c.value==candidate_)summary="New value: "+c.label;}else if(selected_==Contract::WifiConnect){value=wirelessSecurityName(network_.security);summary="Connect to "+network_.ssid+" ("+network_.bssid+")";}else if(selected_==Contract::WiredStatic){value=network_.address;summary="Apply manual IPv4; mask "+network_.mask+", gateway "+network_.gateway;}else if(selected_==Contract::InputLocks){value=enabled_?"Locked":"Unlocked";summary="Change input lock: "+target_;}else if(selected_==Contract::InputRename){value=renameText_;summary="Rename input "+target_+" to "+renameText_;}else if(selected_==Contract::ChannelAttributeSet){value=enabled_?"On":"Off";summary="Change selected channel attribute: "+target_;}else if(selected_==Contract::BluetoothSelect||selected_==Contract::BluetoothDelete){summary=title()+": "+target_;}else if(selected_==Contract::ManualTune||selected_==Contract::AutoTune){summary=std::string("Scan ")+tunerProfileName(snapshot_.tunerProfile)+"; existing channel data may change";value=selected_==Contract::ManualTune?target_:"Automatic";}else if(selected_==Contract::ResetPicture){value="Defaults";summary="Reset picture settings for the current mode to defaults";}else if(selected_==Contract::ResetSound){value="Defaults";summary="Reset sound settings to defaults";}else if(selected_==Contract::ResetEqualizer){value="Defaults";summary="Reset equalizer bands to defaults";}else if(selected_==Contract::ResetWhiteBalance2pt){value="Defaults";summary="Reset 2-point white balance to defaults";}else if(selected_==Contract::ResetWhiteBalance20pt){value="Defaults";summary="Reset 20-point white balance to defaults";}else if(selected_==Contract::ResetWhiteBalance10pt){value="Defaults";summary="Reset 10-point white balance to defaults";}else if(selected_==Contract::ResetColorTuner){value="Defaults";summary="Reset color tuner to defaults";}else if(selected_==Contract::ChangePin){value="New PIN masked";summary="Replace parental PIN using the single-use vendor-authorized grant";}else if(selected_==Contract::PinConfirm){value="PIN masked";summary="Send entered PIN to the current vendor challenge; no local unlock";}out.push_back({"Confirm",value,summary});out.push_back({"Cancel","","Discard draft; do not change device state"});}
  else if(screen_==Screen::Pending){out.push_back({message_,quarantined_?"Blocked":"Pending","Success is not inferred from submission or elapsed time"});out.push_back({"Cancel operation","","Wait for acknowledged cleanup; no reboot fallback"});}
  else if(screen_==Screen::Message)out.push_back({message_,"","OK or Back returns"});
  return out;
 }
 // Returns true only when leaving the root. All other Back handling stays native.
 bool back(){
  if(pending_){cancel();return false;}
  if(screen_==Screen::Categories){clearSecrets();return true;}
  if(screen_==Screen::Items||(screen_==Screen::ManagedList&&category_==Category::Bluetooth)){screen_=Screen::Categories;return false;}
  if(screen_==Screen::Editor){entry_.clear();if(pinStage_){clearSecrets();changePinFlow_=false;listItems();}else screen_=editReturn_;return false;}
  if(screen_==Screen::Message){screen_=return_;if(screen_==Screen::ManagedList&&management_==Contract::Bluetooth){selected_=management_;read(management_,snapshot_);}return false;}
  if(screen_==Screen::ManagedActions){selected_=management_;read(management_,snapshot_);screen_=Screen::ManagedList;return false;}
  if(screen_==Screen::Confirm){clearSecrets();if(selected_==Contract::ChangePin){changePinFlow_=false;listItems();}else screen_=return_;return false;}
  clearSecrets();listItems();return false;
 }
 void activate(size_t index){
  if(pending_&&directKeepScreen_)return;
  if(screen_==Screen::Editor){const auto keys=keyboard();if(index<keys.size()){const bool capOk=pinEditing()?(entry_.size()<pinLength_):(selected_==Contract::InputRename?entry_.size()<18:true);if(capOk)entry_.append(keys[index]);}else if(index==keys.size())entry_.erase();else if(index==keys.size()+1)entry_.clear();else if(index==keys.size()+2)finishEdit();return;}
  if(screen_==Screen::ManagedList||screen_==Screen::ManagedActions){activateManaged(index);return;}
  if(screen_==Screen::PairDialog){if(index==1||index==2){if(adapter_.pairChoice&&adapter_.pairChoice(adapter_.context,generation_,sequence_,bluetoothChallenge_,index==1)){pairingCode_.clear();screen_=Screen::Pending;message_="Waiting for pairing outcome";}}return;}
  if(screen_==Screen::Categories){const auto categories=visibleCategories();if(index<categories.size()){category_=categories[index];if(category_==Category::Bluetooth)open(Contract::Bluetooth);else listItems();}return;}
  if(screen_==Screen::Items){if(index<items_.size())open(items_[index]);return;}
  if(screen_==Screen::Scalar){if(index==2){back();return;}return_=Screen::Scalar;screen_=Screen::Confirm;return;}
  if(screen_==Screen::NetworkForm){if(selected_==Contract::WifiConnect){if(index<3)edit(int(index));else if(index==3){std::vector<int> modes;if(snapshot_.securityModes.empty())modes={0,3};for(int mode:snapshot_.securityModes)if(supportedWirelessSecurity(mode)&&std::find(modes.begin(),modes.end(),mode)==modes.end())modes.push_back(mode);if(modes.empty()){message("No qualified wireless security modes.",Screen::NetworkForm);return;}auto current=std::find(modes.begin(),modes.end(),network_.security);network_.security=current==modes.end()||++current==modes.end()?modes.front():*current;password_.clear();}else if(index==4)beginConfirm(Screen::NetworkForm);else back();}else {if(index<5)edit(int(index));else if(index==5)beginConfirm(Screen::NetworkForm);else back();}return;}
  if(screen_==Screen::Networks){if(index<networks_.size()){const auto& ap=networks_[index];if(!supportedWirelessSecurity(ap.security)){message("This access point security type is not qualified.",Screen::Networks);return;}selected_=Contract::WifiConnect;read(selected_,snapshot_);network_=Network();network_.ssid=ap.ssid;network_.bssid=ap.bssid;network_.security=ap.security;password_.clear();screen_=Screen::NetworkForm;}return;}
  if(screen_==Screen::PinInfo){if(index){back();return;}Snapshot s;const auto* d=descriptor(Contract::PinConfirm);if(!read(Contract::PinConfirm,s)||!writable(*d,s)||!s.challenge||s.pinLength<4||s.pinLength>12){message("No qualified active parental challenge. Stored PINs are never read.",Screen::PinInfo);return;}snapshot_=s;pinLength_=s.pinLength;challenge_=s.challenge;edit(0);return;}
  if(screen_==Screen::Confirm){if(index==0)submit();else back();return;}
  if(screen_==Screen::Pending){if(index==1)cancel();return;}
  if(screen_==Screen::Message){back();return;}
  if(screen_==Screen::TuneForm&&tuningReady()){size_t review=selected_==Contract::ManualTune?2:1;if(index==review)beginConfirm(Screen::TuneForm);else if(index==review+1)back();return;}
  if(screen_==Screen::TuneForm){if(index==4)back();else message("Tuning remains disabled until regional setup and cleanup are qualified.",Screen::TuneForm);}
 }
 void adjust(int direction){
  if((pending_&&directKeepScreen_)||(direction!=-1&&direction!=1))return;
  if(screen_==Screen::TuneForm&&selected_==Contract::ManualTune&&tuningReady()){for(size_t i=0;i<snapshot_.tuningChannels.size();++i)if(snapshot_.tuningChannels[i].id==target_){int at=int(i)+direction;if(at>=0&&size_t(at)<snapshot_.tuningChannels.size())target_=snapshot_.tuningChannels[size_t(at)].id;return;}return;}
  if(screen_!=Screen::Scalar)return;
  if(!snapshot_.choices.empty()){for(size_t i=0;i<snapshot_.choices.size();++i)if(snapshot_.choices[i].value==candidate_){int next=int(i)+direction;if(next>=0&&size_t(next)<snapshot_.choices.size())candidate_=snapshot_.choices[size_t(next)].value;return;}}
  else {int64_t next=int64_t(candidate_)+direction;if(next>=snapshot_.minimum&&next<=snapshot_.maximum)candidate_=int(next);}
 }
 bool cancel(){
  clearSecrets();changePinFlow_=false;if(!pending_)return true;
  if(adapter_.cancel&&adapter_.cancel(adapter_.context,generation_,sequence_)){if(direct_){direct_=false;directKeepScreen_=false;stepDone_=true;stepResult_=Result::Cancelled;stepStatus_=0;}pending_=false;quarantined_=false;++generation_;message("Operation cancelled; cleanup acknowledged.");return true;}
  quarantined_=true;message_="Cancellation not acknowledged. Further changes are blocked.";screen_=Screen::Pending;return false;
 }
 bool suspend(){clearSecrets();changePinFlow_=false;if(pending_&&!cancel())return false;++generation_;screen_=Screen::Categories;return true;}
 bool tick(uint64_t now){
  now_=now;
  if(!pending_){
   if(screen_==Screen::Items&&syncItems())return true;
   if(screen_==Screen::Scalar||screen_==Screen::Confirm||screen_==Screen::Editor){Snapshot probe;read(selected_,probe);}
   else if(screen_==Screen::NetworkForm||screen_==Screen::TuneForm){
    Snapshot probe;
    if(read(selected_,probe)){
     const bool changed=snapshot_.revision!=probe.revision||snapshot_.available!=probe.available;
     snapshot_=probe;
     if(screen_==Screen::TuneForm&&target_.empty()&&!snapshot_.tuningChannels.empty()){target_=snapshot_.tuningChannels.front().id;return true;}
     if(changed)return true;
    }
   }else if(screen_==Screen::ManagedList||screen_==Screen::ManagedActions){
    Snapshot probe;
    if(read(management_,probe)&&screen_==Screen::ManagedList){
     const bool changed=snapshot_.revision!=probe.revision||snapshot_.available!=probe.available;
     snapshot_=probe;
     if(changed)return true;
    }
   }
   return false;
  }
  const std::string previous=message_;Completion result;
  if(adapter_.poll&&adapter_.poll(adapter_.context,generation_,sequence_,result)&&result.generation==generation_&&result.sequence==sequence_){
   if(result.result==Result::Pending){if(result.progress>=0&&result.progress<=100&&!quarantined_)message_="Operation in progress: "+std::to_string(result.progress)+"%";}
   else {
    if(result.result!=Result::Succeeded&&result.result!=Result::Rejected&&result.result!=Result::Failed&&result.result!=Result::Cancelled)return false;
    if(!result.settled){quarantined_=true;message_="Result received without settled cleanup; further changes blocked.";screen_=Screen::Pending;return true;}
    pending_=false;quarantined_=false;pairingCode_.clear();bluetoothChallenge_=0;
    if(direct_){
     // Show the re-read device value; any failure keeps (and shows) the previous value.
     const bool keep=directKeepScreen_;const Screen back=directReturn_;
     direct_=false;directKeepScreen_=false;stepDone_=true;stepResult_=result.result;stepStatus_=result.setterStatus;changePinFlow_=false;++generation_;
     const auto* d=descriptor(selected_);const std::string label=d?d->label:"Setting";Snapshot after;
     if(result.result==Result::Succeeded)notice_=read(selected_,after)?(after.value==candidate_?label+" "+valueText(selected_,after,after.value):label+" change not confirmed"):label+" changed";
     else notice_=result.result==Result::Cancelled?label+" change cancelled":label+" change failed; previous value kept";
     if(keep)screen_=back;else listItems();return true;
    }
    if(result.result==Result::Succeeded&&selected_==Contract::PinConfirm&&changePinFlow_){Snapshot grant;if(read(Contract::ChangePin,grant)&&writable(*descriptor(Contract::ChangePin),grant)&&grant.authorization&&grant.authorizedGeneration==generation_&&grant.authorizedSequence==sequence_&&grant.pinLength>=4&&grant.pinLength<=12){selected_=Contract::ChangePin;snapshot_=grant;authorization_=grant.authorization;authorizedGeneration_=generation_;authorizedSequence_=sequence_;++generation_;pinLength_=grant.pinLength;pinStage_=1;screen_=Screen::PinInfo;edit(0);return true;}changePinFlow_=false;++generation_;message("PIN confirmation did not provide a scoped PIN-change grant.");return true;}
    changePinFlow_=false;++generation_;
    if(result.result==Result::Succeeded&&(bluetoothWorkflowContract(selected_)||selected_==Contract::InputRename||selected_==Contract::ChannelAttributeSet)){
     management_=bluetoothWorkflowContract(selected_)?Contract::Bluetooth:(selected_==Contract::InputRename?Contract::InputRename:Contract::ChannelEdit);
     selected_=management_;read(management_,snapshot_);screen_=Screen::ManagedList;return true;
    }
    if(result.result==Result::Succeeded&&selected_==Contract::NetworkScan){networks_.clear();if(result.networks.size()>128){message("Invalid network scan result.");return true;}for(const auto& ap:result.networks){if(ap.ssid.empty()||!safeText(ap.ssid,32)||!safeText(ap.bssid,17)||ap.bssid.size()!=17){networks_.clear();message("Invalid network scan result.");return true;}networks_.push_back(ap);}screen_=Screen::Networks;}
    else message(result.result==Result::Succeeded?"Device confirmed the operation.":result.result==Result::Cancelled?"Device confirmed cancellation and cleanup.":result.result==Result::Rejected?"Device rejected the operation.":"Operation failed; adapter confirmed settled cleanup.",bluetoothWorkflowContract(selected_)?Screen::ManagedList:Screen::Items);
    return true;
   }
  }
  if(selected_==Contract::BluetoothSelect&&!quarantined_){Snapshot challenge;if(read(selected_,challenge)&&validSnapshot(challenge,now_)&&challenge.challenge&&challenge.challengeGeneration==generation_&&challenge.challengeSequence==sequence_&&challenge.pairingCode.size()==6&&challenge.pairingCode.find_first_not_of("0123456789")==std::string::npos&&challenge.challenge!=bluetoothChallenge_){bluetoothChallenge_=challenge.challenge;pairingCode_=challenge.pairingCode;screen_=Screen::PairDialog;return true;}}
  if(now>=deadline_&&!cancelTried_){cancelTried_=true;cancel();return true;}
  return message_!=previous;
 }
};
}
