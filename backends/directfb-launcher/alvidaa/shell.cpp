/* MIT. Native port of the MIT alvidaa design; see reference/LICENSE. */
#include "shell.hpp"
#include "../native_hotkeys.hpp"
#include "../native_settings_controller.hpp"
#define PICOJSON_USE_LOCALE 0
#include "vendor/picojson.h"
extern "C" {
#include "../fmtv/raster.h"
}
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <set>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
namespace alvidaa {
namespace {
using J=picojson::value;using O=picojson::object;using A=picojson::array;
const J nil;
const J& field(const J& v,const std::string& k){if(!v.is<O>())return nil;auto i=v.get<O>().find(k);return i==v.get<O>().end()?nil:i->second;}
std::string str(const J& v,const std::string& k,const std::string& fallback=""){const J& s=field(v,k);return s.is<std::string>()?s.get<std::string>():fallback;}
bool boolean(const J& v,const std::string& k,bool fallback=false){const J& x=field(v,k);return x.is<bool>()?x.get<bool>():fallback;}
double number(const J& v,const std::string& k,double fallback=0){const J& x=field(v,k);return x.is<double>()&&std::isfinite(x.get<double>())?x.get<double>():fallback;}
A array(const J& v,const std::string& k){const J& x=field(v,k);return x.is<A>()?x.get<A>():A();}
std::string lower(std::string s){for(char& c:s)if(c>='A'&&c<='Z')c+=32;return s;}
std::string trim(const std::string& s){auto a=s.find_first_not_of(" \t\r\n"),b=s.find_last_not_of(" \t\r\n");return a==std::string::npos?"":std::string(s.data()+a,b-a+1);}
bool utf8(const std::string& s){for(size_t i=0;i<s.size();){unsigned c=(unsigned char)s[i++],n=0,v=0,min=0;if(c<128){if(c==0)return false;continue;}if(c>=194&&c<=223){n=1;v=c&31;min=128;}else if(c>=224&&c<=239){n=2;v=c&15;min=2048;}else if(c>=240&&c<=244){n=3;v=c&7;min=65536;}else return false;if(i+n>s.size())return false;while(n--){c=(unsigned char)s[i++];if((c&192)!=128)return false;v=v*64+(c&63);}if(v<min||v>0x10ffff||(v>=0xd800&&v<=0xdfff))return false;}return true;}
void validateStrings(const J& v){if(v.is<std::string>()&&!utf8(v.get<std::string>()))throw std::runtime_error("invalid decoded UTF8");if(v.is<A>())for(const J& item:v.get<A>())validateStrings(item);if(v.is<O>())for(const auto& item:v.get<O>()){if(!utf8(item.first))throw std::runtime_error("invalid JSON key");validateStrings(item.second);}}
J parse(const std::string& s){if(s.empty()||s.size()>131072||!utf8(s))throw std::runtime_error("invalid JSON size/UTF8");int depth=0;bool quote=false,escape=false;for(char c:s){if(quote){if(escape)escape=false;else if(c=='\\')escape=true;else if(c=='"')quote=false;}else if(c=='"')quote=true;else if(c=='{'||c=='['){if(++depth>24)throw std::runtime_error("JSON depth");}else if(c=='}'||c==']'){if(--depth<0)throw std::runtime_error("JSON balance");}}J v;auto at=s.begin();std::string error=picojson::parse(v,at,s.end());while(at!=s.end()&&(*at==' '||*at=='\n'||*at=='\r'||*at=='\t'))++at;if(!error.empty()||at!=s.end()||!v.is<O>())throw std::runtime_error("invalid JSON object");validateStrings(v);return v;}
int ownedDirectory(int fd,bool state){struct stat s;if(fstat(fd,&s)||!S_ISDIR(s.st_mode)||(s.st_uid!=0&&s.st_uid!=geteuid())||(s.st_mode&0022)||(state&&(s.st_uid!=geteuid()||(s.st_mode&0077))))throw std::runtime_error("unsafe native UI directory");int copy=fcntl(fd,F_DUPFD_CLOEXEC,3);if(copy<0)throw std::runtime_error("duplicate directory");return copy;}
std::string readFile(int dir,const char *name,bool optional){int fd=openat(dir,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);if(fd<0){if(optional&&errno==ENOENT)return "";throw std::runtime_error("open native UI data");}struct stat s;bool ok=!fstat(fd,&s)&&S_ISREG(s.st_mode)&&s.st_nlink==1&&(s.st_uid==0||s.st_uid==geteuid())&&!(s.st_mode&0022)&&s.st_size>=0&&s.st_size<=131072;std::string out;if(ok){out.resize(size_t(s.st_size));size_t n=0;while(n<out.size()){ssize_t r=read(fd,&out[n],out.size()-n);if(r<0&&errno==EINTR)continue;if(r<=0){ok=false;break;}n+=size_t(r);}struct stat after;if(fstat(fd,&after)||after.st_size!=s.st_size||after.st_mtim.tv_sec!=s.st_mtim.tv_sec||after.st_mtim.tv_nsec!=s.st_mtim.tv_nsec)ok=false;}close(fd);if(!ok)throw std::runtime_error("unsafe native UI data");return out;}
struct DurabilityUncertain:std::runtime_error{DurabilityUncertain():std::runtime_error("preference directory sync failed") {}};
void atomicFile(int dir,const std::string& body,const char *target="alvidaa-prefs.json"){std::string name=".alvidaa-prefs."+std::to_string(getpid());int fd=openat(dir,name.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);if(fd<0)throw std::runtime_error("preference write conflict");bool ok=true;size_t n=0;while(n<body.size()){ssize_t r=write(fd,body.data()+n,body.size()-n);if(r<0&&errno==EINTR)continue;if(r<=0){ok=false;break;}n+=size_t(r);}if(fsync(fd))ok=false;close(fd);if(ok&&renameat(dir,name.c_str(),dir,target))ok=false;if(!ok){unlinkat(dir,name.c_str(),0);throw std::runtime_error("preference save failed");}if(fsync(dir))throw DurabilityUncertain();}
J defaults(){return J(O{{"alvidaa_hidden_apps",J(A())},{"alvidaa_only_apps",J(A())},{"alvidaa_hidden_inputs",J(A())},{"alvidaa_input_order",J(A())},{"alvidaa_boot_input",J("")},{"alvidaa_wallpaper",J("fjord")},{"alvidaa_custom_names",J(O())},{"alvidaa_last_used",J("")},{"alvidaa_auto_switch",J(false)},{"alvidaa_idle_minutes",J(0.0)},{"alvidaa_clock_12h",J(false)},{"alvidaa_recent_order",J(true)},{"alvidaa_recent",J(O())},{"alvidaa_favorites",J(A())},{"alvidaa_groups",J(A())}});}
void validatePrefs(const J& p){if(!p.is<O>())throw std::runtime_error("preferences object");for(const auto& x:p.get<O>()){const std::string& k=x.first;const J& v=x.second;if(k=="alvidaa_hidden_apps"||k=="alvidaa_only_apps"||k=="alvidaa_favorites"||k=="alvidaa_hidden_inputs"||k=="alvidaa_input_order"){if(!v.is<A>()||v.get<A>().size()>(k=="alvidaa_favorites"?5u:128u))throw std::runtime_error("preference list");for(const J& item:v.get<A>())if(!item.is<std::string>()||item.get<std::string>().size()>120)throw std::runtime_error("preference id");}else if(k=="alvidaa_auto_switch"||k=="alvidaa_recent_order"||k=="alvidaa_clock_12h"){if(!v.is<bool>())throw std::runtime_error("preference boolean");}else if(k=="alvidaa_idle_minutes"){if(!v.is<double>()||(v.get<double>()!=0&&v.get<double>()!=1&&v.get<double>()!=5&&v.get<double>()!=15))throw std::runtime_error("idle preference");}else if(k=="alvidaa_wallpaper"){if(!v.is<std::string>())throw std::runtime_error("wallpaper preference");const std::string& w=v.get<std::string>();if(!w.empty()&&w!="fjord"&&w!="waves"&&w!="minimal")throw std::runtime_error("wallpaper preference");}else if(k=="alvidaa_boot_input"){if(!v.is<std::string>()||v.get<std::string>().size()>120)throw std::runtime_error("boot input preference");}else if(k=="alvidaa_custom_names"||k=="alvidaa_recent"){if(!v.is<O>()||v.get<O>().size()>128)throw std::runtime_error("preference map");for(const auto& a:v.get<O>()){if(a.first.size()>120)throw std::runtime_error("preference key");if(k=="alvidaa_custom_names"){if(!a.second.is<std::string>()||a.second.get<std::string>().size()>96)throw std::runtime_error("custom name");}else if(!a.second.is<double>()||!std::isfinite(a.second.get<double>())||a.second.get<double>()<0)throw std::runtime_error("recent timestamp");}}else if(k=="alvidaa_last_used"){if(!v.is<picojson::null>()&&!v.is<std::string>()&&!v.is<double>())throw std::runtime_error("last input");}else if(k=="alvidaa_groups"){if(!v.is<A>()||v.get<A>().size()>32)throw std::runtime_error("groups");for(const J& g:v.get<A>()){if(str(g,"name").empty()||str(g,"name").size()>80||!field(g,"apps").is<A>()||array(g,"apps").size()>128)throw std::runtime_error("group");for(const J& id:array(g,"apps"))if(!id.is<std::string>()||id.get<std::string>().size()>80)throw std::runtime_error("group app");}}else throw std::runtime_error("unknown preference");}}
std::string initial(const std::string& s){if(s.empty())return "";unsigned c=(unsigned char)s[0];return s.substr(0,c<128?1:c<224?2:c<240?3:4);}
int clamp(int i,size_t n){return std::max(0,std::min(i,int(n)-1));}
std::string prefix(const std::string& s,size_t chars){size_t i=0,n=0;while(i<s.size()&&n<chars){unsigned c=(unsigned char)s[i];i+=c<128?1:c<224?2:c<240?3:4;++n;}return s.substr(0,i);}
size_t characters(const std::string& s){return size_t(std::count_if(s.begin(),s.end(),[](unsigned char c){return (c&192)!=128;}));}
std::string clipped(const std::string& s,size_t chars){std::string out=prefix(s,chars);return out.size()<s.size()?out+"…":out;}
uint32_t alpha(uint32_t c,double a){return (c&0xffffff)|(uint32_t(std::max(0.0,std::min(255.0,double(c>>24)*a)))<<24);}
uint32_t brand(const std::string& s){std::string n=lower(s);const std::pair<const char*,uint32_t> b[]={{"netflix",0xffb20710},{"youtube",0xffc4302b},{"prime",0xff17689c},{"amazon",0xff17689c},{"disney",0xff113ccf},{"spotify",0xff1db954},{"plex",0xffe5a00d},{"apple",0xff1d1d1f},{"hulu",0xff1ce783},{"max",0xff5b2c8d},{"paramount",0xff0064ff},{"browser",0xff3b82f6}};for(auto v:b)if(n.find(v.first)!=std::string::npos)return v.second;uint32_t h=0;for(unsigned char c:n)h=h*31+c;return 0xff000000|((48+h%80)<<16)|((48+(h/97)%80)<<8)|(64+(h/7919)%96);}
bool isWordChar(char c){return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_';}
bool hasSub(const std::string& s,const char* k){return s.find(k)!=std::string::npos;}
bool hasWord(const std::string& s,const char* k){size_t len=std::strlen(k),pos=0;while((pos=s.find(k,pos))!=std::string::npos){bool left=pos==0||!isWordChar(s[pos-1]);bool right=pos+len>=s.size()||!isWordChar(s[pos+len]);if(left&&right)return true;++pos;}return false;}
bool hasSpaced(const std::string& s,const char* a,const char* b){size_t al=std::strlen(a),bl=std::strlen(b),pos=0;while((pos=s.find(a,pos))!=std::string::npos){size_t p=pos+al;while(p<s.size()&&(s[p]==' '||s[p]=='\t'))++p;if(p+bl<=s.size()&&s.compare(p,bl,b)==0)return true;++pos;}return false;}
bool hasAft(const std::string& s){size_t pos=0;while((pos=s.find("aft",pos))!=std::string::npos){if(pos==0||!isWordChar(s[pos-1])){size_t p=pos+3,n=0;while(p<s.size()&&((s[p]>='a'&&s[p]<='z')||(s[p]>='0'&&s[p]<='9'))){++p;++n;}if(n>=1&&n<=4&&(p>=s.size()||!isWordChar(s[p])))return true;}++pos;}return false;}
// Matches tools/launcher-host/device-art.cjs VISUAL_RULES without pulling std::regex into ARMv7 ABI.
std::string matchHwAsset(const std::string& name){
 const std::string s=lower(trim(name));if(s.empty())return "";
 if(hasSub(s,"playstation")||hasWord(s,"ps5")||hasWord(s,"ps4")||hasWord(s,"ps3")||hasSpaced(s,"sony","ps"))return "ps5";
 if(hasSub(s,"nintendo")||hasWord(s,"switch"))return "switch";
 if(hasSub(s,"xbox")||hasSub(s,"gamepad")||hasSub(s,"controller"))return "xbox";
 if(hasSpaced(s,"apple","tv")||hasSub(s,"appletv")||hasSub(s,"airplay")||hasSub(s,"shield"))return "apple-tv";
 if(hasSpaced(s,"fire","tv")||hasSpaced(s,"fire","stick")||hasSpaced(s,"amazon","fire")||hasAft(s)||hasSub(s,"chromecast")||hasSub(s,"roku")||hasSub(s,"streaming")||hasSub(s,"stick")||hasSub(s,"dongle"))return "fire-tv";
 if(hasSpaced(s,"screen","shar")||hasSub(s,"miracast")||hasSpaced(s,"smart","view")||hasSpaced(s,"wireless","display")||hasSub(s,"mirror")||hasWord(s,"cast"))return "screen-share";
 if(hasSpaced(s,"music","shar")||hasSub(s,"bluetooth")||hasSub(s,"soundbar")||hasSub(s,"speaker")||hasSub(s,"audio")||hasWord(s,"earc")||hasWord(s,"arc")||hasSub(s,"optical")||hasSub(s,"spdif"))return "audio";
 if(hasSub(s,"steam")||hasSpaced(s,"mini","pc")||hasWord(s,"mac")||hasSub(s,"desktop")||hasSub(s,"computer")||hasWord(s,"pc")||hasSub(s,"laptop"))return "pc";
 if(hasSub(s,"blu-ray")||hasSub(s,"bluray")||hasSub(s,"dvd")||hasSub(s,"disc")||hasSub(s,"player"))return "disc";
 if(hasWord(s,"usb")||hasWord(s,"media")||hasSub(s,"flash")||hasSub(s,"drive")||hasSub(s,"storage")||hasSub(s,"external"))return "usb";
 if(hasWord(s,"av")||hasWord(s,"avs")||hasSub(s,"composite")||hasSub(s,"component")||hasWord(s,"rca")||hasSub(s,"scart")||hasSub(s,"analog"))return "av";
 if(hasWord(s,"tv")||hasSub(s,"television")||hasSub(s,"antenna")||hasSub(s,"cable")||hasSub(s,"satellite")||hasSub(s,"tuner")||hasSub(s,"channels")||hasSub(s,"monitor")||hasSub(s,"display"))return "tv";
 return "";
}
// launchable: the root catalog publisher found complete stock launch fields
// (browser app); Plex (42) has its own pinned path. Not launch authority.
struct Item{std::string id,name,icon,device;bool connected=false,signalKnown=false,locked=false,launchable=false;};
struct Group{std::string name;int start=0,count=0;};
struct Row{std::string key,label,value,hint,id;};
struct Hit{int x,y,w,h,index;};
struct Canvas{
 std::vector<unsigned char> bytes;unsigned count=0;
 Canvas(){bytes.resize(16);std::memcpy(bytes.data(),"FMTV2",5);}
 void word(uint32_t v){for(int i=0;i<4;i++)bytes.push_back((v>>(8*i))&255);}
 void add(unsigned op,int x,int y,int w,int h,uint32_t color,unsigned size,const std::string& text="",uint32_t bottom=0){if(w<=0||h<=0||x>=1920||y>=1080||x+w<=0||y+h<=0)return;if(op==1||op==8){w=std::min(1920,x+w)-std::max(0,x);h=std::min(1080,y+h)-std::max(0,y);x=std::max(0,x);y=std::max(0,y);}else if(x<0||y<0||x+w>1920||y+h>1080)return;word(op);word(x);word(y);word(w);word(h);word(color);word(size);word(op==8?4:unsigned(text.size()));if(op==8)word(bottom);else bytes.insert(bytes.end(),text.begin(),text.end());++count;}
 void rect(int x,int y,int w,int h,uint32_t c,int r=0){add(1,x,y,w,h,c,unsigned(r));}
 void gradient(int x,int y,int w,int h,uint32_t a,uint32_t b,int r=0){add(8,x,y,w,h,a,unsigned(r),"",b);}
 void text(const std::string& s,int x,int y,int w,int size,uint32_t c=0xfff8fafc,unsigned weight=500,unsigned align=0){std::string line=s;std::replace(line.begin(),line.end(),'\n',' ');add(align==1?6:align==2?7:2,x,y,w,(size*135+99)/100,c,unsigned(size)|(weight<<16),line);}
 void image(const std::string& key,int x,int y,int w,int h,uint32_t tint=0){if(!key.empty())add(3,x,y,w,h,tint,0,key);}
 void finish(unsigned revision){for(int i=0;i<4;i++){bytes[8+i]=(count>>(8*i))&255;bytes[12+i]=(revision>>(8*i))&255;}}
};
}
struct Shell::Impl {
 enum Page{Dock,Shortcuts,Apps,SettingsRoot,SettingsApps,SettingsInputs,Keyboard,TVSettings,SettingsGroups,SettingsGroup,SettingsMembers,SettingsDeleteGroup,SettingsInputOrder};
 enum NameKind{InputName,CreateGroup,RenameGroup};
 NameKind nameKind=InputName;int groupIndex=0,editorReturnIndex=0;
 native_settings::Controller tv;
 uint64_t nextSettings=0;unsigned navigationStep=0,plexStep=0;bool navigationFailed=false,plexFailed=false,plexDispatch=false,plexAccepted=false,settingsTrialStepped=false;
 int tvStepIndex=-1; // legacy-row focus to restore after an immediate step settles
 int plexIndex=0;std::vector<std::string> plexOrder;
 int assets=-1,state=-1,lock=-1;Hooks hooks;fmtv_raster *raster=nullptr;
 J nativeInputs;bool nativeFresh=false,sourceReady=false;std::string nativeInputBytes;
 J prefs=defaults();bool broken=false,active=true,dirty=true,payload=false,idle=false,snapshot=false,autoBoot=false;unsigned rev=0;uint64_t now=0,lastActivity=0,toastUntil=0,autoAt=0,nextCatalog=0,lastRender=0;int64_t wall=0,minute=-1;
 bool noSignal=false;std::string noSignalId,noSignalLabel;unsigned noSignalStep=0,idleStep=0;
 Page page=Dock;int dock=0,shortcut=0,index=0,kb=0;uint32_t held=0;std::string toast,autoId,draft,nameId,lastCatalog,artBefore,currentArt;uint64_t artAt=0,panAt=0;int pan=0,panFrom=0,panTo=0;
 std::vector<Item> all,allInputs,inputs,apps,overlay;std::vector<Group> groups;std::vector<Hit> hits;
 explicit Impl(int a,int s,Hooks h):hooks(h){try{assets=ownedDirectory(a,false);state=ownedDirectory(s,true);lock=openat(state,"alvidaa.lock",O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);struct stat ls;if(lock<0||fstat(lock,&ls)||!S_ISREG(ls.st_mode)||ls.st_uid!=geteuid()||ls.st_nlink!=1||(ls.st_mode&0077)||flock(lock,LOCK_EX|LOCK_NB))throw std::runtime_error("native UI already owned");try{std::string data=readFile(state,"alvidaa-prefs.json",true);if(!data.empty()){J saved=parse(data);validatePrefs(saved);for(const auto& kv:saved.get<O>())prefs.get<O>()[kv.first]=kv.second;}}catch(...){broken=true;toast="Preferences could not be read; original file preserved";toastUntil=UINT64_MAX;}}catch(...){if(lock>=0)close(lock);if(state>=0)close(state);if(assets>=0)close(assets);throw;}}
 ~Impl(){if(raster)fmtv_raster_close(raster);if(lock>=0)close(lock);if(state>=0)close(state);if(assets>=0)close(assets);}
 void notify(const std::string& s){toast=s;toastUntil=now+2500;dirty=true;if(!hooks.navigationOnly&&!hooks.plexTrial&&hooks.announce)hooks.announce(hooks.context,s);}
 bool save(const J& next){if(hooks.navigationOnly||hooks.plexTrial)return false;if(broken){notify("Preferences are read-only: repair the preserved file first");return false;}try{validatePrefs(next);const std::string body=next.serialize();if(body.size()>131072)throw std::runtime_error("preference size");atomicFile(state,body);prefs=next;rebuild();dirty=true;return true;}catch(const DurabilityUncertain&){prefs=next;rebuild();notify("Settings saved; restart durability uncertain");return true;}catch(...){notify("Could not save settings");return false;}}
 bool set(const std::string& k,const J& v){J next=prefs;next.get<O>()[k]=v;return save(next);}
 bool visible(const Item& item)const{A only=array(prefs,"alvidaa_only_apps");return item.id!="206"&&item.id!="vidaa-home"&&(only.empty()?!inList(array(prefs,"alvidaa_hidden_apps"),item):inList(only,item));}
 bool inList(const A& list,const Item& item)const{for(const J& j:list)if(j.is<std::string>()&&(j.get<std::string>()==item.id||lower(j.get<std::string>())==lower(item.name)))return true;return false;}
 bool inInputList(const A& list,const Item& in)const{const std::string id=lower(trim(in.id)),nm=lower(trim(in.name));for(const J& j:list){if(!j.is<std::string>())continue;const std::string entry=lower(trim(j.get<std::string>()));if(!entry.empty()&&(entry==id||(!nm.empty()&&entry==nm)))return true;}return false;}
 bool inputVisible(const Item& in)const{return !inInputList(array(prefs,"alvidaa_hidden_inputs"),in);}
 std::vector<Item> orderedInputs()const{
  std::vector<Item> out=allInputs;const A order=array(prefs,"alvidaa_input_order");if(order.empty())return out;
  std::vector<std::string> keys;for(const J& j:order)if(j.is<std::string>()){std::string k=lower(trim(j.get<std::string>()));if(!k.empty()&&std::find(keys.begin(),keys.end(),k)==keys.end())keys.push_back(k);}
  auto rank=[&](const Item& in)->size_t{const std::string k=lower(trim(in.id));for(size_t i=0;i<keys.size();++i)if(keys[i]==k)return i;return keys.size();};
  std::stable_sort(out.begin(),out.end(),[&](const Item& a,const Item& b){return rank(a)<rank(b);});
  return out;
 }
 std::string inputName(const Item& in)const{const J& names=field(prefs,"alvidaa_custom_names");std::string n=str(names,in.id);if(n.empty())n=str(names,lower(in.name));if(!n.empty())return n;return !in.device.empty()&&lower(in.name)==lower(in.id)?in.device:in.name;}
 std::string hwArtFor(const Item& in)const{
  for(const std::string& candidate:{inputName(in),in.device,in.name}){std::string m=matchHwAsset(candidate);if(!m.empty())return "hw_"+m;}
  return "hw_hdmi";
 }
 std::string wallpaperId()const{std::string w=trim(str(prefs,"alvidaa_wallpaper","fjord"));return w.empty()?"fjord":w;}
 std::string wallpaperLabel()const{const std::string w=wallpaperId();return w=="waves"?"Obsidian Waves":w=="minimal"?"Minimal Dark":"Nordic Fjord";}
 bool isBootInput(const Item& in)const{const std::string target=lower(trim(str(prefs,"alvidaa_boot_input")));return !target.empty()&&lower(trim(in.id))==target;}
 const Item* resolveBootInput()const{for(const Item& in:allInputs)if(isBootInput(in))return &in;return nullptr;}
 std::string bootInputLabel()const{const std::string target=trim(str(prefs,"alvidaa_boot_input"));if(target.empty())return "Off";const Item* m=resolveBootInput();return m?inputName(*m):target;}
 std::vector<Item> favorites()const{std::vector<Item> out;for(const J& id:array(prefs,"alvidaa_favorites"))for(const Item& a:apps)if(id.is<std::string>()&&a.id==id.get<std::string>()&&out.size()<5){out.push_back(a);break;}return out;}
 void rebuild(){
  std::string focused=page==Apps&&size_t(index)<overlay.size()?overlay[size_t(index)].id:"";
  std::string focusedInput=!inputs.empty()&&dock>=0&&size_t(dock)<inputs.size()?inputs[size_t(dock)].id:"";
  std::vector<Item> ordered=orderedInputs();inputs.clear();for(const Item& in:ordered)if(inputVisible(in))inputs.push_back(in);if(inputs.empty()&&!ordered.empty())inputs=ordered;
  apps.clear();for(const Item& a:all)if(visible(a))apps.push_back(a);if(boolean(prefs,"alvidaa_recent_order",true)){const J& recent=field(prefs,"alvidaa_recent");std::stable_sort(apps.begin(),apps.end(),[&](const Item& a,const Item& b){return number(recent,a.id)>number(recent,b.id);});}overlay.clear();groups.clear();std::set<std::string> claimed;for(const J& g:array(prefs,"alvidaa_groups")){Group group;group.name=str(g,"name");group.start=int(overlay.size());for(const J& id:array(g,"apps"))for(const Item& a:apps)if(id.is<std::string>()&&a.id==id.get<std::string>()&&claimed.insert(a.id).second)overlay.push_back(a);group.count=int(overlay.size())-group.start;if(group.count)groups.push_back(group);}if(groups.empty()){overlay=apps;}else{Group other;other.name="Other apps";other.start=int(overlay.size());for(const Item& a:apps)if(claimed.insert(a.id).second)overlay.push_back(a);other.count=int(overlay.size())-other.start;if(other.count)groups.push_back(other);}
  dock=clamp(dock,inputs.size());if(!focusedInput.empty())for(size_t i=0;i<inputs.size();++i)if(inputs[i].id==focusedInput){dock=int(i);break;}
  shortcut=clamp(shortcut,favorites().size()+3);if(page==Apps){index=clamp(index,overlay.size());for(size_t i=0;i<overlay.size();i++)if(overlay[i].id==focused){index=int(i);break;}}if(page>=SettingsRoot&&page!=Keyboard&&page!=TVSettings)index=clamp(index,rows().size());syncArt();}
 void syncArt(){std::string next=inputs.empty()?"":inputs[size_t(dock)].icon;if(next!=currentArt){artBefore=currentArt;currentArt=next;artAt=now;dirty=true;}}
 bool loadCatalog(const std::string& data){try{J root=parse(data);if(nativeInputs.is<A>()){root.get<O>()["inputs"]=nativeInputs;root.get<O>()["snapshot"]=J(!nativeFresh);}std::vector<Item> na,ni;for(int category=0;category<2;category++){const char* name=category?"inputs":"apps";if(!field(root,name).is<A>()||array(root,name).size()>128)throw std::runtime_error("catalog list");std::set<std::string> ids;for(const J& row:array(root,name)){Item item;item.locked=boolean(row,"locked")||boolean(row,"sourceLocked");item.launchable=!category&&boolean(row,"launchable");item.id=str(row,"id",str(row,category?"sourceId":"appId"));item.name=str(row,"name",str(row,"title",str(row,"appName")));if(category){item.name=str(row,"displayname2",str(row,"rename",item.name));item.device=str(row,"deviceName");for(const char *key:{"connected","hasSignal","has_signal","is_signal"}){const J& value=field(row,key);if(value.is<bool>()){item.connected=value.get<bool>();item.signalKnown=true;break;}if(value.is<double>()&&(value.get<double>()==0||value.get<double>()==1)){item.connected=value.get<double>()==1;item.signalKnown=true;break;}if(value.is<std::string>()&&(value.get<std::string>()=="0"||value.get<std::string>()=="1")){item.connected=value.get<std::string>()=="1";item.signalKnown=true;break;}}}if(item.name.empty())item.name=item.id;item.icon=str(row,"iconKey");if(item.id.empty()||item.id.size()>80||item.name.size()>240||item.device.size()>240||!ids.insert(item.id).second)throw std::runtime_error("catalog item");if(item.icon.size()>80||item.icon.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)throw std::runtime_error("catalog icon");(category?ni:na).push_back(item);}}
  // Catalog refresh must not redirect a membership/visibility edit to another app.
  std::string selectedRow;
  if(page==SettingsApps||page==SettingsMembers||page==SettingsInputs||page==SettingsInputOrder){const auto previous=rows();if(index>=0&&size_t(index)<previous.size())selectedRow=previous[size_t(index)].id;}
  bool initial=!payload||(!sourceReady&&!ni.empty());sourceReady=sourceReady||!ni.empty();std::string oldSource=inputs.empty()?"":inputs[size_t(dock)].id;all.swap(na);allInputs.swap(ni);snapshot=boolean(root,"snapshot");payload=true;lastCatalog=data;if(snapshot){autoAt=0;autoBoot=false;}
  rebuild();
  if(initial){dock=0;bool found=false;for(size_t i=0;i<inputs.size();i++)if(inputs[i].connected){dock=int(i);found=true;break;}if(!found){std::string last=str(prefs,"alvidaa_last_used");for(size_t i=0;i<inputs.size();i++)if(inputs[i].id==last)dock=int(i);}if(!snapshot){const Item* boot=resolveBootInput();if(boot){for(size_t i=0;i<inputs.size();i++)if(inputs[i].id==boot->id){dock=int(i);break;}autoId=boot->id;autoAt=now+3000;autoBoot=true;}else if(boolean(prefs,"alvidaa_auto_switch")){std::vector<Item> live;for(const Item& input:inputs)if(input.connected)live.push_back(input);if(live.size()==1){autoId=live[0].id;autoAt=now+3500;autoBoot=false;}}}syncArt();}
  else {for(size_t i=0;i<inputs.size();i++)if(inputs[i].id==oldSource){dock=int(i);break;}if(autoAt){if(autoBoot){bool present=std::any_of(allInputs.begin(),allInputs.end(),[&](const Item& x){return x.id==autoId;});if(!present){autoAt=0;autoBoot=false;}}else{std::vector<Item> live;for(const Item& input:inputs)if(input.connected)live.push_back(input);if(live.size()!=1||live[0].id!=autoId){autoAt=0;autoBoot=false;}}}lastActivity=now;idle=false;idleStep=0;syncArt();}
  if(!selectedRow.empty()){const auto current=rows();for(size_t i=0;i<current.size();++i)if(current[i].id==selectedRow){index=int(i);break;}}
  dirty=true;return true;
 }catch(...){notify("Invalid input/app catalog; keeping last known data");return false;}}
 void go(Page next){if(next!=TVSettings&&tv.pending()&&!tv.suspend()){page=TVSettings;index=0;notify("Settings cleanup is not acknowledged; ownership retained");return;}if(page==TVSettings&&next!=TVSettings&&!tv.suspend())return;if(next==TVSettings)tv.enter(now);page=next;index=0;int target=next==Dock?0:1080;if(next==Dock||next==Shortcuts){panFrom=pan;panTo=target;panAt=now;}dirty=true;}
 bool action(Action what,const std::string& id,bool physical){
  if(hooks.navigationOnly||(hooks.plexTrial&&(!plexDispatch||what!=Launch||id!=hooks.trialApp||!physical)))return false;
  if(tv.pending()){notify("Settings operation is unsettled; ownership transfer blocked");return false;}
  if(what==Launch||what==Input){const auto& list=what==Launch?all:allInputs;auto item=std::find_if(list.begin(),list.end(),[&](const Item& x){return x.id==id;});if(item==list.end()){notify("Item is no longer in the current catalog");return false;}if(item->locked){notify("This item is locked");return false;}
   if(what==Launch&&!item->launchable&&item->id!="42"){notify("This app cannot be launched from alvidaa yet");return false;}}
  bool ok=hooks.action&&hooks.action(hooks.context,what,id,physical);if(!ok){notify(what==Launch?"App launch is not qualified for this device":what==Input?"Input is unavailable or locked":what==Settings?(id=="stock-settings"?"Stock TV Settings handoff is unavailable":"Native TV settings are not connected"):what==AdjustSetting?"Native setting change was rejected":"Return to TV is not connected");return false;}if(hooks.plexTrial){plexAccepted=true;return true;}J next=prefs;if(what==Input)next.get<O>()["alvidaa_last_used"]=J(id);if(what==Launch&&boolean(prefs,"alvidaa_recent_order",true)){O recent=field(next,"alvidaa_recent").get<O>();recent[id]=J(double(wall));while(recent.size()>40){auto oldest=recent.begin();for(auto i=recent.begin();i!=recent.end();++i)if(i->second.get<double>()<oldest->second.get<double>())oldest=i;recent.erase(oldest);}next.get<O>()["alvidaa_recent"]=J(recent);}if(what==Input||what==Launch)save(next);return true;}
 std::vector<Row> rows()const{std::vector<Row> out;if(page==TVSettings){
  const auto list=tv.rows();for(size_t i=0;i<list.size();++i){const auto& row=list[i];std::string value=row.value,hint=row.hint;int legacy=tv.itemLegacy(i);if(!tv.hasAdapter()&&legacy>=0){const auto& c=native_settings::controls[legacy];int v=0,lo=0,hi=0,checked=0;bool available=hooks.setting&&hooks.setting(hooks.context,unsigned(legacy),v,lo,hi)&&native_settings::next(unsigned(legacy),v,lo,hi,1,checked);value=available?(c.toggle?(v?"On":"Off"):std::to_string(v)):"Unavailable";hint=available?"Read-only: device write/restore is not qualified":"Native setting is unavailable";}out.push_back({"native",row.label,value,hint,""});}
  if(tv.screen()==native_settings::Controller::Screen::Categories)out.push_back({"stockSettings","Open stock TV Settings (temporary)","","Restores stock TV UI; press Home when done to return","stock-settings"});
 }
 else if(page==SettingsRoot){out.push_back({"auto","Auto-switch on boot",boolean(prefs,"alvidaa_auto_switch")?"On":"Off",!trim(str(prefs,"alvidaa_boot_input")).empty()?"Overridden by Default boot input":"One live input; any key cancels",""});out.push_back({"apps","Apps",std::to_string(apps.size())+" shown","Visibility and pinned favorites",""});out.push_back({"inputs","Inputs",std::to_string(inputs.size())+" shown","Rename, show/hide and reorder inputs",""});if(!array(prefs,"alvidaa_only_apps").empty())out.push_back({"only","Only-list active","Clear","Allowlist overrides the hidden list",""});int m=int(number(prefs,"alvidaa_idle_minutes"));out.push_back({"idle","Idle screen",m?std::to_string(m)+" min":"Off","Any key wakes without activating",""});out.push_back({"clock","Clock format",boolean(prefs,"alvidaa_clock_12h")?"12-hour":"24-hour","Header and idle clock display",""});out.push_back({"wallpaper","Backdrop",wallpaperLabel(),"Nordic Fjord, Obsidian Waves or Minimal Dark",""});out.push_back({"boot_input","Default boot input",bootInputLabel(),"Switch to this input on boot (overrides Auto-switch)",""});out.push_back({"recent","Recently-used order",boolean(prefs,"alvidaa_recent_order",true)?"On":"Off","Order apps by recent launches",""});out.push_back({"groups","App groups",std::to_string(array(prefs,"alvidaa_groups").size()),"Create, rename and arrange membership",""});}
 else if(page==SettingsApps){for(const Item& a:all){if(a.id=="206"||a.id=="vidaa-home")continue;bool hidden=!visible(a),favorite=inList(array(prefs,"alvidaa_favorites"),a);out.push_back({"app",a.name,hidden?"Hidden":"Shown",!array(prefs,"alvidaa_only_apps").empty()?"Only-list overrides hidden apps; clear it in Home settings":favorite?"Pinned favorite":"OK: visibility    ← →: favorite",a.id});}}
 else if(page==SettingsInputs){const auto ordered=orderedInputs();for(const Item& in:ordered){bool vis=inputVisible(in),custom=!str(field(prefs,"alvidaa_custom_names"),in.id).empty(),boot=isBootInput(in);std::string val=!vis?"Hidden":custom?"Custom":boot?"Boot":"Shown";std::string hint=(snapshot?"Saved status":in.connected?"Connected":in.signalKnown?"No signal":"Signal unknown")+std::string(boot?" · Boot default":"")+" · OK: rename · ← →: show/hide";out.push_back({"input",inputName(in),val,hint,in.id});if(custom)out.push_back({"reset","Reset name","",in.name,in.id});}if(ordered.size()>1)out.push_back({"reorderInputs","Reorder inputs",array(prefs,"alvidaa_input_order").empty()?"Default":"Custom","Change input order on the Dock",""});}
 else if(page==SettingsInputOrder){const auto ordered=orderedInputs();for(size_t i=0;i<ordered.size();++i){const Item& in=ordered[i];bool vis=inputVisible(in);out.push_back({"inputOrderItem",std::to_string(i+1)+". "+inputName(in),vis?"‹ #"+std::to_string(i+1)+" ›":"Hidden","← →: move input up or down in Dock order",in.id});}if(!array(prefs,"alvidaa_input_order").empty())out.push_back({"resetInputOrder","Reset order","","Restore the TV's default input order",""});}
 else if(page==SettingsGroups){out.push_back({"createGroup","Create group","","Up to 32 groups; names up to 80 bytes",""});for(const J& g:array(prefs,"alvidaa_groups"))out.push_back({"group",str(g,"name"),std::to_string(array(g,"apps").size())+" members","Earlier groups claim shared apps first",""});}
 else if(page==SettingsGroup){out.push_back({"renameGroup","Rename group","","",""});out.push_back({"members","Members","","Select to add or remove apps",""});out.push_back({"deleteGroup","Delete group","","Apps are not deleted or hidden",""});}
 else if(page==SettingsDeleteGroup){out.push_back({"cancelDelete","Cancel","","Keep this group",""});out.push_back({"confirmDelete","Delete group","","Remove this group only",""});}
 else if(page==SettingsMembers){A gs=array(prefs,"alvidaa_groups");if(size_t(groupIndex)<gs.size()){A members=array(gs[size_t(groupIndex)],"apps");std::set<std::string> seen;for(const Item& a:all){if(a.id=="206"||a.id=="vidaa-home")continue;seen.insert(a.id);bool member=std::find(members.begin(),members.end(),J(a.id))!=members.end();out.push_back({"member",a.name,member?"Member":"Not a member",visible(a)?"OK: add/remove; earlier groups claim shared apps first":"Hidden app; membership does not change visibility",a.id});}for(const J& id:members)if(seen.insert(id.get<std::string>()).second)out.push_back({"member",id.get<std::string>(),"Member","Unavailable app; OK removes saved membership",id.get<std::string>()});}}
 return out;}
 void returnFromEditor(){Page target=nameKind==InputName?SettingsInputs:nameKind==CreateGroup?SettingsGroups:SettingsGroup;go(target);index=clamp(editorReturnIndex,rows().size());}
 void groupSetting(const Row& row){
  A gs=array(prefs,"alvidaa_groups");
  if(row.key=="createGroup"){if(gs.size()>=32){notify("Groups are full");return;}nameKind=CreateGroup;draft.clear();editorReturnIndex=index;kb=0;go(Keyboard);return;}
  if(row.key=="group"){groupIndex=index-1;go(SettingsGroup);return;}
  if(size_t(groupIndex)>=gs.size()){go(SettingsGroups);return;}
  J& group=gs[size_t(groupIndex)];
  if(row.key=="renameGroup"){nameKind=RenameGroup;draft=str(group,"name");editorReturnIndex=index;kb=0;go(Keyboard);}
  else if(row.key=="members")go(SettingsMembers);
  else if(row.key=="deleteGroup")go(SettingsDeleteGroup);
  else if(row.key=="cancelDelete"){go(SettingsGroup);index=2;}
  else if(row.key=="confirmDelete"){gs.erase(gs.begin()+groupIndex);if(set("alvidaa_groups",J(gs))){go(SettingsGroups);index=clamp(groupIndex+1,rows().size());}}
  else if(row.key=="member"){A members=array(group,"apps");bool present=std::find(members.begin(),members.end(),J(row.id))!=members.end();if(!present&&members.size()>=128){notify("Group membership is full");return;}members.erase(std::remove(members.begin(),members.end(),J(row.id)),members.end());if(!present)members.push_back(J(row.id));group.get<O>()["apps"]=J(members);set("alvidaa_groups",J(gs));}
 }
 std::string nameDisplay()const{if(nameKind==InputName||characters(draft)<=24)return clipped(draft,24);return "…"+draft.substr(prefix(draft,characters(draft)-23).size());}
 void finishName(){J next=prefs;std::string value=trim(draft);if(nameKind==InputName){if(value.empty())next.get<O>()["alvidaa_custom_names"].get<O>().erase(nameId);else next.get<O>()["alvidaa_custom_names"].get<O>()[nameId]=J(value);}else{if(value.empty()||value.size()>80){notify("Enter a group name (1 to 80 bytes)");return;}A gs=array(prefs,"alvidaa_groups");if(nameKind==CreateGroup){if(gs.size()>=32){notify("Groups are full");return;}gs.push_back(J(O{{"name",J(value)},{"apps",J(A())}}));}else{if(size_t(groupIndex)>=gs.size()){go(SettingsGroups);return;}gs[size_t(groupIndex)].get<O>()["name"]=J(value);}next.get<O>()["alvidaa_groups"]=J(gs);}if(save(next))returnFromEditor();}
 void legacyAdjust(int,int){notify("Native setting changes require a qualified adapter");}
 void tvActivate(bool physical){if(tv.screen()==native_settings::Controller::Screen::Categories&&size_t(index)==tv.rows().size()){action(Settings,"stock-settings",physical);dirty=true;return;}auto before=tv.screen();const std::string title=tv.title();int legacy=tv.itemLegacy(size_t(index));if(!tv.hasAdapter()&&legacy>=0)legacyAdjust(legacy,1);else tv.activate(size_t(index));if(tv.screen()!=before||tv.title()!=title)index=0;dirty=true;}
 void tvNotice(){std::string text=tv.takeNotice();if(!text.empty())notify(text);}
 void setting(int direction,bool physical=false){if(page==TVSettings){if(direction){int legacy=tv.itemLegacy(size_t(index));if(!tv.hasAdapter()&&legacy>=0)legacyAdjust(legacy,direction);else if(legacy>=0||tv.itemStepable(size_t(index))){if(tv.step(size_t(index),direction)){tvStepIndex=index;index=0;}tvNotice();}else tv.adjust(direction);}else tvActivate(physical);dirty=true;return;}auto list=rows();if(index<0||size_t(index)>=list.size())return;Row row=list[size_t(index)];if(page==SettingsGroups||page==SettingsGroup||page==SettingsMembers||page==SettingsDeleteGroup){if(!direction)groupSetting(row);return;}if(row.key=="groups")go(SettingsGroups);else if(row.key=="auto")set("alvidaa_auto_switch",J(!boolean(prefs,"alvidaa_auto_switch")));else if(row.key=="apps")go(SettingsApps);else if(row.key=="inputs")go(SettingsInputs);else if(row.key=="only")set("alvidaa_only_apps",J(A()));else if(row.key=="clock")set("alvidaa_clock_12h",J(!boolean(prefs,"alvidaa_clock_12h")));else if(row.key=="wallpaper"){static const char* walls[]={"fjord","waves","minimal"};std::string cur=wallpaperId();int at=0;for(int i=0;i<3;++i)if(cur==walls[i])at=i;at=(at+(direction<0?2:1))%3;set("alvidaa_wallpaper",J(std::string(walls[at])));}else if(row.key=="boot_input"){std::vector<std::string> choices={""};for(const Item& in:orderedInputs())choices.push_back(in.id);std::string cur=lower(trim(str(prefs,"alvidaa_boot_input")));size_t at=0;for(size_t i=0;i<choices.size();++i)if(lower(trim(choices[i]))==cur){at=i;break;}size_t next=(at+(direction<0?choices.size()-1:1))%choices.size();set("alvidaa_boot_input",J(choices[next]));}else if(row.key=="recent")set("alvidaa_recent_order",J(!boolean(prefs,"alvidaa_recent_order",true)));else if(row.key=="idle"){int steps[]={0,1,5,15},at=0;while(at<3&&steps[at]!=int(number(prefs,"alvidaa_idle_minutes")))++at;at=(at+(direction<0?3:1))%4;set("alvidaa_idle_minutes",J(double(steps[at])));}else if(row.key=="reset"){if(!direction){J next=prefs;next.get<O>()["alvidaa_custom_names"].get<O>().erase(row.id);save(next);}}else if(row.key=="reorderInputs"){if(!direction)go(SettingsInputOrder);}else if(row.key=="resetInputOrder"){if(!direction&&set("alvidaa_input_order",J(A())))index=0;}else if(row.key=="inputOrderItem"){if(direction){auto ordered=orderedInputs();int at=-1;for(size_t i=0;i<ordered.size();++i)if(ordered[i].id==row.id){at=int(i);break;}int next=at+(direction<0?-1:1);if(at>=0&&next>=0&&size_t(next)<ordered.size()){std::swap(ordered[size_t(at)],ordered[size_t(next)]);A order;for(const Item& in:ordered)order.push_back(J(in.id));if(set("alvidaa_input_order",J(order)))index=next;}}}else if(row.key=="input"){if(!direction){nameKind=InputName;editorReturnIndex=index;nameId=row.id;draft=prefix(row.label,24);kb=0;go(Keyboard);}else{const Item* item=nullptr;for(const Item& in:allInputs)if(in.id==row.id){item=&in;break;}if(!item)return;bool vis=inputVisible(*item);if(vis&&inputs.size()<=1){notify("Keep at least one input");return;}A hidden=array(prefs,"alvidaa_hidden_inputs");const std::string idLow=lower(trim(item->id)),nmLow=lower(trim(item->name));A keep;for(const J& j:hidden){if(!j.is<std::string>())continue;const std::string e=lower(trim(j.get<std::string>()));if(e==idLow||(!nmLow.empty()&&e==nmLow))continue;keep.push_back(j);}if(vis)keep.push_back(J(item->id));set("alvidaa_hidden_inputs",J(keep));}}else if(row.key=="app"){
  const Item *item=nullptr;for(const Item& a:all)if(a.id==row.id)item=&a;if(!item)return;A values=array(prefs,direction?"alvidaa_favorites":"alvidaa_hidden_apps");if(!direction&&!array(prefs,"alvidaa_only_apps").empty()){notify("Only-list overrides visibility; clear it in Home settings first");return;}bool present=inList(values,*item);if(direction&&!present&&values.size()>=5){notify("Favorites are full");return;}values.erase(std::remove_if(values.begin(),values.end(),[&](const J& j){return j.is<std::string>()&&(j.get<std::string>()==item->id||lower(j.get<std::string>())==lower(item->name));}),values.end());if(!present)values.push_back(J(row.id));set(direction?"alvidaa_favorites":"alvidaa_hidden_apps",J(values));}}
 void activate(bool physical){if(page==Dock){if(!inputs.empty())action(Input,inputs[size_t(dock)].id,physical);}else if(page==Shortcuts){auto fav=favorites();if(shortcut==0)go(Apps);else if(shortcut<=int(fav.size()))action(Launch,fav[size_t(shortcut-1)].id,physical);else if(shortcut==int(fav.size())+1)go(TVSettings);else go(SettingsRoot);}else if(page==Apps){if(!overlay.empty())action(Launch,overlay[size_t(index)].id,physical);else notify("No apps reported");}else if(page==Keyboard){if(kb<36){const std::string chars="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";if(nameKind==InputName?characters(draft)<24:draft.size()<80)draft+=chars[size_t(kb)];}else if(kb==36){if(nameKind==InputName?characters(draft)<24:draft.size()<80)draft+=' ';}else if(kb==37){if(!draft.empty()){size_t at=draft.size()-1;while(at&&((unsigned char)draft[at]&192)==128)--at;draft.resize(at);}}else if(kb==38)draft.clear();else finishName();}else setting(0,physical);dirty=true;}
 void back(){if(page==TVSettings){if(tv.back())go(Shortcuts);else index=0;dirty=true;return;}if(page==Keyboard)returnFromEditor();else if(page==SettingsInputOrder){go(SettingsInputs);index=int(rows().size())-1;}else if(page==SettingsGroups){go(SettingsRoot);index=int(rows().size())-1;}else if(page==SettingsGroup){go(SettingsGroups);index=clamp(groupIndex+1,rows().size());}else if(page==SettingsMembers||page==SettingsDeleteGroup){int row=page==SettingsMembers?1:2;go(SettingsGroup);index=row;}else if(page==SettingsApps||page==SettingsInputs)go(SettingsRoot);else if(page==Apps||page==SettingsRoot||page==TVSettings)go(Shortcuts);else if(page==Shortcuts)go(Dock);else action(ReturnToTV,"",true);}
 void move(Key key){int dx=key==Left?-1:key==Right?1:0,dy=key==Up?-1:key==Down?1:0;if(page==TVSettings&&tv.editing()){index=clamp(index+dx+dy*10,tv.keyboardSize());dirty=true;return;}if(page==Dock){if(dy>0)go(Shortcuts);else if(dx){dock=clamp(dock+dx,inputs.size());syncArt();}}else if(page==Shortcuts){if(dy<0)go(Dock);else if(dx)shortcut=clamp(shortcut+dx,favorites().size()+3);}else if(page==Keyboard){int next=kb+dx+dy*6;if(next>=0&&next<40)kb=next;}else if(page==Apps){if(groups.empty())index=clamp(index+dx+dy*7,overlay.size());else{size_t g=0;while(g+1<groups.size()&&index>=groups[g].start+groups[g].count)++g;int offset=index-groups[g].start;if(dx)index=groups[g].start+clamp(offset+dx,size_t(groups[g].count));else if((dy<0&&g)||(dy>0&&g+1<groups.size())){g=dy<0?g-1:g+1;index=groups[g].start+clamp(offset,size_t(groups[g].count));}}}else if(dy)index=clamp(index+dy,rows().size());else if(dx)setting(dx);dirty=true;}
 bool repeats(Key key)const{if(key==Up||key==Down)return true;if(key==Left||key==Right)return page==Dock||page==Shortcuts||page==Apps||page==Keyboard||(page==TVSettings&&(tv.editing()||tv.screen()==native_settings::Controller::Screen::Scalar));return false;}
 bool key(Key key,bool down,uint64_t at){if(!active||key<Up||key>=KeyCount)return false;now=at;uint32_t bit=uint32_t(1)<<unsigned(key);if(!down){held&=~bit;return false;}if((held&bit)&&!repeats(key))return false;held|=bit;lastActivity=now;if(idle){idle=false;idleStep=0;dirty=true;return true;}if(autoAt){autoAt=0;autoBoot=false;notify("Auto-switch cancelled");return true;}if(key==Home){go(Dock);return true;}if(key==Back)back();else if(key==Select)activate(true);else if(key>=Digit0){if(page==TVSettings&&tv.pinEditing()){tv.typeDigit(unsigned(key-Digit0));dirty=true;return true;}if(page!=Dock)return false;int digit=int(key)-int(Digit0);if(digit==0){dock=0;syncArt();dirty=true;}else if(size_t(digit)<=inputs.size()){dock=digit-1;syncArt();activate(true);}else return false;}else move(key);return true;}
 std::string focusText()const{
  if(page==TVSettings&&tv.sensitive())return tv.title();
  if(page==Dock)return inputs.empty()?"Inputs":inputName(inputs[size_t(dock)])+(inputs[size_t(dock)].locked?", locked":"");
  if(page==Apps)return overlay.empty()?"No apps":overlay[size_t(index)].name;
  if(page==Shortcuts){auto f=favorites();return shortcut==0?"Apps":shortcut<=int(f.size())?f[size_t(shortcut-1)].name:shortcut==int(f.size())+1?"TV settings":"Home settings";}
  if(page==Keyboard){const std::string chars="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";return kb<36?std::string(1,chars[size_t(kb)]):kb==36?"Space":kb==37?"Backspace":kb==38?"Clear":"Done";}
  auto list=rows();return list.empty()?"No items":list[size_t(index)].label+" "+list[size_t(index)].value;
 }
 void hit(int x,int y,int w,int h,int i){if(x>=0&&y>=0&&x+w<=1920&&y+h<=1080)hits.push_back({x,y,w,h,i});}
 void tile(Canvas& c,int x,int y,int w,int h,bool focus){c.gradient(x,y,w,h,focus?0xff232a36:0xff161b24,focus?0xff141822:0xff0d1017,28);if(focus){c.rect(x+28,y,w-56,2,0x70ffffff);c.rect(x+28,y+h-2,w-56,2,0x40ffffff);}}
 void clock(Canvas& c,bool large){time_t seconds=time_t(wall/1000);struct tm t;localtime_r(&seconds,&t);char time[24],date[100];if(boolean(prefs,"alvidaa_clock_12h")){int h=t.tm_hour%12;if(!h)h=12;std::snprintf(time,sizeof time,"%d:%02d %s",h,t.tm_min,t.tm_hour>=12?"PM":"AM");}else strftime(time,sizeof time,"%H:%M",&t);strftime(date,sizeof date,"%A, %B %d",&t);for(char *p=date;*p;p++)if(*p>='a'&&*p<='z')*p-=32;if(large){static const int drift[9][2]={{0,0},{120,-90},{-120,90},{120,90},{-120,-90},{0,-90},{120,0},{0,90},{-120,0}};const int dx=drift[idleStep%9][0],dy=drift[idleStep%9][1];c.text(time,160+dx,365+dy,1600,224,0xfff8fafc,300,1);c.text(date,160+dx,635+dy,1600,30,0xff8e9ab0,500,1);}else{c.text(time,112,56-pan,700,116,0xfff8fafc,300);c.text(date,114,196-pan,1000,22,0xff8e9ab0,600);}}
 void drawHome(Canvas& c){clock(c,false);if(!inputs.empty()&&page==Dock){const Item& focus=inputs[size_t(dock)];c.text(clipped(inputName(focus),30),112,660-pan,1696,84,focus.connected?0xfff8fafc:0xff64748b,700);c.text(snapshot?"saved input status":focus.connected?"connected":focus.signalKnown?"no signal":"signal unknown",114,752-pan,1000,26,focus.connected?0xff34d399:0xff475569);}
  c.text("INPUTS & SOURCES",112,812-pan,1500,22,0xff64748b,600);int start=(dock/6)*6,end=std::min(int(inputs.size()),start+6);
  if(!payload){for(int i=0;i<6;i++){int x=112+i*284;tile(c,x,848-pan,264,180,false);c.image("hw_hdmi",x+70,888-pan,124,84,0);}}else if(inputs.empty())c.text("no inputs reported",112,888-pan,1500,28,0xff475569);
  for(int i=start;i<end;i++){const Item& in=inputs[size_t(i)];int x=112+(i-start)*284,y=848-pan;bool focus=page==Dock&&i==dock,boot=isBootInput(in);tile(c,x,y,264,180,focus);if(in.connected&&!snapshot){c.rect(x+16,y+16,96,34,0x2910b981,17);c.rect(x+30,y+30,6,6,0xff10b981,3);c.text("LIVE",x+44,y+22,64,18,0xff34d399,600);if(boot){c.rect(x+118,y+18,68,30,0x2838bdf8,15);c.text("BOOT",x+118,y+23,68,16,0xff7dd3fc,600,1);}}else if(boot){c.rect(x+16,y+16,104,34,0x2838bdf8,17);c.rect(x+30,y+30,6,6,0xff38bdf8,3);c.text("BOOT",x+44,y+22,72,18,0xff7dd3fc,600);}else{c.rect(x+16,y+16,124,34,0x0affffff,17);c.rect(x+30,y+30,6,6,0xff64748b,3);c.text(snapshot?"SAVED":in.signalKnown?"STANDBY":"UNKNOWN",x+44,y+22,100,18,0xff64748b,600);}if(i<9){c.rect(x+216,y+16,32,32,focus?0x29ffffff:0x0dffffff,8);c.text(std::to_string(i+1),x+216,y+20,32,18,0xff94a3b8,600,1);}if(in.icon.empty())c.image(hwArtFor(in),x+70,y+40,124,84,0);else c.image(in.icon,x+104,y+40,56,56,0);c.text(clipped(inputName(in),20),x+8,y+126,248,26,focus?0xffffffff:0xff94a3b8,500,1);if(page==Dock)hit(x,y,264,180,i);}
  if(start)c.text("‹",80,905-pan,24,32,0xff94a3b8,500,1);
  if(end<int(inputs.size()))c.text("›",1820,905-pan,24,32,0xff94a3b8,500,1);
  int y=1080+168-pan;c.text("APPS",112,y,1696,22,0xff64748b,600);auto fav=favorites();int count=int(fav.size())+3,w=std::min(264,(1696-(count-1)*20)/count);
  for(int i=0;i<count;i++){int x=112+i*(w+20),ty=y+64;bool focused=page==Shortcuts&&i==shortcut;tile(c,x,ty,w,180,focused);std::string name,icon;uint32_t color=0xff94a3b8;bool door=false;if(i==0){name="Apps";icon="hw_door-apps";door=true;}else if(i<=int(fav.size())){name=fav[size_t(i-1)].name;icon=fav[size_t(i-1)].icon;color=brand(name);}else if(i==int(fav.size())+1){name="TV settings";icon="hw_door-settings";door=true;}else{name="Home settings";icon="hw_door-launcher";door=true;}if(door)c.image(icon,x+(w-124)/2,ty+32,124,84,0);else if(!icon.empty())c.image(icon,x+(w-64)/2,ty+34,64,64,0);else{c.rect(x+(w-64)/2,ty+34,64,64,color,16);c.text(initial(name),x+(w-64)/2,ty+45,64,38,0xffffffff,600,1);}c.text(clipped(name,20),x+8,ty+126,w-16,24,0xfff8fafc,500,1);if(page==Shortcuts)hit(x,ty,w,180,i);}
 }
 void drawApps(Canvas& c){c.rect(0,0,1920,1080,0xdc030509);c.gradient(64,64,1792,952,0xfa10151d,0xfa080b11,32);c.text("Apps",120,104,1500,42,0xfff8fafc,700);c.text("Back to close",120,978,1600,18,0xff64748b);if(overlay.empty()){c.text("No apps reported",120,240,1600,28,0xff94a3b8);return;}struct Slot{int y,index;std::string header;};std::vector<Slot> slots;int y=0,target=0;if(groups.empty()){for(size_t i=0;i<overlay.size();i++){int row=int(i)/7;slots.push_back({row*192,int(i),""});if(int(i)==index)target=row*192;}y=((int(overlay.size())+6)/7)*192;}else for(const Group& g:groups){slots.push_back({y,-1,g.name});y+=48;for(int i=0;i<g.count;i++){slots.push_back({y+(i/7)*192,g.start+i,""});if(g.start+i==index)target=y+(i/7)*192;}y+=((g.count+6)/7)*192+24;}
  int scroll=std::max(0,std::min(target-384,std::max(0,y-744))),col=0;for(const Slot& s:slots){int top=208+s.y-scroll;if(s.index<0){col=0;if(top>=208&&top+38<952)c.text(s.header,120,top,1600,26,0xff94a3b8,600);continue;}int x=120+(col%7)*248;col++;if(top<208||top+160>952)continue;const Item& app=overlay[size_t(s.index)];bool focused=s.index==index;c.gradient(x,top,192,160,focused?0xff263244:0xff141b25,focused?0xff172130:0xff0e141c,20);if(focused)c.rect(x+20,top+157,152,3,0xfff8fafc);if(!app.icon.empty())c.image(app.icon,x+56,top+16,80,80);else{c.rect(x+56,top+16,80,80,brand(app.name),20);c.text(initial(app.name),x+56,top+29,80,38,0xffffffff,600,1);}c.text(clipped(app.name,20),x+8,top+116,176,22,0xfff8fafc,500,1);hit(x,top,192,160,s.index);}}
 void drawSettings(Canvas& c){c.rect(0,0,1920,1080,0xdc030509);c.gradient(300,100,1320,880,0xfc141b25,0xfc0a1018,32);std::string title=page==SettingsApps?"Apps":page==SettingsInputs?"Inputs":page==SettingsInputOrder?"Reorder inputs":page==Keyboard?(nameKind==InputName?"Rename input":nameKind==CreateGroup?"Create group":"Rename group"):page==TVSettings?tv.title():page==SettingsGroups?"App groups":page==SettingsMembers?"Group members":page==SettingsDeleteGroup?"Delete group?":page==SettingsGroup?str(array(prefs,"alvidaa_groups")[size_t(groupIndex)],"name"):"Home settings";c.text(title,356,136,1208,40,0xfff8fafc,700);c.text(page==SettingsApps?"OK: show/hide   ← →: pin/unpin   Back: return":page==SettingsInputs?"OK: rename   ← →: show/hide   Back: return":page==SettingsInputOrder?"← →: move input   Back: return":page==Keyboard?"Arrows move; OK enters; Back cancels":"Arrows navigate; OK selects; Back returns",356,198,1208,20,0xff64748b);
  if(page==TVSettings&&tv.editing()){c.rect(356,254,1208,88,0xff0a1018,12);c.text(clipped(tv.editorDisplay(),48)+"|",380,275,1130,30,0xfff8fafc);for(size_t k=0;k<tv.keyboardSize();++k){int x=356+int(k%10)*120,y=360+int(k/10)*56;c.rect(x,y,112,48,int(k)==index?0xff334155:0xff151f2d,8);c.text(tv.keyboardLabel(k),x+2,y+9,108,18,0xfff8fafc,600,1);hit(x,y,112,48,int(k));}return;}
  if(page==Keyboard){c.rect(356,254,1208,88,0xff0a1018,12);c.text(nameDisplay()+"│",380,275,1130,34,0xfff8fafc);const std::string chars="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";for(int k=0;k<40;k++){int x=356+(k%6)*204,y=374+(k/6)*74;bool selected=k==kb;c.rect(x,y,188,62,selected?0xff334155:0xff151f2d,12);std::string label=k<36?std::string(1,chars[size_t(k)]):k==36?"SPACE":k==37?"BACKSPACE":k==38?"CLEAR":"DONE";c.text(label,x+4,y+14,180,k<36?26:16,0xfff8fafc,600,1);hit(x,y,188,62,k);}return;}
  auto list=rows();int first=std::max(0,std::min(index-6,int(list.size())-7));if(list.empty())c.text(page==SettingsInputs||page==SettingsInputOrder?"no inputs reported":"no apps reported",356,280,1208,24,0xff94a3b8);for(int i=first;i<std::min(int(list.size()),first+7);i++){int y=254+(i-first)*88;const Row& row=list[size_t(i)];c.rect(340,y,1240,80,i==index?0xff243247:0xff111a27,14);c.text(clipped(row.label,44),364,y+8,850,24,0xfff8fafc,600);c.text(row.hint,364,y+44,980,17,0xff64748b);c.text(row.value,1190,y+16,360,22,0xff94a3b8,500,2);hit(340,y,1240,80,i);}if(page==SettingsApps&&!array(prefs,"alvidaa_only_apps").empty())c.text("Only-list overrides hidden apps; clear it in Home settings before visibility edits",356,914,1208,17,0xff94a3b8);}
 void drawNoSignal(Canvas& c){
  c.gradient(0,0,1920,1080,0xff090d14,0xff04060a);
  std::string label=noSignalLabel.empty()?noSignalId:noSignalLabel;
  for(const Item& in:allInputs)if(lower(in.id)==lower(noSignalId)){label=inputName(in);break;}
  if(label.empty())label="Input";
  static const int pos[9][2]={{620,420},{1060,160},{180,680},{1060,680},{180,160},{620,160},{1060,420},{620,680},{180,420}};
  const int x=pos[noSignalStep%9][0],y=pos[noSignalStep%9][1];
  c.gradient(x,y,680,240,0xff161f2c,0xff0e141e,24);
  c.rect(x+36,y+32,260,34,0x1affffff,17);
  c.rect(x+52,y+45,8,8,0xfff59e0b,4);
  c.text(clipped(label,20),x+70,y+38,216,18,0xffcbd5e1,600);
  c.text("No signal",x+36,y+86,608,44,0xfff8fafc,700);
  c.text("Check the connected device or cable",x+36,y+144,608,22,0xff94a3b8,500);
  c.text("Press Home for inputs",x+36,y+186,608,19,0xff64748b,500);
 }
 Canvas scene(){Canvas c;hits.clear();if(noSignal){drawNoSignal(c);return c;}c.gradient(0,0,1920,1080,0xff101827,0xff07080c);const std::string wp=wallpaperId();if(wp!="minimal"){c.image(wp=="waves"?"wallpaper_waves":"wallpaper_fjord",0,0,1920,1080);c.gradient(0,0,1920,1080,0x1a05070c,0xb805070c);}if(idle){clock(c,true);return c;}
  if(page==Dock&&!currentArt.empty()){double t=artBefore.empty()?1.0:std::min(1.0,double(now-artAt)/300);if(!artBefore.empty()&&t<1)c.image(artBefore,960,210,660,440,alpha(0x2294a3b8,1-t));c.image(currentArt,960,210,660,440,alpha(0x2294a3b8,t));}else if(page==Shortcuts){auto fav=favorites();if(shortcut>0&&shortcut<=int(fav.size()))c.gradient(0,0,1920,1080,alpha(brand(fav[size_t(shortcut-1)].name),.15),0x00000000);}
  drawHome(c);if(page==Apps){hits.clear();drawApps(c);}else if(page>=SettingsRoot){hits.clear();drawSettings(c);}if(!toast.empty()||autoAt){std::string message=toast;if(autoAt){std::string target=autoId;for(const Item& in:allInputs)if(in.id==autoId){target=inputName(in);break;}message="Switching to "+target+" in "+std::to_string((autoAt-now+999)/1000)+"s — press any key to stay";}c.rect(340,1000,1240,56,0xf01b2635,28);c.text(clipped(message,100),360,1013,1200,18,0xfff8fafc,500,1);}return c;}
};
Shell::Shell(int assets,int state,Hooks hooks):p(new Impl(assets,state,hooks)){}
Shell::~Shell(){}
bool Shell::catalog(const std::string& json){return p->loadCatalog(json);}
bool Shell::deviceInputs(const char* json){
 try{
  if(!json&&!p->nativeFresh)return true;
  if(json&&strnlen(json,131062)>131060)return false;
  if(json&&p->nativeFresh&&p->nativeInputBytes==json)return true;
  J next=json?field(parse(std::string("{\"inputs\":")+json+"}"),"inputs"):p->nativeInputs;if(!next.is<A>()||next.get<A>().size()>128)return false;
  J previous=p->nativeInputs;bool fresh=p->nativeFresh;
  p->nativeInputs=next;p->nativeFresh=json!=nullptr;
  if(!p->loadCatalog(p->lastCatalog.empty()?"{\"apps\":[],\"inputs\":[]}":p->lastCatalog)){p->nativeInputs=previous;p->nativeFresh=fresh;return false;}
  if(json)p->nativeInputBytes=json;
  return true;
 }catch(...){return false;}
}
bool Shell::settingsAdapter(native_settings::Adapter adapter){if((p->hooks.navigationOnly&&!p->hooks.settingsTrial)||p->hooks.plexTrial)return false;bool ok=p->tv.adapter(adapter);if(ok){p->index=0;p->dirty=true;}return ok;}
bool Shell::navigation(unsigned step,Key key,bool down,uint64_t now){
 const bool expectedDown=step==1||step==3;
 const Key expectedKey=step<=2?Down:Select;
 const auto expectedPage=step==1?Impl::Dock:step<=3?Impl::Shortcuts:Impl::Apps;
 const uint32_t expectedHeld=step==2?(uint32_t(1)<<Down):step==4?(uint32_t(1)<<Select):0;
 if(!p->hooks.navigationOnly||p->navigationFailed||step!=p->navigationStep+1||step>4||
    key!=expectedKey||down!=expectedDown||!p->active||p->idle||p->autoAt||
    p->page!=expectedPage||p->shortcut!=0||p->index!=0||p->held!=expectedHeld){
  p->navigationFailed=true;return false;
 }
 p->key(key,down,now);
 const auto nextPage=step<=2?Impl::Shortcuts:Impl::Apps;
 if(p->page!=nextPage||p->shortcut!=0||p->index!=0){p->navigationFailed=true;return false;}
 p->navigationStep=step;p->dirty=true;return true;
}
bool Shell::plexTrialRestored()const{
 return p->hooks.plexTrial&&p->plexAccepted&&!p->plexFailed&&p->active&&p->page==Impl::Apps&&
     p->index==p->plexIndex&&size_t(p->index)<p->overlay.size()&&p->overlay[size_t(p->index)].id==p->hooks.trialApp&&
     !p->overlay[size_t(p->index)].locked&&!p->idle;
}
Key Shell::plexTrialKey(unsigned step)const{
 if(!p->hooks.plexTrial||p->plexFailed||p->plexAccepted||step!=p->plexStep+1||step>259)return KeyCount;
 if(step<=2)return Down;
 if(step<=4)return Select;
 if(step%2&&size_t(p->index)<p->overlay.size()&&p->overlay[size_t(p->index)].id==p->hooks.trialApp)return Select;
 return Right;
}
bool Shell::plexTrial(unsigned step,uint64_t now){
 const Key key=plexTrialKey(step);
 const auto expectedPage=step==1?Impl::Dock:step<=3?Impl::Shortcuts:Impl::Apps;
 const uint32_t expectedHeld=step==2?(uint32_t(1)<<Down):step==4?(uint32_t(1)<<Select):
     step>5&&step%2==0?(uint32_t(1)<<Right):0;
 if(key==KeyCount||p->hooks.navigationOnly||!p->active||p->idle||p->autoAt||
    p->page!=expectedPage||p->shortcut||p->index!=p->plexIndex||p->held!=expectedHeld){
  p->plexFailed=true;return false;
 }
 if(step>=3){
  // Re-read at each selection/traversal boundary. Preserve the vendor order;
  // only artwork/label changes may vary without invalidating identity/focus.
  try{const std::string current=readFile(p->state,"catalog.json",false);
   if(!p->loadCatalog(current)||p->snapshot){p->plexFailed=true;return false;}
   std::vector<std::string> order;unsigned plex=0;
   for(const auto& item:p->overlay){order.push_back(item.id);if(item.id==p->hooks.trialApp&&!item.locked)++plex;}
   if(plex!=1||p->index!=p->plexIndex||(!p->plexOrder.empty()&&order!=p->plexOrder)){
    p->plexFailed=true;return false;
   }
   if(p->plexOrder.empty())p->plexOrder=order;
  }catch(...){p->plexFailed=true;return false;}
 }
 // Re-reading cannot turn an observed Right into Select, or vice versa.
 if(key!=plexTrialKey(step)){p->plexFailed=true;return false;}
 const bool selecting=step>4&&key==Select;
 const bool moving=step>4&&key==Right&&step%2;
 if(moving&&size_t(p->plexIndex+1)>=p->plexOrder.size()){p->plexFailed=true;return false;}
 p->plexDispatch=selecting;
 p->key(key,step%2,now);
 p->plexDispatch=false;
 if(selecting&&!p->plexAccepted){p->plexFailed=true;return false;}
 if(moving)++p->plexIndex;
 if(p->page!=(step<=2?Impl::Shortcuts:Impl::Apps)||p->shortcut||p->index!=p->plexIndex){p->plexFailed=true;return false;}
 p->plexStep=step;p->dirty=true;return true;
}
bool Shell::settingsTrialRead(int& value,int& minimum,int& maximum,bool& qualified)const{
 native_settings::Snapshot s;
 if(!p->hooks.settingsTrial||!p->active||!p->tv.hasAdapter()||!p->tv.current(native_settings::Contract::Volume,s))return false;
 value=s.value;minimum=s.minimum;maximum=s.maximum;qualified=s.qualified;return true;
}
bool Shell::settingsTrialStep(int from,int to,uint64_t now){
 int value=0,minimum=0,maximum=0;bool qualified=false;
 if(!p->hooks.settingsTrial||p->settingsTrialStepped||!p->active||(to-from!=1&&from-to!=1)||
    !settingsTrialRead(value,minimum,maximum,qualified)||!qualified||value!=from)return false;
 p->settingsTrialStepped=true;p->now=now;
 // Same UI route as the remote: TV settings -> Sound -> Volume row -> Left/Right.
 p->go(Impl::TVSettings);if(p->page!=Impl::TVSettings)return false;
 p->pan=p->panFrom=p->panTo=1080;
 p->tv.activate(size_t(native_settings::Category::Sound));
 const size_t count=p->tv.rows().size();int row=-1;
 for(size_t i=0;i<count;++i)if(p->tv.itemLegacy(i)==0){row=int(i);break;}
 if(row<0)return false;
 p->index=row;p->setting(to-from);p->dirty=true;return p->tv.pending();
}
bool Shell::settingsTrialResult(int& result,int& setterStatus)const{
 native_settings::Result r=native_settings::Result::Pending;
 if(!p->hooks.settingsTrial||!p->settingsTrialStepped||p->tv.pending()||!p->tv.stepResult(r,setterStatus))return false;
 result=int(r);return true;
}
int Shell::sourceTrial(const std::string& id,uint64_t now){
 // The journey may follow an app step that returned to the Apps page: Home opens the Dock.
 if(p->hooks.journeyTrial&&p->active&&!p->idle&&!p->autoAt&&p->page!=Impl::Dock){p->now=now;p->go(Impl::Dock);}
 if(p->hooks.navigationOnly||p->hooks.plexTrial||!p->active||p->idle||p->autoAt||p->page!=Impl::Dock)return -1;
 for(size_t i=0;i<p->inputs.size();++i)if(p->inputs[i].id==id){
  // Focus the tile as Left/Right would, then the tile's own Select activation.
  p->now=now;p->dock=int(i);p->dirty=true;p->syncArt();p->activate(true);return 1;
 }
 return -1;
}
int Shell::appTrial(const std::string& id,uint64_t now){
 if(!p->hooks.journeyTrial||p->hooks.navigationOnly||p->hooks.plexTrial||!p->active||p->idle||p->autoAt||p->tv.pending())return -1;
 for(size_t i=0;i<p->overlay.size();++i)if(p->overlay[i].id==id){
  // Open Apps and focus the tile as the arrow keys would, then the tile's own Select activation.
  p->now=now;p->go(Impl::Apps);if(p->page!=Impl::Apps)return -1;
  p->index=int(i);p->dirty=true;p->activate(true);return 1;
 }
 return -1;
}
bool Shell::key(Key key,bool down,uint64_t now){if(p->hooks.navigationOnly||p->hooks.plexTrial)return false;const std::string before=p->toast;bool changed=p->key(key,down,now);if(changed&&down&&p->hooks.announce&&p->toast==before)p->hooks.announce(p->hooks.context,p->focusText());return changed;}
bool Shell::hotkey(int kindValue,const char *appId,const char *name,uint64_t now){
 if(p->hooks.navigationOnly||p->hooks.plexTrial||p->hooks.settingsTrial||p->hooks.journeyTrial||!p->active)return false;
 const auto kind=static_cast<native_hotkeys::Kind>(kindValue);
 if(kind==native_hotkeys::Kind::None)return false;
 p->now=now;p->lastActivity=now;
 if(p->idle){p->idle=false;p->idleStep=0;p->dirty=true;}
 if(p->autoAt){p->autoAt=0;p->autoBoot=false;p->dirty=true;}
 const std::string before=p->toast;
 switch(kind){
 case native_hotkeys::Kind::Source:
  if(p->tv.pending()){p->notify("Settings operation is unsettled; ownership transfer blocked");return false;}
  if(p->page!=Impl::Dock)p->go(Impl::Dock);
  else if(!p->inputs.empty()){p->dock=int((size_t(p->dock)+1)%p->inputs.size());p->syncArt();p->dirty=true;}
  break;
 case native_hotkeys::Kind::Settings:
  if(p->tv.pending()){p->notify("Settings operation is unsettled; ownership transfer blocked");return false;}
  if(p->page==Impl::TVSettings&&p->tv.screen()==native_settings::Controller::Screen::Categories)p->go(Impl::Dock);
  else if(p->page==Impl::TVSettings){p->tv.enter(now);p->index=0;p->dirty=true;}
  else p->go(Impl::TVSettings);
  break;
 case native_hotkeys::Kind::Picture:
 case native_hotkeys::Kind::Sound:
  if(p->tv.pending()){p->notify("Settings operation is unsettled; ownership transfer blocked");return false;}
  p->go(Impl::TVSettings);
  if(p->page==Impl::TVSettings&&p->tv.screen()==native_settings::Controller::Screen::Categories){
   p->tv.activate(size_t(kind==native_hotkeys::Kind::Picture?native_settings::Category::Picture:native_settings::Category::Sound));
   p->index=0;p->dirty=true;
  }
  break;
 case native_hotkeys::Kind::VolumeUp:
 case native_hotkeys::Kind::VolumeDown:
 case native_hotkeys::Kind::Mute:
  if(!p->tv.hasAdapter()){p->notify("Native setting changes require a qualified adapter");return false;}
  p->tv.stepContract(kind==native_hotkeys::Kind::Mute?native_settings::Contract::Mute:native_settings::Contract::Volume,kind==native_hotkeys::Kind::VolumeDown?-1:1);
  p->tvNotice();p->dirty=true;
  return true;
 case native_hotkeys::Kind::App:{
  if(p->tv.pending()){p->notify("Settings operation is unsettled; ownership transfer blocked");return false;}
  if(!appId||!*appId)return false;
  const std::string id(appId);
  const bool installed=std::any_of(p->all.begin(),p->all.end(),[&](const Item& item){return item.id==id;});
  if(!installed){p->notify(std::string(name&&*name?name:"This app")+" is not installed");return true;}
  p->action(Launch,id,true);
  return true;
 }
 case native_hotkeys::Kind::None:
 default:
  return false;
 }
 if(p->hooks.announce&&p->toast==before)p->hooks.announce(p->hooks.context,p->focusText());
 return true;
}
void Shell::notifyText(const std::string& text,uint64_t now){
 if(p->hooks.navigationOnly||p->hooks.plexTrial||p->hooks.settingsTrial||p->hooks.journeyTrial||!p->active||text.empty())return;
 p->now=now;p->notify(text);
}
bool Shell::pointer(int x,int y,bool activate,unsigned displayed,uint64_t now){if(p->hooks.navigationOnly||p->hooks.plexTrial)return false;if(!p->active||p->dirty||displayed!=p->rev||x<0||x>=1920||y<0||y>=1080)return false;p->now=now;p->lastActivity=now;if(p->idle){p->idle=false;p->idleStep=0;p->dirty=true;return true;}if(p->autoAt){p->autoAt=0;p->autoBoot=false;p->notify("Auto-switch cancelled");return true;}for(auto i=p->hits.rbegin();i!=p->hits.rend();++i)if(x>=i->x&&x<i->x+i->w&&y>=i->y&&y<i->y+i->h){if(p->page==Impl::Dock){p->dock=i->index;p->syncArt();}else if(p->page==Impl::Shortcuts)p->shortcut=i->index;else if(p->page==Impl::Keyboard)p->kb=i->index;else p->index=i->index;p->dirty=true;if(activate)p->activate(true);return true;}return false;}
bool Shell::tick(uint64_t now,int64_t wall){if(!p->active)return false;if(now<p->now)p->lastActivity=now;p->now=now;p->wall=wall;if(p->noSignal)return p->dirty;if(wall/60000!=p->minute){p->minute=wall/60000;if(p->idle)++p->idleStep;p->dirty=true;}if(p->toastUntil&&now>=p->toastUntil){p->toast.clear();p->toastUntil=0;p->dirty=true;}if(p->autoAt&&now>=p->autoAt){std::string id=p->autoId;p->autoAt=0;p->autoBoot=false;p->action(Input,id,false);}else if(p->autoAt)p->dirty=true;
 auto beforeSettings=p->tv.screen();if(p->tv.tick(now)){p->dirty=true;if(beforeSettings!=p->tv.screen()){p->index=p->tv.screen()==native_settings::Controller::Screen::Items&&p->tvStepIndex>=0?clamp(p->tvStepIndex,p->rows().size()):0;p->tvStepIndex=-1;}else if(p->page==Impl::TVSettings&&!p->tv.editing())p->index=clamp(p->index,p->rows().size());}
 p->tvNotice();
 if(p->page==Impl::TVSettings&&now>=p->nextSettings){p->nextSettings=now+500;p->dirty=true;}
 int idle=int(number(p->prefs,"alvidaa_idle_minutes"));if(idle&&!p->idle&&p->page<=Impl::Shortcuts&&now-p->lastActivity>=uint64_t(idle)*60000){p->idle=true;p->idleStep=0;p->dirty=true;}if(p->pan!=p->panTo){double t=std::min(1.0,double(now-p->panAt)/300);t=t*t*(3-2*t);int next=p->panFrom+int((p->panTo-p->panFrom)*t);if(next!=p->pan){p->pan=next;p->dirty=true;}}if(!p->artBefore.empty()&&now-p->artAt<300)p->dirty=true;else p->artBefore.clear();
 if(now>=p->nextCatalog){p->nextCatalog=now+1000;try{std::string data=readFile(p->state,"catalog.json",true);if(!data.empty()&&data!=p->lastCatalog)p->loadCatalog(data);}catch(...){p->notify("Catalog unavailable; retaining current inputs/apps");}}
 return p->dirty;}
bool Shell::suspend(){if(p->raster)fmtv_raster_detach_window(p->raster); // before any caller releases the window
 if(!p->tv.suspend()){p->page=Impl::TVSettings;p->index=0;p->autoAt=0;p->autoBoot=false;p->dirty=true;return false;}if(p->page==Impl::TVSettings)p->index=0;p->active=false;p->held=0;p->autoAt=0;p->autoBoot=false;p->idle=false;p->idleStep=0;p->noSignal=false;p->noSignalId.clear();p->noSignalLabel.clear();p->noSignalStep=0;if(p->raster){fmtv_raster_close(p->raster);p->raster=nullptr;}return true;}
void Shell::resume(uint64_t now,int64_t wall){p->active=true;p->held=0;p->lastActivity=now;p->now=now;p->wall=wall;p->dirty=true;p->nextCatalog=0;}
void Shell::appLaunchRefused(){p->notify("This app cannot be launched right now");}
void Shell::setNoSignal(bool active,const std::string& inputId,const std::string& label,unsigned step){
 if(p->noSignal==active&&p->noSignalId==inputId&&p->noSignalLabel==label&&p->noSignalStep==step)return;
 p->noSignal=active;p->noSignalId=active?inputId:"";p->noSignalLabel=active?label:"";p->noSignalStep=active?step:0;p->dirty=true;
}
bool Shell::render(void *window){if(!p->active)return false;try{if(!p->raster){p->raster=fmtv_raster_open_fd(p->assets);if(!p->raster||fmtv_raster_images(p->raster,p->state))return false;}if(window)fmtv_raster_attach_window(p->raster,window);
#if defined(FMTV_HOST_PBUFFER) || defined(FMTV_RASTER_TEST)
else fmtv_raster_attach_pbuffer(p->raster);
#endif
Canvas c=p->scene();if(p->rev==UINT32_MAX)return false;c.finish(p->rev+1);struct timespec start,end;clock_gettime(CLOCK_MONOTONIC,&start);if(fmtv_raster_draw(p->raster,c.bytes.data(),c.bytes.size()))return false;clock_gettime(CLOCK_MONOTONIC,&end);p->lastRender=uint64_t(int64_t(end.tv_sec-start.tv_sec)*1000000+(end.tv_nsec-start.tv_nsec)/1000);++p->rev;p->dirty=false;return true;}catch(...){return false;}}
#if defined(FMTV_HOST_PBUFFER) || defined(FMTV_RASTER_TEST)
const uint32_t *Shell::hostPixels()const{return p->raster?fmtv_raster_host_pixels(p->raster):nullptr;}
#endif
unsigned Shell::revision()const{return p->rev;}
unsigned Shell::missingGlyphs()const{return p->raster?fmtv_raster_missing(p->raster):0;}
uint64_t Shell::lastRenderMicros()const{return p->lastRender;}
bool Shell::saveView(int directory)const{
 if(p->hooks.plexTrial)return false;
 int fd=-1;try{fd=ownedDirectory(directory,true);
  const int savedPage=p->page==Impl::SettingsInputOrder?int(Impl::SettingsInputs):((p->page>=Impl::SettingsGroups||(p->page==Impl::Keyboard&&p->nameKind!=Impl::InputName))?int(Impl::SettingsGroups):int(p->page));
  J v(O{{"version",J(1.0)},{"page",J(double(savedPage))},{"index",J(double(p->index))},{"shortcut",J(double(p->shortcut))},{"keyboard",J(double(p->kb))},{"draft",J(p->nameKind!=Impl::InputName?"":p->draft)},{"nameId",J(p->nameKind!=Impl::InputName?"":p->nameId)},{"input",J(p->inputs.empty()?"":p->inputs[size_t(p->dock)].id)},{"app",J(p->overlay.empty()?"":p->overlay[size_t(clamp(p->index,p->overlay.size()))].id)}});
  atomicFile(fd,v.serialize(),"view.json");close(fd);return true;
 }catch(...){if(fd>=0)close(fd);return false;}
}
bool Shell::restoreView(int directory){
 if(p->hooks.navigationOnly||p->hooks.plexTrial)return false;
 int fd=-1;try{fd=ownedDirectory(directory,true);std::string data=readFile(fd,"view.json",true);close(fd);fd=-1;if(data.empty())return true;if(data.size()>4096)return false;J v=parse(data);
  auto integer=[&](const char *key,int max){const J& x=field(v,key);if(!x.is<double>()||!std::isfinite(x.get<double>())||x.get<double>()<0||x.get<double>()>max||std::floor(x.get<double>())!=x.get<double>())throw std::runtime_error("view index");return int(x.get<double>());};
  if(integer("version",1)!=1)return false;
  int page=integer("page",8),index=integer("index",255),shortcut=integer("shortcut",7),keyboard=integer("keyboard",39);
  const std::string draft=str(v,"draft"),name=str(v,"nameId"),input=str(v,"input"),app=str(v,"app");if(draft.size()>96||characters(draft)>24||name.size()>80||input.size()>80||app.size()>80)return false;
  if(!p->tv.suspend())return false;
  if(page==Impl::TVSettings){p->tv.enter(p->now);index=0;}p->page=Impl::Page(page);p->index=index;p->shortcut=shortcut;p->kb=keyboard;p->draft=draft;p->nameId=name;p->nameKind=Impl::InputName;p->editorReturnIndex=0;
  bool hasName=false;for(size_t i=0;i<p->inputs.size();i++)if(p->inputs[i].id==input)p->dock=int(i);
  for(size_t i=0;i<p->allInputs.size();i++)if(p->allInputs[i].id==name)hasName=true;
  if(p->page==Impl::Keyboard&&!hasName)p->page=Impl::SettingsInputs;
  p->index=p->page==Impl::Apps?clamp(index,p->overlay.size()):clamp(index,p->rows().size());
  if(p->page==Impl::Apps)for(size_t i=0;i<p->overlay.size();i++)if(p->overlay[i].id==app){p->index=int(i);break;}
  p->shortcut=clamp(shortcut,p->favorites().size()+3);p->pan=p->panFrom=p->panTo=p->page==Impl::Dock?0:1080;p->held=0;p->idle=false;p->idleStep=0;p->autoAt=0;p->autoBoot=false;p->hits.clear();p->syncArt();p->dirty=true;return true;
 }catch(...){if(fd>=0)close(fd);return false;}
}
std::string Shell::status()const{J result(O{{"page",J(double(p->page))},{"dock",J(double(p->dock))},{"shortcut",J(double(p->shortcut))},{"navigationStep",J(double(p->navigationStep))},{"index",J(double(p->index))},{"idle",J(p->idle)},{"revision",J(double(p->rev))},{"apps",J(double(p->apps.size()))},{"inputs",J(double(p->inputs.size()))},{"toast",J(p->toast)},{"renderMicros",J(double(p->lastRender))}});if(p->hooks.plexTrial){result.get<O>()["plexStep"]=J(double(p->plexStep));result.get<O>()["selectedApp"]=J(p->page==Impl::Apps&&!p->overlay.empty()?p->overlay[size_t(p->index)].id:"");}return result.serialize();}
}
