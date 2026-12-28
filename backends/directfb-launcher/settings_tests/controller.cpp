// SPDX-License-Identifier: MIT
// Offline tests: no vendor transport, network, stored PINs or graphics dependency.
#include "../native_settings_controller.hpp"
#include <cassert>
#include <iostream>
#include <set>
using namespace native_settings;
struct Mock {
 Snapshot state;int submitted=0,cancelled=0;bool accept=true,canCancel=true,emit=false;
 uint64_t generation=0,sequence=0;Contract last=Contract::Count;Completion completion;
 bool sawSecret=false;
 Mock(){state.available=true;state.qualified=true;state.revision=10;state.expires=20000;state.minimum=0;state.maximum=100;state.value=50;}
 Adapter adapter(){Adapter a;a.context=this;
  a.read=[](void* p,Contract,Snapshot& s){s=static_cast<Mock*>(p)->state;return true;};
  a.submit=[](void* p,const Request& r){auto& m=*static_cast<Mock*>(p);assert(validateRequest(r,m.state,1000));std::vector<Step> plan;assert(recipe(r,plan));/* PIN completion here is a synthetic oracle, not action success. */++m.submitted;m.last=r.id;m.generation=r.generation;m.sequence=r.sequence;m.sawSecret=r.secretSize!=0;for(const auto& step:plan)for(const auto& arg:step.arguments)assert(arg!="8765"&&arg!="testpass");return m.accept;};
  a.poll=[](void* p,uint64_t,uint64_t,Completion& c){auto& m=*static_cast<Mock*>(p);if(!m.emit)return false;c=m.completion;m.emit=false;return true;};
  a.cancel=[](void* p,uint64_t,uint64_t){auto& m=*static_cast<Mock*>(p);++m.cancelled;return m.canCancel;};return a;
 }
 void done(Result r,bool settled=true){completion=Completion();completion.generation=generation;completion.sequence=sequence;completion.result=r;completion.settled=settled;emit=true;}
};
struct Settle {Controller& ui;~Settle(){assert(ui.suspend());}};
static size_t find(const Controller& ui,const std::string& label){auto rows=ui.rows();for(size_t i=0;i<rows.size();++i)if(rows[i].label==label)return i;assert(false);return 0;}
static void open(Controller& ui,Category c,const std::string& label){ui.enter(1000);ui.activate(find(ui,categoryName(c)));ui.activate(find(ui,label));}
static void type(Controller& ui,const std::string& s){for(char c:s){auto n=ui.keyboard().find(c);assert(n!=std::string::npos);ui.activate(n);}ui.activate(ui.keyboardSize()-1);}
int main(){
 // All fixed IDs have one descriptor; destructive contracts never generate a recipe.
 std::set<unsigned> ids;for(const auto& d:descriptors())assert(ids.insert(unsigned(d.id)).second);assert(ids.size()==unsigned(Contract::Count));
 Request request;std::vector<Step> plan;for(auto id:{Contract::SoftwareUpdate,Contract::FactoryReset,Contract::ManualTune,Contract::AutoTune,Contract::ChangePin,Contract::Count}){request.id=id;assert(!recipe(request,plan));assert(plan.empty());}
 // Backend input is [1, private entered PIN], never [PIN, challenge].
 // This is a wire-shape check, not authentication or transport qualification.
 request=Request();request.id=Contract::PinConfirm;request.secret="8765";request.secretSize=4;request.challenge=123;
 assert(recipe(request,plan)&&plan.size()==1&&plan[0].type==StepType::SecretAction);
 assert(plan[0].arguments==std::vector<std::string>({"1"}));
 request.challenge=0;assert(!recipe(request,plan)&&plan.empty());
 assert(scanCancellationRecipe(Contract::NetworkScan,1,plan)&&plan.size()==1&&plan[0].integer==0);assert(!scanCancellationRecipe(Contract::WifiConnect,1,plan));assert(!scanCancellationRecipe(Contract::NetworkScan,0,plan));
 assert(ipv4("192.168.1.2"));assert(!ipv4("192.168.1.256"));assert(!ipv4("1.2.3"));assert(!ipv4("1.2.3.4x"));
 request=Request();request.id=Contract::WiredStatic;request.network.address="192.168.1.2";request.network.mask="255.255.255.0";request.network.gateway="192.168.1.1";request.network.dns1="192.168.1.1";request.network.dns2="0.0.0.0";
 assert(recipe(request,plan)&&plan.size()==7&&plan[5].integer==1&&plan[6].type==StepType::Action);request.network.mask="255.0.255.0";assert(!recipe(request,plan));
 request=Request();request.id=Contract::WifiConnect;request.network.ssid="test-ap";request.network.bssid="00:11:22:33:44:55";request.network.security=3;request.secret="testpass";request.secretSize=8;assert(recipe(request,plan)&&plan.size()==9);assert(plan[3].type==StepType::SecretString);request.network.security=7;assert(!recipe(request,plan));request.network.security=3;request.network.bssid="not-a-mac-address!";assert(!recipe(request,plan));
 request=Request();request.id=Contract::PictureMode;request.value=4;assert(recipe(request,plan));assert(plan.size()==1&&plan[0].type==StepType::Action&&plan[0].arguments==std::vector<std::string>({"4","1","1"}));
 {
  Controller ui;ui.enter(1000);assert(ui.rows().size()==9);
  for(unsigned c=0;c<9;++c){ui.activate(c);assert(!ui.rows().empty());ui.back();}
  open(ui,Category::Support,"Factory reset / reboot");assert(ui.screen()==Controller::Screen::Message);assert(ui.rows()[0].label.find("Prohibited")!=std::string::npos);
  open(ui,Category::Channels,"Manual tuning");assert(ui.screen()==Controller::Screen::TuneForm);ui.activate(3);assert(ui.rows()[0].label.find("disabled")!=std::string::npos);
  open(ui,Category::Parental,"Enter parental PIN");ui.activate(0);assert(!ui.editing());
 }
 {
  Mock m;Controller ui(m.adapter());Settle settle{ui};open(ui,Category::Sound,"Volume");assert(ui.screen()==Controller::Screen::Scalar);ui.adjust(1);assert(ui.rows()[0].value=="51");ui.activate(1);assert(ui.screen()==Controller::Screen::Confirm&&m.submitted==0);ui.activate(0);assert(m.submitted==1&&ui.pending());ui.activate(0);assert(m.submitted==1);
  assert(!ui.adapter(m.adapter()));m.done(Result::Succeeded);m.completion.sequence++;ui.tick(1100);assert(ui.pending());
  m.done(Result::Succeeded,false);ui.tick(1200);assert(ui.pending());
  m.done(Result::Succeeded);ui.tick(1300);assert(!ui.pending()&&ui.screen()==Controller::Screen::Message);
  open(ui,Category::Sound,"Volume");ui.activate(1);m.state.revision++;ui.activate(0);assert(m.submitted==1&&!ui.pending());
 }
 {
  Mock m;m.state.minimum=0;m.state.maximum=1;m.state.value=0;Controller ui(m.adapter());Settle settle{ui};open(ui,Category::Inputs,"HDMI-CEC control");assert(ui.screen()==Controller::Screen::Message); // Unlabelled enum is never guessed.
  m.state.choices={{0,"Off"},{1,"On"}};open(ui,Category::Inputs,"HDMI-CEC control");assert(ui.screen()==Controller::Screen::Scalar);ui.adjust(1);assert(ui.rows()[0].value=="On");
  ui.activate(1);m.state.qualified=false;ui.activate(0);assert(m.submitted==0&&!ui.pending());m.state.qualified=true;
  m.state.expires=900;open(ui,Category::Inputs,"HDMI-CEC control");assert(ui.screen()==Controller::Screen::Message);
 }
 {
  Mock m;m.canCancel=false;Controller ui(m.adapter());Settle settle{ui};open(ui,Category::Sound,"Volume");ui.activate(0);ui.activate(0);assert(ui.pending());ui.tick(122000);assert(ui.pending()&&m.cancelled==1);ui.tick(122001);assert(m.cancelled==1);ui.suspend();assert(ui.pending());ui.enter(122002);assert(ui.screen()==Controller::Screen::Pending);assert(!ui.adapter(m.adapter()));m.canCancel=true;ui.back();assert(!ui.pending());assert(ui.adapter(m.adapter()));
 }
 {
  Mock m;Controller ui(m.adapter());Settle settle{ui};open(ui,Category::Network,"Wireless setup");ui.activate(0);type(ui,"test-ap");ui.activate(1);type(ui,"00:11:22:33:44:55");ui.activate(3);ui.activate(2);for(char c:std::string("testpass"))ui.activate(ui.keyboard().find(c));assert(ui.editorDisplay()=="********");ui.activate(ui.keyboardSize()-1);assert(ui.rows()[2].value=="Entered");ui.activate(4);assert(ui.screen()==Controller::Screen::Confirm);ui.activate(0);assert(m.submitted==1&&m.last==Contract::WifiConnect&&m.sawSecret);ui.cancel();ui.enter(2000);ui.activate(find(ui,categoryName(Category::Network)));ui.activate(find(ui,"Wireless setup"));assert(ui.rows()[2].value=="Not entered");
 }
 {
  Mock m;Controller ui(m.adapter());Settle settle{ui};open(ui,Category::Network,"Ethernet (manual IPv4)");const char* fields[]={"192.168.1.2","255.255.255.0","192.168.1.1","192.168.1.1","0.0.0.0"};for(int i=0;i<5;++i){ui.activate(i);type(ui,fields[i]);}ui.activate(5);assert(m.submitted==0);ui.activate(0);assert(m.submitted==1&&m.last==Contract::WiredStatic);
 }
 {
  Mock m;Controller ui(m.adapter());Settle settle{ui};open(ui,Category::Network,"Find wireless networks");ui.activate(0);assert(ui.pending());m.done(Result::Succeeded);AccessPoint ap;ap.ssid="AP";ap.bssid="00:11:22:33:44:55";ap.security=3;ap.signal=60;m.completion.networks.push_back(ap);ui.tick(1100);assert(ui.screen()==Controller::Screen::Networks);ui.activate(0);assert(ui.rows()[0].value=="AP"&&ui.rows()[3].value=="WPA2 personal");
 }
 {
  Mock m;m.state.challenge=99;m.state.pinLength=4;Controller ui(m.adapter());Settle settle{ui};open(ui,Category::Parental,"Enter parental PIN");ui.activate(0);assert(ui.pinEditing());for(unsigned digit:{8,7,6,5})ui.typeDigit(digit);assert(ui.editorDisplay()=="****");ui.activate(ui.keyboardSize()-1);assert(ui.screen()==Controller::Screen::Confirm);ui.activate(0);assert(m.last==Contract::PinConfirm&&m.sawSecret);m.done(Result::Rejected);ui.tick(1100);assert(!ui.pending());
  open(ui,Category::Parental,"Enter parental PIN");ui.activate(0);for(unsigned digit:{8,7,6,5})ui.typeDigit(digit);ui.activate(ui.keyboardSize()-1);m.state.challenge++;ui.activate(0);assert(m.submitted==1&&!ui.pending());
  open(ui,Category::Parental,"Enter parental PIN");ui.activate(0);ui.typeDigit(8);ui.suspend();ui.enter(1200);assert(!ui.editing());
 }
 std::cout<<"settings contracts, native dialog states, IPv4/Wi-Fi recipes, masked secrets, challenge freshness, asynchronous correlation, cancellation quarantine and prohibited operations passed\n";
}
