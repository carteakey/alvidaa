/* MIT. Host-only native app configuration regressions. */
#include "shell.hpp"
#include "vendor/picojson.h"
#include <cassert>
#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
using namespace alvidaa;
using J=picojson::value;using A=picojson::array;
static int failure=0;
extern "C" int __real_fsync(int);
extern "C" int __real_renameat(int,const char*,int,const char*);
extern "C" ssize_t __real_write(int,const void*,size_t);
extern "C" int __wrap_fsync(int fd){struct stat s;assert(!fstat(fd,&s));if((failure==2&&S_ISREG(s.st_mode))||(failure==4&&S_ISDIR(s.st_mode))){errno=EIO;return -1;}return __real_fsync(fd);}
extern "C" int __wrap_renameat(int a,const char* b,int c,const char* d){if(failure==3){errno=EIO;return -1;}return __real_renameat(a,b,c,d);}
extern "C" ssize_t __wrap_write(int fd,const void* data,size_t n){if(failure==1){errno=ENOSPC;return -1;}return __real_write(fd,data,n);}
static const char* catalog=R"({"apps":[{"id":"a","name":"Alpha"},{"id":"b","name":"Beta"},{"id":"c","name":"Gamma"},{"id":"206","name":"Stock Home"}],"inputs":[{"id":"9","name":"HDMI"}]})";
struct Fixture{
 int assets,state;std::string path,spoken;uint64_t now=10;std::unique_ptr<Shell> ui;
 Fixture(const char* a,const char* base,int test,const std::string& initial="{}"):path(std::string(base)+"/case-"+std::to_string(test)){
  assert(!mkdir(path.c_str(),0700));assets=open(a,O_RDONLY|O_DIRECTORY);state=open(path.c_str(),O_RDONLY|O_DIRECTORY);assert(assets>=0&&state>=0);
  int fd=openat(state,"alvidaa-prefs.json",O_WRONLY|O_CREAT|O_EXCL,0600);assert(fd>=0);assert(write(fd,initial.data(),initial.size())==ssize_t(initial.size()));close(fd);restart();
 }
 ~Fixture(){ui.reset();close(assets);close(state);}
 void restart(){ui.reset();Hooks hooks;hooks.context=this;hooks.announce=[](void* p,const std::string& text){static_cast<Fixture*>(p)->spoken=text;};ui.reset(new Shell(assets,state,hooks));assert(ui->catalog(catalog));}
 void key(Key k,int count=1){while(count--){now+=2;assert(ui->key(k,true,now));ui->key(k,false,now+1);}}
 void root(){key(Home);key(Down);key(Right,8);key(Select);}
 void groups(){root();for(int i=0;i<20&&spoken.find("App groups ")!=0;++i)key(Down);assert(spoken.find("App groups ")==0);key(Select);assert(page()==8);}
 void apps(){root();key(Down);key(Select);assert(page()==4);}
 int page(){return int(status().get("page").get<double>());}
 J status(){J v;assert(picojson::parse(v,ui->status()).empty());return v;}
 std::string bytes(){std::ifstream f(path+"/alvidaa-prefs.json");return std::string(std::istreambuf_iterator<char>(f),{});}
 J prefs(){J v;assert(picojson::parse(v,bytes()).empty());return v;}
 A savedGroups(){return prefs().get("alvidaa_groups").get<A>();}
 void done(){key(Down,6);key(Right,3);key(Select);}
 void create(){key(Select);assert(page()==6);key(Select);done();}
 void detail(){key(Down);key(Select);assert(page()==9);}
 void members(){key(Down);key(Select);assert(page()==10);}
 void draw(){assert(ui->render());}
};
int main(int argc,char** argv){assert(argc==3);int count=0;
 {Fixture f(argv[1],argv[2],++count);f.groups();f.draw();std::string before=f.bytes();f.key(Select);f.key(Select);f.key(Back);assert(f.bytes()==before&&f.page()==8);f.create();assert(f.savedGroups().size()==1&&f.savedGroups()[0].get("name").get<std::string>()=="A");f.detail();f.draw();f.key(Select);f.key(Down,6);f.key(Right,2);f.key(Select);f.key(Up,6);f.key(Select);f.done();assert(f.savedGroups()[0].get("name").get<std::string>()=="C");f.members();f.draw();f.key(Select);f.key(Down);f.key(Select);A ids=f.savedGroups()[0].get("apps").get<A>();assert(ids.size()==2&&ids[0].get<std::string>()=="a"&&ids[1].get<std::string>()=="b");f.key(Select);assert(f.savedGroups()[0].get("apps").get<A>().size()==1);f.key(Back);assert(f.spoken=="Members ");f.key(Down);f.key(Select);f.draw();before=f.bytes();f.key(Back);assert(f.bytes()==before);f.key(Select);f.key(Select);assert(f.page()==9&&f.bytes()==before);f.key(Select);f.key(Down);f.key(Select);assert(f.savedGroups().empty()&&f.page()==8);}
 std::cout<<"1 CRUD, keyboard, membership, delete confirmation and Back focus passed\n";
 {Fixture f(argv[1],argv[2],++count,R"({"alvidaa_groups":[{"name":"First","apps":["b","a","b","gone"]},{"name":"Second","apps":["a","c"]}]})");f.key(Down);f.key(Select);assert(f.spoken=="Beta");f.key(Right);assert(f.spoken=="Alpha");f.key(Right);assert(f.spoken=="Alpha");f.key(Down);assert(f.spoken=="Gamma");f.groups();f.detail();f.members();f.key(Select);assert(f.savedGroups()[0].get("apps").get<A>().size()==3);f.key(Down);f.key(Select);A ids=f.savedGroups()[0].get("apps").get<A>();assert(ids.size()==1&&ids[0].get<std::string>()=="gone");f.key(Down,20);assert(f.spoken=="gone Member");f.key(Select);assert(f.savedGroups()[0].get("apps").get<A>().empty());f.restart();assert(f.savedGroups().size()==2&&f.savedGroups()[1].get("name").get<std::string>()=="Second");}
 std::cout<<"2 Existing ordering/dedup, stale membership removal and restart passed\n";
 {Fixture f(argv[1],argv[2],++count,R"({"alvidaa_only_apps":["Alpha"],"alvidaa_hidden_apps":["a","ALPHA","b"]})");f.apps();assert(f.spoken=="Alpha Shown");std::string before=f.bytes();f.key(Select);assert(f.bytes()==before&&f.status().get("apps").get<double>()==1);assert(f.status().get("toast").get<std::string>().find("clear it")!=std::string::npos);f.key(Down);assert(f.spoken=="Beta Hidden");f.key(Select);assert(f.bytes()==before);f.key(Back);f.key(Down,3);f.key(Select);assert(f.prefs().get("alvidaa_only_apps").get<A>().empty());assert(f.status().get("apps").get<double>()==1);f.apps();assert(f.spoken=="Gamma Shown");f.key(Down);assert(f.spoken=="Alpha Hidden");f.key(Select);assert(f.spoken=="Alpha Shown"&&f.status().get("apps").get<double>()==2);f.restart();assert(f.status().get("apps").get<double>()==2);}
 std::cout<<"3 Effective only-list precedence, no ineffective writes and explicit clearing passed\n";
 for(int fault=0;fault<=4;++fault){Fixture f(argv[1],argv[2],++count);f.groups();f.key(Select);f.key(Select);std::string before=f.bytes();int fd=-1;if(!fault){std::string name=".alvidaa-prefs."+std::to_string(getpid());fd=openat(f.state,name.c_str(),O_CREAT|O_EXCL|O_WRONLY,0600);assert(fd>=0);}failure=fault;f.done();failure=0;if(fault==4){assert(f.page()==8&&f.savedGroups().size()==1);assert(f.status().get("toast").get<std::string>().find("durability uncertain")!=std::string::npos);f.restart();assert(f.savedGroups().size()==1);}else{assert(f.page()==6&&f.bytes()==before);if(fd>=0){close(fd);std::string name=".alvidaa-prefs."+std::to_string(getpid());assert(!unlinkat(f.state,name.c_str(),0));}f.key(Select);assert(f.page()==8&&f.savedGroups().size()==1);f.restart();assert(f.savedGroups().size()==1);}}
 std::cout<<"4-8 Conflict, write, file sync, rename rollback; post-rename durability uncertainty passed\n";
 {Fixture f(argv[1],argv[2],++count);f.groups();f.key(Select);f.done();assert(f.page()==6&&f.prefs().get("alvidaa_groups").is<picojson::null>());f.key(Up,6);f.key(Left,3);f.key(Select,90);f.done();assert(f.savedGroups()[0].get("name").get<std::string>().size()==80);f.restart();f.groups();f.detail();f.key(Select);f.key(Select);std::string before=f.bytes();f.key(Home);assert(f.bytes()==before);f.groups();f.detail();f.members();assert(f.ui->catalog(R"({"apps":[],"inputs":[]})"));f.draw();f.key(Back);f.key(Back);assert(f.page()==8);}
 std::cout<<"9 Empty/bounded names, Home cancel and catalog removal passed\n";
 {std::string initial="{\"alvidaa_groups\":[";for(int i=0;i<32;++i){if(i)initial+=",";initial+="{\"name\":\"G\",\"apps\":[]}";}initial+="]}";Fixture f(argv[1],argv[2],++count,initial);f.groups();std::string before=f.bytes();f.key(Select);assert(f.page()==8&&f.bytes()==before);assert(f.status().get("toast").get<std::string>()=="Groups are full");}
 std::cout<<"10 Group count bound passed\n";
 {Fixture f(argv[1],argv[2],++count,R"({"alvidaa_groups":[{"name":"Original","apps":["a"]}]})");f.groups();f.detail();std::string before=f.bytes();f.key(Select);f.key(Select);failure=3;f.done();failure=0;assert(f.page()==6&&f.bytes()==before);f.key(Back);f.members();failure=1;f.key(Select);failure=0;assert(f.bytes()==before);f.key(Down);f.key(Up);assert(f.spoken=="Alpha Member");f.key(Back);f.key(Down);f.key(Select);f.key(Down);failure=2;f.key(Select);failure=0;assert(f.page()==11&&f.bytes()==before);f.key(Back);f.restart();assert(f.savedGroups()[0].get("name").get<std::string>()=="Original");}
 std::cout<<"11 Rename, membership and deletion precommit failures preserve state passed\n";
 {std::string initial="{\"alvidaa_groups\":[{\"name\":\"Full\",\"apps\":[";for(int i=0;i<128;++i){if(i)initial+=",";initial+="\"missing"+std::to_string(i)+"\"";}initial+="]}]}";Fixture f(argv[1],argv[2],++count,initial);f.groups();f.detail();f.members();std::string before=f.bytes();f.key(Select);assert(f.bytes()==before&&f.status().get("toast").get<std::string>()=="Group membership is full");f.key(Down,150);f.key(Select);assert(f.savedGroups()[0].get("apps").get<A>().size()==127);f.key(Up,150);f.key(Select);A members=f.savedGroups()[0].get("apps").get<A>();assert(members.size()==128&&members.back().get<std::string>()=="a");}
 std::cout<<"12 Membership limit, stale-row traversal and append order passed\n";
 {Fixture f(argv[1],argv[2],++count,R"({"alvidaa_only_apps":["removed"]})");assert(f.status().get("apps").get<double>()==0);f.apps();assert(f.spoken=="Alpha Hidden");std::string before=f.bytes();f.key(Select);assert(f.bytes()==before);f.restart();assert(f.status().get("apps").get<double>()==0);}
 std::cout<<"13 Stale only-list remains restrictive across restart passed\n";
 {Fixture f(argv[1],argv[2],++count);f.groups();f.create();f.detail();f.key(Select);f.key(Select);std::string before=f.bytes();assert(f.ui->saveView(f.state));f.key(Home);assert(f.ui->restoreView(f.state));assert(f.page()==8&&f.bytes()==before);f.key(Select);assert(f.page()==6);f.key(Back);assert(f.page()==8&&f.bytes()==before);f.key(Select);f.key(Select,80);f.key(Home);assert(f.ui->saveView(f.state));assert(f.ui->restoreView(f.state));assert(f.page()==0&&f.bytes()==before);}
 std::cout<<"14 Group view checkpoint and Home return abandon drafts without writes passed\n";
 {Fixture f(argv[1],argv[2],++count,R"({"alvidaa_groups":[{"name":"Group","apps":[]}]})");f.groups();f.detail();f.members();f.key(Down);assert(f.spoken=="Beta Not a member");assert(f.ui->catalog(R"({"apps":[{"id":"b","name":"Beta"},{"id":"a","name":"Alpha"},{"id":"c","name":"Gamma"}],"inputs":[]})"));f.key(Select);A members=f.savedGroups()[0].get("apps").get<A>();assert(members.size()==1&&members[0].get<std::string>()=="b");}
 std::cout<<"15 Catalog reorder preserves the selected membership identity passed\n";
 {Fixture f(argv[1],argv[2],++count);f.apps();f.key(Down);assert(f.ui->catalog(R"({"apps":[{"id":"b","name":"Beta"},{"id":"a","name":"Alpha"}],"inputs":[]})"));f.key(Select);A hidden=f.prefs().get("alvidaa_hidden_apps").get<A>();assert(hidden.size()==1&&hidden[0].get<std::string>()=="b");}
 std::cout<<"16 Catalog reorder preserves visibility-edit identity passed\n";
 {Fixture f(argv[1],argv[2],++count,R"({"alvidaa_hidden_apps":["a","c","z"]})");assert(f.ui->catalog(R"({"apps":[{"id":"z","name":"zeta"},{"id":"c","name":"Gamma"},{"id":"b","name":"Beta"},{"id":"a","name":"alpha"}],"inputs":[]})"));f.apps();assert(f.spoken=="Beta Shown");f.key(Down);assert(f.spoken=="alpha Hidden");f.key(Down);assert(f.spoken=="Gamma Hidden");f.key(Select);assert(f.spoken=="Gamma Shown");f.key(Select);assert(f.spoken=="Gamma Hidden");f.key(Down);assert(f.spoken=="zeta Hidden");}
 std::cout<<"Shown apps first, alphabetical hidden apps and stable toggle focus passed\n";
 {Fixture f(argv[1],argv[2],++count,R"({"alvidaa_groups":[{"name":"Group","apps":["b"]}]})");f.groups();f.detail();f.members();f.key(Down);assert(f.ui->catalog(R"({"apps":[{"id":"a","name":"Alpha"},{"id":"c","name":"Gamma"}],"inputs":[]})"));f.key(Select);assert(f.savedGroups()[0].get("apps").get<A>().empty());}
 std::cout<<"17 Removed app retains focus in the saved-membership rows passed\n";
 {std::string init=R"({"alvidaa_groups":[{"name":"Stream","apps":[)";std::string cat=R"({"apps":[)";
  for(int i=0;i<10;++i){if(i){init+=",";cat+=",";}init+="\"g"+std::to_string(i)+"\"";cat+="{\"id\":\"g"+std::to_string(i)+"\",\"name\":\"G"+std::to_string(i)+"\"}";}
  init+=R"(]}]})";
  for(int i=0;i<10;++i){cat+=",{\"id\":\"o"+std::to_string(i)+"\",\"name\":\"O"+std::to_string(i)+"\"}";}
  cat+=R"(],"inputs":[{"id":"9","name":"HDMI"}]})";
  Fixture f(argv[1],argv[2],++count,init);assert(f.ui->catalog(cat));
  f.key(Down);f.key(Select);assert(f.page()==2&&f.spoken=="G0");
  f.key(Right,6);assert(f.spoken=="G6");f.key(Right);assert(f.spoken=="G7");f.key(Left);assert(f.spoken=="G6");
  f.key(Down);assert(f.spoken=="G9");f.key(Right);assert(f.spoken=="G9");
  f.key(Up);assert(f.spoken=="G2");
  f.key(Down);assert(f.spoken=="G9");
  f.key(Down);assert(f.spoken=="O2");
  f.key(Right,4);assert(f.spoken=="O6");
  f.key(Up);assert(f.spoken=="G9");
  f.key(Down);assert(f.spoken=="O2");
  f.key(Down);assert(f.spoken=="O9");
  f.key(Down);assert(f.spoken=="O9");
  f.key(Up);assert(f.spoken=="O2");
  f.key(Up);assert(f.spoken=="G9");
  f.key(Up);assert(f.spoken=="G2");
  f.key(Up);assert(f.spoken=="G2");
 }
 std::cout<<"18 Multi-row group navigation within and across groups passed\n";
 std::cout<<count<<" native app configuration scenarios passed\n";
}
