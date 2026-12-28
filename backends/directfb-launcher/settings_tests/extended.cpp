// SPDX-License-Identifier: MIT
#include "../native_settings_controller.hpp"
#include <cassert>
#include <iostream>
using namespace native_settings;
struct Model {
 Snapshot state,grant;uint64_t generation=0,sequence=0;Contract last=Contract::Count;Completion event;
 int submissions=0,revocations=0,pairReplies=0;bool emit=false,canCancel=true;size_t secretSize=0;
 std::vector<Step> plan;
 Model(){state.available=state.qualified=true;state.revision=11;state.expires=20000;state.pinLength=4;state.challenge=123;grant=state;grant.authorization=0;}
 Adapter adapter(){Adapter a;a.context=this;
  a.read=[](void* p,Contract id,Snapshot& out){auto& m=*static_cast<Model*>(p);out=id==Contract::ChangePin?m.grant:m.state;return true;};
  a.submit=[](void* p,const Request& r){auto& m=*static_cast<Model*>(p);const auto& s=r.id==Contract::ChangePin?m.grant:m.state;assert(validateRequest(r,s,1000));/* PIN completion uses a synthetic oracle, never an empty action reply. */assert(recipe(r,m.plan,&s));m.generation=r.generation;m.sequence=r.sequence;m.last=r.id;m.secretSize=r.secretSize;++m.submissions;return true;};
  a.poll=[](void* p,uint64_t,uint64_t,Completion& out){auto& m=*static_cast<Model*>(p);if(!m.emit)return false;m.emit=false;out=m.event;return true;};
  a.cancel=[](void* p,uint64_t,uint64_t){return static_cast<Model*>(p)->canCancel;};
  a.revoke=[](void* p,uint64_t token){auto& m=*static_cast<Model*>(p);assert(token==m.grant.authorization);m.grant.authorization=0;++m.revocations;};
  a.pairChoice=[](void* p,uint64_t g,uint64_t q,uint64_t challenge,bool){auto& m=*static_cast<Model*>(p);if(g!=m.generation||q!=m.sequence||challenge!=m.state.challenge)return false;++m.pairReplies;return true;};return a;
 }
 void finish(Result result){event=Completion();event.generation=generation;event.sequence=sequence;event.result=result;event.settled=true;emit=true;}
 void authorize(){grant.authorization=456;grant.authorizedGeneration=generation;grant.authorizedSequence=sequence;finish(Result::Succeeded);}
};
struct Settled {Controller& ui;~Settled(){assert(ui.suspend());}};
static size_t row(const Controller& ui,const std::string& label){auto rows=ui.rows();for(size_t i=0;i<rows.size();++i)if(rows[i].label==label)return i;assert(false);return 0;}
static void open(Controller& ui,Category category,const std::string& label){ui.enter(1000);ui.activate(row(ui,categoryName(category)));ui.activate(row(ui,label));}
static void pin(Controller& ui,const char* digits){for(const char* p=digits;*p;++p)ui.typeDigit(unsigned(*p-'0'));ui.activate(ui.keyboardSize()-1);}
int main(){
 {
  Model m;m.state.inputSources={{"HDMI1","HDMI 1"},{"TV","Television"}};m.state.lockedSources={"APP123","TV"};Controller ui(m.adapter());Settled guard{ui};open(ui,Category::Inputs,"Input locks");ui.activate(0);assert(m.submissions==0);ui.activate(0);assert(m.last==Contract::InputLocks);assert(m.plan.size()==1&&m.plan[0].arguments[0]=="APP123,TV,HDMI1");m.finish(Result::Succeeded);ui.tick(1100);
  Request request;request.id=Contract::InputLocks;request.target="HDMI2";assert(!recipe(request,m.plan,&m.state));
 }
 {
  Model m;Controller ui(m.adapter());Settled guard{ui};open(ui,Category::Parental,"Change parental PIN");ui.activate(0);pin(ui,"1234");ui.activate(0);assert(m.last==Contract::PinConfirm);m.authorize();ui.tick(1100);assert(ui.title()=="Enter new parental PIN");pin(ui,"5678");assert(ui.title()=="Repeat new parental PIN");pin(ui,"5678");assert(ui.screen()==Controller::Screen::Confirm);ui.activate(0);assert(m.last==Contract::ChangePin&&m.secretSize==4&&m.revocations==1);assert(m.plan[0].type==StepType::SecretString);assert(std::string(m.plan[0].key)=="kilby.sl2.str.parental.lock.pin");assert(m.plan[0].arguments.empty());
 }
 {
  Model m;Controller ui(m.adapter());Settled guard{ui};open(ui,Category::Parental,"Change parental PIN");ui.activate(0);pin(ui,"1234");ui.activate(0);m.authorize();ui.tick(1100);pin(ui,"5678");pin(ui,"5679");assert(m.submissions==1&&m.revocations==1&&!ui.editing());
  open(ui,Category::Parental,"Change parental PIN");ui.activate(0);pin(ui,"1234");ui.activate(0);m.authorize();ui.tick(1200);assert(ui.suspend());assert(m.revocations==2);
 }
 {
  Model m;Controller ui(m.adapter());Settled guard{ui};open(ui,Category::Parental,"Change parental PIN");ui.activate(0);pin(ui,"1234");ui.activate(0);m.authorize();m.grant.authorizedSequence++;ui.tick(1100);assert(!ui.editing()&&m.submissions==1); // no UI-created grant
 }
 {
  Model m;BluetoothDevice device;device.address="00:11:22:33:44:55";device.label="Headphones";device.profile=4;device.state=0;m.state.bluetoothDevices.push_back(device);Controller ui(m.adapter());Settled guard{ui};open(ui,Category::Sound,"Bluetooth audio devices");ui.activate(3);ui.activate(0);ui.activate(0);assert(m.last==Contract::BluetoothSelect);assert(m.plan[0].arguments[0]==device.address);
  m.state.challenge=789;m.state.challengeGeneration=m.generation;m.state.challengeSequence=m.sequence;m.state.pairingCode="112233";ui.tick(1100);assert(ui.screen()==Controller::Screen::PairDialog&&ui.sensitive());ui.activate(1);assert(m.pairReplies==1);ui.tick(1200);assert(ui.screen()==Controller::Screen::Pending);m.finish(Result::Succeeded);ui.tick(1300);assert(!ui.pending());
  open(ui,Category::Sound,"Bluetooth audio devices");ui.activate(0);ui.activate(0);assert(m.last==Contract::Bluetooth);m.finish(Result::Succeeded);ui.tick(1400);assert(ui.screen()==Controller::Screen::ManagedList);
  m.state.bluetoothDevices[0].state=1;Request request;request.id=Contract::BluetoothDelete;request.target=device.address;request.expectedState=1;assert(recipe(request,m.plan,&m.state));m.state.bluetoothDevices[0].state=2;assert(!recipe(request,m.plan,&m.state));
  assert(operationCleanupRecipe(Contract::Bluetooth,true,m.plan)&&std::string(m.plan[0].key)=="kilby.sl2.action.bluetooth.search.stop");
 }
 {
  Model m;BluetoothDevice controller;controller.address="00:11:22:33:44:77";controller.label="Gamepad";controller.profile=7;controller.state=0;m.state.bluetoothDevices.push_back(controller);
  Controller ui(m.adapter());Settled guard{ui};ui.enter(1000);assert(ui.rows()[2].label=="Network"&&ui.rows()[3].label=="Bluetooth"&&ui.rows()[4].label=="Channels");ui.activate(row(ui,categoryName(Category::Bluetooth)));assert(ui.screen()==Controller::Screen::ManagedList);assert(ui.rows()[3].value=="Available");
  ui.activate(3);assert(ui.rows()[0].label=="Pair");ui.activate(0);ui.activate(0);assert(m.last==Contract::BluetoothSelect&&m.plan[0].arguments[0]==controller.address);
  m.state.bluetoothDevices[0].state=2;m.finish(Result::Succeeded);ui.tick(1100);assert(ui.screen()==Controller::Screen::ManagedList&&ui.rows()[3].value=="Connected");
  ui.activate(3);assert(ui.rows()[0].label=="Disconnect");ui.activate(0);ui.activate(0);assert(m.last==Contract::BluetoothSelect);m.state.bluetoothDevices[0].state=1;m.finish(Result::Succeeded);ui.tick(1200);assert(ui.rows()[3].value=="Paired");
  ui.activate(3);assert(ui.rows()[0].label=="Connect");ui.back();ui.back();assert(ui.screen()==Controller::Screen::Categories);
  Request request;request.id=Contract::BluetoothSelect;request.target=controller.address;request.expectedState=1;
  for(int profile:{1,2,3,4,5,7}){m.state.bluetoothDevices[0].profile=profile;assert(recipe(request,m.plan,&m.state));}
  for(int profile:{0,6,255}){m.state.bluetoothDevices[0].profile=profile;assert(!recipe(request,m.plan,&m.state));}
 }
 {
  Model m;BroadcastChannel channel;channel.uid="service-1";channel.label="Channel One";channel.standard=BroadcastStandard::DVB;m.state.channels.push_back(channel);Controller ui(m.adapter());Settled guard{ui};open(ui,Category::Channels,"Channel list / favourites");ui.activate(0);ui.activate(0);ui.activate(0);assert(m.last==Contract::ChannelAttributeSet);assert(m.plan[0].type==StepType::StringThenIntegers&&m.plan[0].integerArguments==std::vector<int>({16,1}));
  Request request;request.id=Contract::ChannelAttributeSet;request.target=channel.uid;request.attribute=ChannelAttribute::Favourite;assert(!recipe(request,m.plan,&m.state));m.state.channels[0].standard=BroadcastStandard::ATSC;assert(recipe(request,m.plan,&m.state)&&m.plan[0].integerArguments[0]==0);
 }
 {
  Model m;m.state.tunerProfile=TunerProfile::AustralianDvbt;m.state.country="AUS";m.state.tunerSource=11;m.state.tuningChannels={{"28","Channel 28"},{"29","Channel 29"}};Controller ui(m.adapter());Settled guard{ui};open(ui,Category::Channels,"Manual tuning");ui.adjust(1);ui.activate(2);ui.activate(0);assert(m.last==Contract::ManualTune);assert(m.plan.front().type==StepType::SourceAdmission);assert(m.plan[1].arguments==std::vector<std::string>({"11","-1","200"}));assert(m.plan[4].arguments[0]=="29");assert(m.plan.back().arguments==std::vector<std::string>({"1"}));m.canCancel=false;assert(!ui.suspend()&&ui.pending());m.canCancel=true;assert(ui.suspend());
  open(ui,Category::Channels,"Automatic tuning");ui.activate(1);ui.activate(0);assert(m.plan.back().arguments==std::vector<std::string>({"0","0","0"}));
  std::vector<Step> cleanup;assert(operationCleanupRecipe(Contract::ManualTune,true,cleanup));assert(std::string(cleanup[0].key)=="kilby.sl2.action.channel.search.stop");assert(cleanup[1].type==StepType::AwaitScanStopped);assert(std::string(cleanup[2].key)=="kilby.sl2.action.channel.search.finish");assert(cleanup[3].type==StepType::AwaitScanFinished);
  Request request;request.id=Contract::AutoTune;request.tunerProfile=TunerProfile::AustralianDvbt;m.state.country="GBR";assert(!recipe(request,cleanup,&m.state));
 }
 {
  Model m;Request request;request.id=Contract::WifiConnect;request.generation=1;request.sequence=1;request.revision=m.state.revision;request.network.ssid="AP";request.network.bssid="00:11:22:33:44:55";request.network.security=9;request.secret="password";request.secretSize=8;assert(!validateRequest(request,m.state,1000));m.state.securityModes={9};assert(validateRequest(request,m.state,1000)&&recipe(request,m.plan,&m.state));assert(m.plan[5].integer==4);request.network.security=7;assert(!recipe(request,m.plan,&m.state));request.network.security=1;request.secretSize=5;assert(recipe(request,m.plan,&m.state));request.secretSize=6;assert(!recipe(request,m.plan,&m.state));
 }
 std::cout<<"extended settings: source locks, scoped PIN change/revocation, Bluetooth pairing/discovery, channel attributes, Australian DVB-T staged recipes/cleanup and security qualification passed\n";
}
