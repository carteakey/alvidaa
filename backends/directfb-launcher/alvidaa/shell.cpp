#include "weather.hpp"
#include "bluetooth_status.hpp"
#include <future>
#include <fstream>
#include "app_icons.hpp"
/* MIT. Native port of the MIT alvidaa design; see reference/LICENSE. */
#include "shell.hpp"
#include "themes/registry.hpp"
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
J defaults(){return J(O{{"alvidaa_hidden_apps",J(A())},{"alvidaa_only_apps",J(A())},{"alvidaa_hidden_inputs",J(A())},{"alvidaa_input_order",J(A())},{"alvidaa_boot_input",J("")},{"alvidaa_boot_app",J("")},{"alvidaa_wallpaper",J("fjord")},{"alvidaa_theme",J("alvidaa")},{"alvidaa_native_settings",J(true)},{"alvidaa_custom_names",J(O())},{"alvidaa_last_used",J("")},{"alvidaa_auto_switch",J(false)},{"alvidaa_idle_minutes",J(0.0)},{"alvidaa_clock_12h",J(false)},{"alvidaa_recent_order",J(true)},{"alvidaa_recent",J(O())},{"alvidaa_favorites",J(A())},{"alvidaa_groups",J(A())},{"alvidaa_show_weather",J(false)},{"alvidaa_weather_server",J("")}});}
void validatePrefs(const J& p){if(!p.is<O>())throw std::runtime_error("preferences object");for(const auto& x:p.get<O>()){const std::string& k=x.first;const J& v=x.second;if(k=="alvidaa_hidden_apps"||k=="alvidaa_only_apps"||k=="alvidaa_favorites"||k=="alvidaa_hidden_inputs"||k=="alvidaa_input_order"){if(!v.is<A>()||(k!="alvidaa_favorites"&&v.get<A>().size()>128u))throw std::runtime_error("preference list");for(const J& item:v.get<A>())if(!item.is<std::string>()||item.get<std::string>().size()>120)throw std::runtime_error("preference id");}else if(k=="alvidaa_auto_switch"||k=="alvidaa_recent_order"||k=="alvidaa_clock_12h"||k=="alvidaa_show_weather"||k=="alvidaa_native_settings"){if(!v.is<bool>())throw std::runtime_error("preference boolean");}else if(k=="alvidaa_weather_server"){sockaddr_in address;if(!v.is<std::string>()||(!v.get<std::string>().empty()&&!weatherAddress(v.get<std::string>(),address)))throw std::runtime_error("weather server");}else if(k=="alvidaa_idle_minutes"){if(!v.is<double>()||(v.get<double>()!=0&&v.get<double>()!=1&&v.get<double>()!=5&&v.get<double>()!=15))throw std::runtime_error("idle preference");}else if(k=="alvidaa_wallpaper"){if(!v.is<std::string>())throw std::runtime_error("wallpaper preference");const std::string& w=v.get<std::string>();if(!w.empty()&&w!="fjord"&&w!="waves"&&w!="minimal")throw std::runtime_error("wallpaper preference");}else if(k=="alvidaa_theme"){if(!v.is<std::string>()||!themes::isValidId(v.get<std::string>()))throw std::runtime_error("theme preference");}else if(k=="active_launcher"){if(!v.is<std::string>())throw std::runtime_error("launcher preference");const std::string& lid=v.get<std::string>();if(!lid.empty()&&lid!="default"){if(lid.size()>48)throw std::runtime_error("launcher preference");for(char c:lid)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))throw std::runtime_error("launcher preference");}}else if(k=="alvidaa_boot_input"||k=="alvidaa_boot_app"){if(!v.is<std::string>()||v.get<std::string>().size()>120)throw std::runtime_error("boot input preference");}else if(k=="alvidaa_custom_names"||k=="alvidaa_recent"){if(!v.is<O>()||v.get<O>().size()>128)throw std::runtime_error("preference map");for(const auto& a:v.get<O>()){if(a.first.size()>120)throw std::runtime_error("preference key");if(k=="alvidaa_custom_names"){if(!a.second.is<std::string>()||a.second.get<std::string>().size()>96)throw std::runtime_error("custom name");}else if(!a.second.is<double>()||!std::isfinite(a.second.get<double>())||a.second.get<double>()<0)throw std::runtime_error("recent timestamp");}}else if(k=="alvidaa_last_used"){if(!v.is<picojson::null>()&&!v.is<std::string>()&&!v.is<double>())throw std::runtime_error("last input");}else if(k=="alvidaa_groups"){if(!v.is<A>()||v.get<A>().size()>32)throw std::runtime_error("groups");for(const J& g:v.get<A>()){if(str(g,"name").empty()||str(g,"name").size()>80||!field(g,"apps").is<A>()||array(g,"apps").size()>128)throw std::runtime_error("group");for(const J& id:array(g,"apps"))if(!id.is<std::string>()||id.get<std::string>().size()>80)throw std::runtime_error("group app");}}else throw std::runtime_error("unknown preference");}}
std::string initial(const std::string& s){if(s.empty())return "";unsigned c=(unsigned char)s[0];return s.substr(0,c<128?1:c<224?2:c<240?3:4);}
int clamp(int i,size_t n){return std::max(0,std::min(i,int(n)-1));}
std::string prefix(const std::string& s,size_t chars){size_t i=0,n=0;while(i<s.size()&&n<chars){unsigned c=(unsigned char)s[i];i+=c<128?1:c<224?2:c<240?3:4;++n;}return s.substr(0,i);}
size_t characters(const std::string& s){return size_t(std::count_if(s.begin(),s.end(),[](unsigned char c){return (c&192)!=128;}));}
std::string clipped(const std::string& s,size_t chars){std::string out=prefix(s,chars);return out.size()<s.size()?out+"…":out;}
uint32_t alpha(uint32_t c,double a){return (c&0xffffff)|(uint32_t(std::max(0.0,std::min(255.0,double(c>>24)*a)))<<24);}
uint32_t brand(const std::string& s){std::string n=lower(s);const std::pair<const char*,uint32_t> b[]={{"netflix",0xffb20710},{"youtube",0xffc4302b},{"prime",0xff17689c},{"amazon",0xff17689c},{"disney",0xff113ccf},{"spotify",0xff1db954},{"plex",0xffe5a00d},{"apple",0xff1d1d1f},{"hulu",0xff1ce783},{"max",0xff5b2c8d},{"paramount",0xff0064ff},{"browser",0xff3b82f6},{"twitch",0xff9146ff},{"kodi",0xff17b2e7},{"jellyfin",0xff00a4dc},{"crunchyroll",0xfff47521},{"stan",0xff0072ff},{"binge",0xffff5a1f},{"kayo",0xff00d67f},{"9now",0xff1b4dff},{"7plus",0xffe60028},{"iview",0xff0066cc},{"abc",0xff0066cc},{"sbs",0xfff59e0b},{"10play",0xff00a3e0},{"tubi",0xfffa382f},{"pluto",0xffeab308},{"bbc",0xffff4c98},{"itv",0xff00b5ad},{"vimeo",0xff1ab7ea},{"tidal",0xff0ea5e9},{"deezer",0xffa238ff},{"foxtel",0xfff97316},{"optus",0xff00a896},{"peacock",0xff0ea5e9},{"dazn",0xffc0c800}};for(auto v:b)if(n.find(v.first)!=std::string::npos)return v.second;uint32_t h=0;for(unsigned char c:n)h=h*31+c;return 0xff000000|((48+h%80)<<16)|((48+(h/97)%80)<<8)|(64+(h/7919)%96);}
bool isWordChar(char c){return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_';}
bool hasSub(const std::string& s,const char* k){return s.find(k)!=std::string::npos;}
std::string normPort(const std::string& s){std::string out;for(unsigned char c:s){if(c==' '||c=='\t'||c=='\r'||c=='\n'||c=='_'||c=='-')continue;if(c>='A'&&c<='Z')out+=char(c+32);else out+=char(c);}return out;}
bool isI18nCode(const std::string& s){size_t i=0;while(i<s.size()&&s[i]>='A'&&s[i]<='Z')++i;if(i<2||i>4)return false;size_t d=0;while(i<s.size()&&s[i]>='0'&&s[i]<='9'){++i;++d;}return i==s.size()&&d>=4;}
std::string customNameFor(const J& names,const std::string& key){if(!names.is<O>()||key.empty())return "";std::string v=trim(str(names,key));if(!v.empty())return v;const std::string kLow=lower(key);v=trim(str(names,kLow));if(!v.empty())return v;for(const auto& kv:names.get<O>())if(kv.second.is<std::string>()&&lower(kv.first)==kLow){v=trim(kv.second.get<std::string>());if(!v.empty())return v;}return "";}
void eraseCustomName(O& map,const std::string& key){const std::string kLow=lower(key);for(auto it=map.begin();it!=map.end();){if(it->first==key||lower(it->first)==kLow)it=map.erase(it);else ++it;}}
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
struct Item{std::string id,name,portName,icon,device,rename,displayname2,displayname,displayName,runAs,homeKey;bool connected=false,signalKnown=false,locked=false,launchable=false;};
struct LauncherEntry{std::string id,name,renderer,description;bool builtin;LauncherEntry(const std::string& i,const std::string& n,const std::string& r,const std::string& d,bool b):id(i),name(n),renderer(r),description(d),builtin(b){}};
struct Group{std::string name;int start=0,count=0;};
struct Row{std::string key,label,value,hint,id;};
struct Hit{int x,y,w,h,index,page;};
using Canvas=themes::Canvas;
}
struct Shell::Impl {
 enum Page{Dock,Shortcuts,Apps,SettingsRoot,SettingsApps,SettingsInputs,Keyboard,TVSettings,SettingsGroups,SettingsGroup,SettingsMembers,SettingsDeleteGroup,SettingsInputOrder,SettingsFavoriteOrder,SettingsSideloaded,SettingsRemoveNativeApp,SettingsNativeApp,SettingsNativeAppLog,SettingsLaunchers,Favorites};
 enum NameKind{InputName,CreateGroup,RenameGroup,WeatherServer};
 NameKind nameKind=InputName;int groupIndex=0,editorReturnIndex=0;std::string removeNativeId,removeNativeName,nativeLogStatus;std::vector<std::string> nativeLogLines;int nativeLogScroll=0;
 native_settings::Controller tv;
 int networkMode=0,networkLink=-1,bluetoothCount=-1;uint64_t nextNetwork=0,nextWeather=0;
 J weather;std::string weatherEndpoint,weatherRequestEndpoint;std::future<std::string> weatherRequest;bool weatherCacheLoaded=false;
 uint64_t nextSettings=0;unsigned navigationStep=0,plexStep=0;bool navigationFailed=false,plexFailed=false,plexDispatch=false,plexAccepted=false,settingsTrialStepped=false;
 int tvStepIndex=-1; // legacy-row focus to restore after an immediate step settles
 int plexIndex=0;std::vector<std::string> plexOrder;
 int assets=-1,state=-1,lock=-1;Hooks hooks;fmtv_raster *raster=nullptr;
 J nativeInputs;bool nativeFresh=false,sourceReady=false,bootSwitchPending=false,bootAppPending=true,bootAppWake=false,autoLaunch=false;std::string nativeInputBytes;
 J prefs=defaults();bool broken=false,active=true,dirty=true,payload=false,idle=false,snapshot=false,autoBoot=false;unsigned rev=0;uint64_t now=0,lastActivity=0,toastUntil=0,autoAt=0,nextCatalog=0,lastRender=0;int64_t wall=0,minute=-1;
 std::set<std::string> liveIds;
 bool noSignal=false;std::string noSignalId,noSignalLabel;unsigned noSignalStep=0,idleStep=0;
 enum TileInteraction{TileNormal,TilePressed,TileMenu,TileRearrange};
 TileInteraction tileInteraction=TileNormal;
 std::string tileContextId;
 int tileMenuIndex=0;
 uint64_t tilePressedAt=0;
 static constexpr uint64_t tileHoldMs=650;
 Page page=Dock;int dock=0,shortcut=0,favorite=0,index=0,kb=0;uint32_t held=0;std::string toast,autoId,draft,nameId,lastCatalog,artBefore,currentArt;uint64_t artAt=0,panAt=0;int pan=0,panFrom=0,panTo=0;
 int appsScroll=0,appsScrollFrom=0,appsScrollTo=0;uint64_t appsScrollAt=0;bool appsScrollInit=false;
 Page focusPage=Dock;int focusX=0,focusY=0,focusW=0,focusFromX=0,focusFromY=0,focusFromW=0,focusToX=0,focusToY=0,focusToW=0;uint64_t focusAt=0;bool focusInit=false;
 std::vector<Item> all,allInputs,inputs,apps,overlay;std::vector<Group> groups;std::vector<Hit> hits;
 std::vector<LauncherEntry> installedLaunchers;std::string lastLaunchers;
 explicit Impl(int a,int s,Hooks h):hooks(h){resetDefaultLaunchers();try{assets=ownedDirectory(a,false);state=ownedDirectory(s,true);lock=openat(state,"alvidaa.lock",O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);struct stat ls;if(lock<0||fstat(lock,&ls)||!S_ISREG(ls.st_mode)||ls.st_uid!=geteuid()||ls.st_nlink!=1||(ls.st_mode&0077)||flock(lock,LOCK_EX|LOCK_NB))throw std::runtime_error("native UI already owned");try{std::string data=readFile(state,"alvidaa-prefs.json",true);if(!data.empty()){J saved=parse(data);validatePrefs(saved);for(const auto& kv:saved.get<O>())prefs.get<O>()[kv.first]=kv.second;}}catch(...){broken=true;toast="Preferences could not be read; original file preserved";toastUntil=UINT64_MAX;}try{std::string ldata=readFile(state,"launchers.json",true);if(!ldata.empty())loadLaunchers(ldata);}catch(...){}page=firstHomePage();positionHome(true);}catch(...){if(lock>=0)close(lock);if(state>=0)close(state);if(assets>=0)close(assets);throw;}}
 ~Impl(){if(weatherRequest.valid())weatherRequest.wait();if(raster)fmtv_raster_close(raster);if(lock>=0)close(lock);if(state>=0)close(state);if(assets>=0)close(assets);}
 void notify(const std::string& s){toast=s;toastUntil=now+2500;dirty=true;if(!hooks.navigationOnly&&!hooks.plexTrial&&hooks.announce)hooks.announce(hooks.context,s);}
 bool save(const J& next){if(hooks.navigationOnly||hooks.plexTrial)return false;if(broken){notify("Preferences are read-only: repair the preserved file first");return false;}try{validatePrefs(next);const std::string body=next.serialize();if(body.size()>131072)throw std::runtime_error("preference size");atomicFile(state,body);prefs=next;rebuild();dirty=true;return true;}catch(const DurabilityUncertain&){prefs=next;rebuild();notify("Settings saved; restart durability uncertain");return true;}catch(...){notify("Could not save settings");return false;}}
 bool set(const std::string& k,const J& v){J next=prefs;next.get<O>()[k]=v;return save(next);}
 bool visible(const Item& item)const{A only=array(prefs,"alvidaa_only_apps");return item.id!="206"&&item.id!="vidaa-home"&&(only.empty()?!inList(array(prefs,"alvidaa_hidden_apps"),item):inList(only,item));}
 bool inList(const A& list,const Item& item)const{for(const J& j:list)if(j.is<std::string>()&&(j.get<std::string>()==item.id||lower(j.get<std::string>())==lower(item.name)))return true;return false;}
 bool inInputList(const A& list,const Item& in)const{const std::string id=lower(trim(in.id)),nm=lower(trim(in.name)),pn=lower(trim(in.portName)),rn=lower(trim(in.rename));for(const J& j:list){if(!j.is<std::string>())continue;const std::string entry=lower(trim(j.get<std::string>()));if(!entry.empty()&&(entry==id||(!nm.empty()&&entry==nm)||(!pn.empty()&&entry==pn)||(!rn.empty()&&entry==rn)))return true;}return false;}
 bool inputVisible(const Item& in)const{return !inInputList(array(prefs,"alvidaa_hidden_inputs"),in);}
 std::vector<Item> orderedInputs()const{
  std::vector<Item> out=allInputs;const A order=array(prefs,"alvidaa_input_order");if(order.empty())return out;
  std::vector<std::string> keys;for(const J& j:order)if(j.is<std::string>()){std::string k=lower(trim(j.get<std::string>()));if(!k.empty()&&std::find(keys.begin(),keys.end(),k)==keys.end())keys.push_back(k);}
  auto rank=[&](const Item& in)->size_t{const std::string k=lower(trim(in.id));for(size_t i=0;i<keys.size();++i)if(keys[i]==k)return i;return keys.size();};
  std::stable_sort(out.begin(),out.end(),[&](const Item& a,const Item& b){return rank(a)<rank(b);});
  return out;
 }
 std::string resolvedVendorInputName(const Item& in)const{
  const std::string portNameNorm=normPort(in.portName),portIdNorm=normPort(in.id);
  auto isMeaningful=[&](const std::string& val)->bool{
   const std::string v=trim(val);
   if(v.empty()||isI18nCode(v))return false;
   const std::string vn=normPort(v);
   if(!portNameNorm.empty()&&vn==portNameNorm)return false;
   if(!portIdNorm.empty()&&vn==portIdNorm)return false;
   return true;
  };
  for(const std::string* candidate:{&in.rename,&in.device,&in.displayname2,&in.displayname,&in.displayName}){
   if(isMeaningful(*candidate))return trim(*candidate);
  }
  const std::string port=trim(in.portName);
  if(!port.empty()&&!isI18nCode(port))return port;
  for(const std::string* fallback:{&in.device,&in.displayname2,&in.displayname,&in.displayName,&in.rename,&in.name,&in.id}){
   const std::string v=trim(*fallback);
   if(!v.empty())return v;
  }
  return in.id;
 }
 bool hasCustomInputName(const Item& in)const{
  const J& names=field(prefs,"alvidaa_custom_names");
  for(const std::string* k:{&in.id,&in.portName,&in.name,&in.device,&in.displayname2,&in.displayname,&in.displayName,&in.rename}){
   if(!customNameFor(names,*k).empty())return true;
  }
  return false;
 }
 template<class M>
 void eraseCustomInputNames(M& map,const Item& in)const{
  for(const std::string* k:{&in.id,&in.portName,&in.name,&in.device,&in.displayname2,&in.displayname,&in.displayName,&in.rename}){
   if(!k->empty())eraseCustomName(map,*k);
  }
 }
 std::string inputName(const Item& in)const{
  const J& names=field(prefs,"alvidaa_custom_names");
  for(const std::string* k:{&in.id,&in.portName,&in.name,&in.device,&in.displayname2,&in.displayname,&in.displayName,&in.rename}){
   std::string c=customNameFor(names,*k);
   if(!c.empty())return c;
  }
  return resolvedVendorInputName(in);
 }
 std::string hwArtFor(const Item& in)const{
  for(const std::string& candidate:{inputName(in),in.device,in.displayname2,in.displayname,in.displayName,in.rename,in.name}){std::string m=matchHwAsset(candidate);if(!m.empty())return "hw_"+m;}
  return "hw_hdmi";
 }
 std::string wallpaperId()const{std::string w=trim(str(prefs,"alvidaa_wallpaper","fjord"));return w.empty()?"fjord":w;}
 bool fjordDaylight()const{
  // Use fresh local weather when available; the clock fallback needs no feed.
  const double age=double(wall)/1000-number(weather,"updated");
  if(boolean(prefs,"alvidaa_show_weather")&&validWeather(weather)&&age>=-300&&age<=1800)
   return boolean(weather,"daylight");
  time_t seconds=time_t(wall/1000);struct tm local{};
  if(!localtime_r(&seconds,&local))return false;
  return local.tm_hour>=7&&local.tm_hour<19;
 }
 bool fjordDayAsset()const{
  struct stat st{};
  return fstatat(assets,"wallpaper_fjord_day.rgba",&st,AT_SYMLINK_NOFOLLOW)==0&&S_ISREG(st.st_mode)&&st.st_size>12;
 }
 std::string wallpaperLabel()const{const std::string w=wallpaperId();return w=="waves"?"Obsidian Waves":w=="minimal"?"Minimal Dark":"Nordic Fjord";}
 std::string themeId()const{std::string t=trim(str(prefs,"alvidaa_theme","alvidaa"));return t.empty()?"alvidaa":t;}
 const themes::ThemeSpec& currentTheme()const{return themes::find(themeId());}
 std::string themeLabel()const{return currentTheme().label;}
 bool nativeSettingsEnabled()const{return boolean(prefs,"alvidaa_native_settings",true);}
 static bool isValidLauncherId(const std::string& id){if(id=="default")return true;if(id.empty()||id.size()>48||id=="builtin")return false;char c0=id[0];if(!((c0>='a'&&c0<='z')||(c0>='0'&&c0<='9')))return false;for(size_t i=1;i<id.size();++i){char c=id[i];if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;}return true;}
 void resetDefaultLaunchers(){installedLaunchers.clear();installedLaunchers.push_back({"default","Built-in (Alvidaa)","directfb","Built-in DirectFB/GLES3 Lane 4 launcher",true});}
 std::string activeLauncherId()const{std::string lid=trim(str(prefs,"active_launcher","default"));return lid.empty()?"default":lid;}
 std::string launcherLabelFor(const std::string& id)const{for(const LauncherEntry& le:installedLaunchers)if(le.id==id)return le.name;return id=="default"||id.empty()?"Built-in (Alvidaa)":id;}
 bool loadLaunchers(const std::string& data){
  try{
   J root=parse(data);
   if(!field(root,"launchers").is<A>())return false;
   const A& arr=array(root,"launchers");
   if(arr.size()>33)return false;
   std::vector<LauncherEntry> next;
   next.push_back({"default","Built-in (Alvidaa)","directfb","Built-in DirectFB/GLES3 Lane 4 launcher",true});
   std::set<std::string> seen;seen.insert("default");
   for(const J& item:arr){
    if(!item.is<O>())continue;
    std::string id=str(item,"id"),name=str(item,"name"),renderer=str(item,"renderer","directfb"),desc=str(item,"description");
    if(id=="default"){
     if(!name.empty()&&name.size()<=64)next[0].name=name;
     if(!desc.empty()&&desc.size()<=256)next[0].description=desc;
     continue;
    }
    if(!isValidLauncherId(id)||name.empty()||name.size()>64||!seen.insert(id).second)continue;
    if(renderer!="directfb"&&renderer!="sdl2"&&renderer!="fmtv-pipe")continue;
    if(desc.size()>256)desc.resize(256);
    next.push_back({id,name,renderer,desc,false});
   }
   installedLaunchers.swap(next);lastLaunchers=data;
   if(page==SettingsLaunchers)index=clamp(index,rows().size());
   dirty=true;return true;
  }catch(...){return false;}
 }
 bool selectLauncher(const std::string& targetId,bool physical){
  if(hooks.navigationOnly||hooks.plexTrial||hooks.journeyTrial)return false;
  const LauncherEntry* entry=nullptr;
  for(const LauncherEntry& le:installedLaunchers)if(le.id==targetId){entry=&le;break;}
  if(!entry){notify("Launcher is not installed");return false;}
  const std::string prev=activeLauncherId();
  if(targetId==prev){notify("Already using "+entry->name);return true;}
  if(!set("active_launcher",J(targetId)))return false;
  if(hooks.action){
   if(!action(SelectLauncher,targetId,physical)){
    set("active_launcher",J(prev));
    return false;
   }
   notify("Switching to "+entry->name+"…");
   return true;
  }
  notify("Launcher set to "+entry->name);
  return true;
 }
 uint32_t themeAccent()const{return currentTheme().accent;}
 void openTvSettings(bool physical){if(nativeSettingsEnabled())go(TVSettings);else action(Settings,"stock-settings",physical);}
 bool isBootInput(const Item& in)const{const std::string target=lower(trim(str(prefs,"alvidaa_boot_input")));return !target.empty()&&lower(trim(in.id))==target;}
 const Item* resolveBootInput()const{for(const Item& in:allInputs)if(isBootInput(in))return &in;return nullptr;}
 std::string bootInputLabel()const{const std::string target=trim(str(prefs,"alvidaa_boot_input"));if(target.empty())return "Off";const Item* m=resolveBootInput();return m?inputName(*m):target;}
 bool bootAppEligible(const Item& app)const{
  return visible(app)&&!app.locked&&(app.launchable||app.id=="42");
 }
 const Item* resolveBootApp()const{
  const std::string id=str(prefs,"alvidaa_boot_app");
  for(const Item& app:all)if(app.id==id&&bootAppEligible(app))return &app;
  return nullptr;
 }
 std::string bootAppLabel()const{
  const std::string id=str(prefs,"alvidaa_boot_app");
  if(id.empty())return "Off";
  const Item* app=resolveBootApp();
  return app?app->name:"Unavailable";
 }
 void armBootApp(){
  if(!bootAppPending||hooks.navigationOnly||hooks.plexTrial||hooks.settingsTrial||hooks.journeyTrial)return;
  const Item* app=resolveBootApp();
  if(!app)return;
  bootAppPending=false;
  if(hooks.guardBootApp){
   if(hooks.bootIdentity.empty()){notify("Default boot app skipped: boot identity unavailable");return;}
   try{
    const std::string attempted=readFile(state,"boot-app-attempt",true);
    if(attempted==hooks.bootIdentity){if(!bootAppWake)return;}
    else atomicFile(state,hooks.bootIdentity,"boot-app-attempt");
   }catch(...){notify("Default boot app skipped: could not record boot attempt");return;}
  }
  autoId=app->id;autoAt=now+3000;autoLaunch=true;autoBoot=false;dirty=true;
 }
 std::vector<Item> favorites()const{
  std::vector<Item> out;std::set<std::string> seen;
  for(const J& id:array(prefs,"alvidaa_favorites"))for(const Item& a:apps)if(id.is<std::string>()&&a.id==id.get<std::string>()){if(seen.insert(a.id).second)out.push_back(a);break;}
  return out;
 }
 bool toggleInputVisibility(const Item& item){
  bool vis=inputVisible(item);if(vis&&inputs.size()<=1){notify("Keep at least one input");return false;}A hidden=array(prefs,"alvidaa_hidden_inputs");const std::string idLow=lower(trim(item.id)),nmLow=lower(trim(item.name)),pnLow=lower(trim(item.portName)),rnLow=lower(trim(item.rename));A keep;for(const J& j:hidden){if(!j.is<std::string>())continue;const std::string e=lower(trim(j.get<std::string>()));if(e==idLow||(!nmLow.empty()&&e==nmLow)||(!pnLow.empty()&&e==pnLow)||(!rnLow.empty()&&e==rnLow))continue;keep.push_back(j);}if(vis)keep.push_back(J(item.id));return set("alvidaa_hidden_inputs",J(keep));
 }
 bool moveDockInput(const std::string& id,int direction){
  const int next=dock+direction;
  if(next<0||size_t(next)>=inputs.size()||inputs[size_t(dock)].id!=id)return false;
  auto ordered=orderedInputs();
  const auto from=std::find_if(ordered.begin(),ordered.end(),[&](const Item& item){return item.id==id;});
  const auto to=std::find_if(ordered.begin(),ordered.end(),[&](const Item& item){return item.id==inputs[size_t(next)].id;});
  if(from==ordered.end()||to==ordered.end())return false;
  std::iter_swap(from,to);
  A order;for(const Item& item:ordered)order.push_back(J(item.id));
  return set("alvidaa_input_order",J(order));
 }
 void clearTileInteraction(){
  tileInteraction=TileNormal;tileContextId.clear();dirty=true;
 }
 void openTileMenu(){
  tileInteraction=TileMenu;tileMenuIndex=0;dirty=true;
  if(hooks.announce)hooks.announce(hooks.context,"Rearrange");
 }
 std::string tileMenuLabel(int row)const{
  if(row==0)return "Rearrange";
  if(page==Dock){
   if(row==1)return "Hide input";
   const Item* in=findInput(tileContextId);
   return in&&isBootInput(*in)?"Clear default boot input":"Set as default boot input";
  }
  if(row==1)return "Remove from favorites";
  return str(prefs,"alvidaa_boot_app")==tileContextId?"Clear default boot app":"Set as default boot app";
 }
 void selectTileMenu(){
  if(tileMenuIndex==0){tileInteraction=TileRearrange;dirty=true;return;}
  if(page==Dock){
   const Item* in=findInput(tileContextId);
   if(!in){clearTileInteraction();return;}
   if(tileMenuIndex==1){
    if(toggleInputVisibility(*in)){clearTileInteraction();notify("Input hidden");}
   }else{
    const bool clear=isBootInput(*in);
    if(!clear&&in->locked){notify("This input is locked");return;}
    if(set("alvidaa_boot_input",J(clear?"":in->id))){
     clearTileInteraction();notify(clear?"Default boot input cleared":str(prefs,"alvidaa_boot_app").empty()?"Default boot input saved":"Default boot input saved; boot app takes priority");
    }
   }
   return;
  }
  const auto app=std::find_if(apps.begin(),apps.end(),[&](const Item& item){return item.id==tileContextId;});
  if(app==apps.end()){clearTileInteraction();return;}
  const std::string id=app->id;
  if(tileMenuIndex==1){
   A pinned=array(prefs,"alvidaa_favorites");
   pinned.erase(std::remove_if(pinned.begin(),pinned.end(),[&](const J& item){return item.is<std::string>()&&item.get<std::string>()==id;}),pinned.end());
   if(set("alvidaa_favorites",J(pinned))){
    clearTileInteraction();notify("Removed from favorites");
   }
   return;
  }
  const bool clear=str(prefs,"alvidaa_boot_app")==id;
  if(!clear&&!bootAppEligible(*app)){notify("This app cannot be selected for boot");return;}
  if(set("alvidaa_boot_app",J(clear?"":id))){
   clearTileInteraction();notify(clear?"Default boot app cleared":"Default boot app saved");
  }
 }
 int moveFavorite(const std::string& id,int direction){
  auto fav=favorites();
  int at=-1;
  for(size_t i=0;i<fav.size();++i)if(fav[i].id==id){at=int(i);break;}
  const int next=at+direction;
  if(at<0||next<0||size_t(next)>=fav.size())return -1;
  std::swap(fav[size_t(at)],fav[size_t(next)]);
  A order;std::set<std::string> seen;
  for(const Item& app:fav){order.push_back(J(app.id));seen.insert(app.id);}
  for(const J& j:array(prefs,"alvidaa_favorites"))
   if(j.is<std::string>()&&seen.insert(j.get<std::string>()).second)order.push_back(j);
  return set("alvidaa_favorites",J(order))?next:-1;
 }
 static constexpr int tileMenuWidth=380,tileMenuRowHeight=62,tileMenuTop=548;
 int tileMenuX()const{return std::min(1808-tileMenuWidth,112+((page==Dock?dock:favorite)%6)*284);}
 int tileMenuY()const{return page==Dock?homeOffset(Dock)-pan+(favoriteCount()?424:332):tileMenuTop-pan;}
 int tileMenuRowY(int row)const{return tileMenuY()+52+row*tileMenuRowHeight;}
 size_t pendingFavoriteCount()const{if(payload)return 0;std::set<std::string> seen;for(const J& id:array(prefs,"alvidaa_favorites"))if(id.is<std::string>()&&!id.get<std::string>().empty())seen.insert(id.get<std::string>());return std::min(size_t(128),seen.size());}
 size_t favoriteCount()const{return payload?favorites().size():pendingFavoriteCount();}
 bool homePage()const{return page==Dock||page==Shortcuts||page==Favorites;}
 Page firstHomePage()const{return !hooks.navigationOnly&&!hooks.plexTrial&&!hooks.journeyTrial&&favoriteCount()&&nativeHome()?Favorites:Dock;}
 bool nativeHome()const{return themeId()=="alvidaa";}
 int homeOffset(Page row)const{if(!nativeHome())return 0;const int inputsOffset=favoriteCount()?1080:0;return row==Favorites?0:inputsOffset;}
 void positionHome(bool snap){
  if(!homePage())return;
  const int target=homeOffset(page);
  if(snap){pan=panFrom=panTo=target;panAt=now;}
  else if(target!=panTo){panFrom=pan;panTo=target;panAt=now;dirty=true;}
 }
 size_t shortcutCount()const{return 3;}

 std::vector<Item> nativeApps()const{std::vector<Item> out;for(const Item& a:all)if(a.id.compare(0,7,"native_")==0)out.push_back(a);return out;}
 std::string nativeAppMeta(const std::string& id)const{
  std::string out="id: "+(id.size()>7?id.substr(7):id);
  for(const Item& a:all)if(a.id==id){
   if(!a.runAs.empty())out+="   ·   runAs: "+a.runAs;
   if(!a.homeKey.empty())out+="   ·   homeKey: "+a.homeKey;
   break;
  }
  return out;
 }
 void rebuild(){
  const auto oldFavorites=favorites();const std::string focusedFavorite=page==Favorites&&size_t(favorite)<oldFavorites.size()?oldFavorites[size_t(favorite)].id:"";
  std::string focused=page==Apps&&size_t(index)<overlay.size()?overlay[size_t(index)].id:"";
  std::string focusedInput=!inputs.empty()&&dock>=0&&size_t(dock)<inputs.size()?inputs[size_t(dock)].id:"";
  std::vector<Item> ordered=orderedInputs();inputs.clear();for(const Item& in:ordered)if(inputVisible(in))inputs.push_back(in);if(inputs.empty()&&!ordered.empty())inputs=ordered;
  apps.clear();for(const Item& a:all)if(visible(a))apps.push_back(a);if(boolean(prefs,"alvidaa_recent_order",true)){const J& recent=field(prefs,"alvidaa_recent");std::stable_sort(apps.begin(),apps.end(),[&](const Item& a,const Item& b){return number(recent,a.id)>number(recent,b.id);});}overlay.clear();groups.clear();std::set<std::string> claimed;for(const J& g:array(prefs,"alvidaa_groups")){Group group;group.name=str(g,"name");group.start=int(overlay.size());for(const J& id:array(g,"apps"))for(const Item& a:apps)if(id.is<std::string>()&&a.id==id.get<std::string>()&&claimed.insert(a.id).second)overlay.push_back(a);group.count=int(overlay.size())-group.start;if(group.count)groups.push_back(group);}if(groups.empty()){overlay=apps;}else{Group other;other.name="Other apps";other.start=int(overlay.size());for(const Item& a:apps)if(claimed.insert(a.id).second)overlay.push_back(a);other.count=int(overlay.size())-other.start;if(other.count)groups.push_back(other);}
  dock=clamp(dock,inputs.size());if(!focusedInput.empty())for(size_t i=0;i<inputs.size();++i)if(inputs[i].id==focusedInput){dock=int(i);break;}
  shortcut=clamp(shortcut,shortcutCount());const auto currentFavorites=favorites();favorite=clamp(favorite,favoriteCount());for(size_t i=0;i<currentFavorites.size();++i)if(currentFavorites[i].id==focusedFavorite){favorite=int(i);break;}if(tileInteraction!=TileNormal){
   const auto& tiles=page==Dock?inputs:currentFavorites;
   auto selected=std::find_if(tiles.begin(),tiles.end(),[&](const Item& item){return item.id==tileContextId;});
   if((page!=Favorites&&page!=Dock)||selected==tiles.end())clearTileInteraction();
   else if(page==Dock)dock=int(selected-tiles.begin());
   else favorite=int(selected-tiles.begin());
  }
  if(page==Favorites&&!favoriteCount())page=Dock;
  if(homePage()&&homeOffset(page)!=panTo)positionHome(true);
  if(page==Apps){index=clamp(index,overlay.size());for(size_t i=0;i<overlay.size();i++)if(overlay[i].id==focused){index=int(i);break;}updateAppsScroll(false);}
  if((page==SettingsRemoveNativeApp||page==SettingsNativeApp||page==SettingsNativeAppLog)&&std::none_of(all.begin(),all.end(),[&](const Item& x){return x.id==removeNativeId;}))page=nativeApps().empty()?SettingsRoot:SettingsSideloaded;
  if(page==SettingsSideloaded&&nativeApps().empty())page=SettingsRoot;
  if(!homePage()&&page>=SettingsRoot&&page!=Keyboard&&page!=TVSettings&&page!=SettingsNativeAppLog)index=clamp(index,rows().size());
  syncArt();
 }
 void syncArt(){std::string next=inputs.empty()?"":inputs[size_t(dock)].icon;if(next!=currentArt){artBefore=currentArt;currentArt=next;artAt=now;dirty=true;}}
 int computeAppsScroll(int *maxScrollOut=nullptr)const{
  int y=0,target=0;
  if(groups.empty()){
   if(!overlay.empty())target=(clamp(index,overlay.size())/7)*192;
   y=((int(overlay.size())+6)/7)*192;
  }else for(const Group& g:groups){
   y+=48;
   for(int i=0;i<g.count;i++)if(g.start+i==index)target=y+(i/7)*192;
   y+=((g.count+6)/7)*192+24;
  }
  int maxScroll=std::max(0,y-744);
  if(maxScrollOut)*maxScrollOut=maxScroll;
  return std::max(0,std::min(target-384,maxScroll));
 }
 void updateAppsScroll(bool snap){
  int target=computeAppsScroll();
  if(snap||!appsScrollInit||hooks.navigationOnly||hooks.plexTrial||hooks.journeyTrial){
   appsScroll=appsScrollFrom=appsScrollTo=target;appsScrollAt=now;appsScrollInit=true;
  }else if(target!=appsScrollTo){
   appsScrollFrom=appsScroll;appsScrollTo=target;appsScrollAt=now;dirty=true;
  }
 }
 void trackFocusBar(int x,int y,int w,bool snapY=false){
  if(!focusInit||focusPage!=page||hooks.navigationOnly||hooks.plexTrial||hooks.journeyTrial){
   focusPage=page;focusX=focusFromX=focusToX=x;focusY=focusFromY=focusToY=y;focusW=focusFromW=focusToW=w;focusAt=now;focusInit=true;
   return;
  }
  if(snapY){focusY=focusFromY=focusToY=y;}
  if(x!=focusToX||y!=focusToY||w!=focusToW){
   focusFromX=focusX;focusFromY=focusY;focusFromW=focusW;focusToX=x;focusToY=y;focusToW=w;focusAt=now;
  }
 }
 void armBootSwitch(){
  if(!str(prefs,"alvidaa_boot_app").empty()||snapshot)return;
  autoLaunch=false;
  const Item* boot=resolveBootInput();
  if(boot){for(size_t i=0;i<inputs.size();i++)if(inputs[i].id==boot->id){dock=int(i);break;}autoId=boot->id;autoAt=now+3000;autoBoot=true;syncArt();dirty=true;}
  else if(boolean(prefs,"alvidaa_auto_switch")){std::vector<Item> live;for(const Item& input:inputs)if(input.connected)live.push_back(input);if(live.size()==1){autoId=live[0].id;autoAt=now+3500;autoBoot=false;dirty=true;}}
 }
 bool loadCatalog(const std::string& data){try{J root=parse(data);if(nativeInputs.is<A>()){root.get<O>()["inputs"]=nativeInputs;root.get<O>()["snapshot"]=J(!nativeFresh);}std::vector<Item> na,ni;for(int category=0;category<2;category++){const char* name=category?"inputs":"apps";if(!field(root,name).is<A>()||array(root,name).size()>128)throw std::runtime_error("catalog list");std::set<std::string> ids;for(const J& row:array(root,name)){Item item;item.locked=boolean(row,"locked")||boolean(row,"sourceLocked");item.launchable=!category&&boolean(row,"launchable");item.id=str(row,"id",str(row,category?"sourceId":"appId"));item.name=str(row,"name",str(row,"title",str(row,"appName")));if(!category){std::string ra=str(row,"runAs"),hk=str(row,"homeKey");if(ra.size()<=16)item.runAs=ra;if(hk.size()<=16)item.homeKey=hk;}if(category){item.portName=item.name;item.rename=str(row,"rename");item.device=str(row,"deviceName");item.displayname2=str(row,"displayname2");item.displayname=str(row,"displayname");item.displayName=str(row,"displayName");if(item.name.empty())item.name=str(row,"displayname2",str(row,"rename",item.device));for(const char *key:{"connected","hasSignal","has_signal","is_signal"}){const J& value=field(row,key);if(value.is<bool>()){item.connected=value.get<bool>();item.signalKnown=true;break;}if(value.is<double>()&&(value.get<double>()==0||value.get<double>()==1)){item.connected=value.get<double>()==1;item.signalKnown=true;break;}if(value.is<std::string>()&&(value.get<std::string>()=="0"||value.get<std::string>()=="1")){item.connected=value.get<std::string>()=="1";item.signalKnown=true;break;}}}if(item.name.empty())item.name=item.id;item.icon=str(row,"iconKey");if(item.id.empty()||item.id.size()>80||item.name.size()>240||item.device.size()>240||item.rename.size()>240||item.displayname2.size()>240||item.displayname.size()>240||item.displayName.size()>240||!ids.insert(item.id).second)throw std::runtime_error("catalog item");if(item.icon.size()>80||item.icon.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)throw std::runtime_error("catalog icon");if(!category && item.icon.empty())item.icon=appIcon(assets,item.id,item.name);
  (category?ni:na).push_back(item);}}
  // Catalog refresh must not redirect a membership/visibility edit to another app.
  std::string selectedRow;
  if(page==SettingsApps||page==SettingsFavoriteOrder||page==SettingsMembers||page==SettingsInputs||page==SettingsInputOrder||page==SettingsSideloaded){const auto previous=rows();if(index>=0&&size_t(index)<previous.size())selectedRow=previous[size_t(index)].id;}
  bool hadPayload=payload,initial=!payload||(!sourceReady&&!ni.empty());sourceReady=sourceReady||!ni.empty();std::string oldSource=inputs.empty()?"":inputs[size_t(dock)].id;all.swap(na);allInputs.swap(ni);snapshot=boolean(root,"snapshot");payload=true;lastCatalog=data;if(snapshot&&!autoLaunch){autoAt=0;autoBoot=false;}
  rebuild();
  std::set<std::string> nextLive;for(const Item& in:inputs)if(in.connected)nextLive.insert(in.id);
  const bool liveChanged=!hadPayload||nextLive!=liveIds;
  if(liveChanged){liveIds=nextLive;lastActivity=now;idle=false;idleStep=0;}
  if(initial){dock=0;bool found=false;for(size_t i=0;i<inputs.size();i++)if(inputs[i].connected){dock=int(i);found=true;break;}if(!found){std::string last=str(prefs,"alvidaa_last_used");for(size_t i=0;i<inputs.size();i++)if(inputs[i].id==last)dock=int(i);}bootSwitchPending=false;armBootSwitch();syncArt();}
  else {for(size_t i=0;i<inputs.size();i++)if(inputs[i].id==oldSource){dock=int(i);break;}if(bootSwitchPending&&sourceReady&&!snapshot){bootSwitchPending=false;armBootSwitch();}else if(autoAt&&!autoLaunch){if(autoBoot){bool present=std::any_of(allInputs.begin(),allInputs.end(),[&](const Item& x){return x.id==autoId;});if(!present){autoAt=0;autoBoot=false;}}else{std::vector<Item> live;for(const Item& input:inputs)if(input.connected)live.push_back(input);if(live.size()!=1||live[0].id!=autoId){autoAt=0;autoBoot=false;}}}syncArt();}
  if(autoAt&&autoLaunch&&!resolveBootApp()){autoAt=0;autoLaunch=false;}
  armBootApp();
  if(!selectedRow.empty()){const auto current=rows();for(size_t i=0;i<current.size();++i)if(current[i].id==selectedRow){index=int(i);break;}}
  dirty=true;return true;
 }catch(...){notify("Invalid input/app catalog; keeping last known data");return false;}}
 void go(Page next){if(next!=TVSettings&&tv.pending()&&!tv.suspend()){page=TVSettings;index=0;notify("Settings cleanup is not acknowledged; ownership retained");return;}if(page==TVSettings&&next!=TVSettings&&!tv.suspend())return;if(next==TVSettings)tv.enter(now);const bool previousHome=homePage();if(tileInteraction!=TileNormal)clearTileInteraction();page=next;index=0;focusInit=false;if(next==Apps)updateAppsScroll(true);if(homePage())positionHome(!previousHome);else if(previousHome)pan=panFrom=panTo;dirty=true;}
 bool action(Action what,const std::string& id,bool physical){
  if(hooks.navigationOnly||(hooks.plexTrial&&(!plexDispatch||what!=Launch||id!=hooks.trialApp||!physical)))return false;
  if((what==RemoveNativeApp||what==ViewNativeAppLog)&&hooks.journeyTrial)return false;
  if(tv.pending()){notify("Settings operation is unsettled; ownership transfer blocked");return false;}
  if(what==Launch||what==Input){const auto& list=what==Launch?all:allInputs;auto item=std::find_if(list.begin(),list.end(),[&](const Item& x){return x.id==id;});if(item==list.end()){notify("Item is no longer in the current catalog");return false;}if(item->locked){notify("This item is locked");return false;}
   if(what==Launch&&!item->launchable&&item->id!="42"){notify("This app cannot be launched from alvidaa yet");return false;}}
  if(what==RemoveNativeApp||what==ViewNativeAppLog){if(id.compare(0,7,"native_")!=0||std::none_of(all.begin(),all.end(),[&](const Item& x){return x.id==id;})){notify("App is no longer in the current catalog");return false;}}
  bool ok=hooks.action&&hooks.action(hooks.context,what,id,physical);if(!ok){notify(what==Launch?"App launch is not qualified for this device":what==Input?"Input is unavailable or locked":what==Settings?(id=="stock-settings"?"Stock TV Settings handoff is unavailable":"Native TV settings are not connected"):what==AdjustSetting?"Native setting change was rejected":what==RemoveNativeApp?"Could not remove sideloaded app":what==ViewNativeAppLog?"Could not load app log":what==SelectLauncher?"Could not switch launcher":"Return to TV is not connected");return false;}if(hooks.plexTrial){plexAccepted=true;return true;}J next=prefs;if(what==Input)next.get<O>()["alvidaa_last_used"]=J(id);if(what==Launch&&boolean(prefs,"alvidaa_recent_order",true)){O recent=field(next,"alvidaa_recent").get<O>();recent[id]=J(double(wall));while(recent.size()>40){auto oldest=recent.begin();for(auto i=recent.begin();i!=recent.end();++i)if(i->second.get<double>()<oldest->second.get<double>())oldest=i;recent.erase(oldest);}next.get<O>()["alvidaa_recent"]=J(recent);}if(what==Input||what==Launch)save(next);return true;}
 std::vector<Row> rows()const{std::vector<Row> out;if(page==TVSettings){
  const auto list=tv.rows();for(size_t i=0;i<list.size();++i){const auto& row=list[i];std::string value=row.value,hint=row.hint;int legacy=tv.itemLegacy(i);if(!tv.hasAdapter()&&legacy>=0){const auto& c=native_settings::controls[legacy];int v=0,lo=0,hi=0,checked=0;bool available=hooks.setting&&hooks.setting(hooks.context,unsigned(legacy),v,lo,hi)&&native_settings::next(unsigned(legacy),v,lo,hi,1,checked);value=available?(c.toggle?(v?"On":"Off"):std::to_string(v)):"Unavailable";hint=available?"Read-only: device write/restore is not qualified":"Native setting is unavailable";}out.push_back({"native",row.label,value,hint,""});}
  if(tv.screen()==native_settings::Controller::Screen::Categories)out.push_back({"stockSettings","Open stock TV Settings (temporary)","","Restores stock TV UI; press Home when done to return","stock-settings"});
 }
 else if(page==SettingsRoot){out.push_back({"auto","Auto-switch on boot",boolean(prefs,"alvidaa_auto_switch")?"On":"Off",!str(prefs,"alvidaa_boot_app").empty()?"Overridden by Default boot app":!trim(str(prefs,"alvidaa_boot_input")).empty()?"Overridden by Default boot input":"One live input; any key cancels",""});out.push_back({"apps","Apps",std::to_string(apps.size())+" shown","Visibility and pinned favorites",""});out.push_back({"inputs","Inputs",std::to_string(inputs.size())+" shown","Rename, show/hide and reorder inputs",""});if(!array(prefs,"alvidaa_only_apps").empty())out.push_back({"only","Only-list active","Clear","Allowlist overrides the hidden list",""});int m=int(number(prefs,"alvidaa_idle_minutes"));out.push_back({"idle","Idle screen",m?std::to_string(m)+" min":"Off","Any key wakes without activating",""});out.push_back({"clock","Clock format",boolean(prefs,"alvidaa_clock_12h")?"12-hour":"24-hour","Header and idle clock display",""});out.push_back({"wallpaper","Backdrop",wallpaperLabel(),"Nordic Fjord (day/night), Obsidian Waves or Minimal Dark",""});out.push_back({"boot_input","Default boot input",bootInputLabel(),str(prefs,"alvidaa_boot_app").empty()?"Switch to this input on boot (overrides Auto-switch)":"Overridden by Default boot app",""});out.push_back({"boot_app","Default boot app",bootAppLabel(),"Launch on power-up; press any key to cancel",""});out.push_back({"recent","Recently-used order",boolean(prefs,"alvidaa_recent_order",true)?"On":"Off","Order apps by recent launches",""});out.push_back({"groups","App groups",std::to_string(array(prefs,"alvidaa_groups").size()),"Create, rename and arrange membership",""});auto nat=nativeApps();if(!nat.empty())out.push_back({"sideloaded","Sideloaded apps",std::to_string(nat.size())+" installed","Inspect logs or remove sideloaded apps",""});out.push_back({"theme","Launcher theme",themeLabel(),"Alvidaa Classic, tvOS Home, Deskbox, Free My TV or Minimal Flat",""});out.push_back({"native_settings","Native TV settings",nativeSettingsEnabled()?"On":"Off (Stock)","Use built-in TV settings UI; Off opens stock TV Settings directly",""});out.push_back({"launcher","Launcher",launcherLabelFor(activeLauncherId()),installedLaunchers.size()>1?("Built-in (Alvidaa) or installed launchers ("+std::to_string(installedLaunchers.size())+" available) · OK: choose · ← →: switch"):"Built-in (Alvidaa) · install executable launchers under launchers/",""});out.push_back({"weather","Weather forecast",boolean(prefs,"alvidaa_show_weather")?"On":"Off","Local conditions and three-day forecast",""});if(boolean(prefs,"alvidaa_show_weather"))out.push_back({"weatherServer","Weather server",str(prefs,"alvidaa_weather_server").empty()?"Internet (automatic)":str(prefs,"alvidaa_weather_server"),"Optional LAN testing override",""});}
 else if(page==SettingsLaunchers){const std::string cur=activeLauncherId();for(const LauncherEntry& le:installedLaunchers){std::string hint=(le.renderer.empty()?"directfb":le.renderer)+(le.description.empty()?"":" · "+le.description);out.push_back({"launcherChoice",le.name,le.id==cur?"Active":"Switch",hint,le.id});}}
 else if(page==SettingsApps){for(const Item& a:all){if(a.id=="206"||a.id=="vidaa-home")continue;bool hidden=!visible(a),favorite=inList(array(prefs,"alvidaa_favorites"),a);out.push_back({"app",a.name,hidden?"Hidden":"Shown",!array(prefs,"alvidaa_only_apps").empty()?"Only-list overrides hidden apps; clear it in Home settings":favorite?"Pinned favorite":"OK: visibility    ← →: favorite",a.id});}
  std::stable_sort(out.begin(),out.end(),[](const Row& a,const Row& b){
   if(a.value!=b.value)return a.value=="Shown";
   return a.value=="Hidden"&&lower(a.label)<lower(b.label);
  });
  auto fav=favorites();if(fav.size()>1)out.push_back({"reorderFavorites","Reorder favorites",std::to_string(fav.size())+" pinned","Change favorite app order on the Favorites row",""});}
 else if(page==SettingsFavoriteOrder){const auto fav=favorites();for(size_t i=0;i<fav.size();++i)out.push_back({"favoriteOrderItem",std::to_string(i+1)+". "+fav[i].name,"‹ #"+std::to_string(i+1)+" ›","← →: move favorite left or right on Favorites",fav[i].id});}
 else if(page==SettingsInputs){const auto ordered=orderedInputs();for(const Item& in:ordered){bool vis=inputVisible(in),custom=hasCustomInputName(in),boot=isBootInput(in);std::string val=!vis?"Hidden":custom?"Custom":boot?"Boot":"Shown";std::string hint=(snapshot?"Saved status":in.connected?"Connected":in.signalKnown?"No signal":"Signal unknown")+std::string(boot?" · Boot default":"")+" · OK: rename · ← →: show/hide";out.push_back({"input",inputName(in),val,hint,in.id});if(custom)out.push_back({"reset","Reset name","",resolvedVendorInputName(in),in.id});}if(ordered.size()>1)out.push_back({"reorderInputs","Reorder inputs",array(prefs,"alvidaa_input_order").empty()?"Default":"Custom","Change input order on the Dock",""});}
 else if(page==SettingsInputOrder){const auto ordered=orderedInputs();for(size_t i=0;i<ordered.size();++i){const Item& in=ordered[i];bool vis=inputVisible(in);out.push_back({"inputOrderItem",std::to_string(i+1)+". "+inputName(in),vis?"‹ #"+std::to_string(i+1)+" ›":"Hidden","← →: move input up or down in Dock order",in.id});}if(!array(prefs,"alvidaa_input_order").empty())out.push_back({"resetInputOrder","Reset order","","Restore the TV's default input order",""});}
 else if(page==SettingsGroups){out.push_back({"createGroup","Create group","","Up to 32 groups; names up to 80 bytes",""});for(const J& g:array(prefs,"alvidaa_groups"))out.push_back({"group",str(g,"name"),std::to_string(array(g,"apps").size())+" members","Earlier groups claim shared apps first",""});}
 else if(page==SettingsGroup){out.push_back({"renameGroup","Rename group","","",""});out.push_back({"members","Members","","Select to add or remove apps",""});out.push_back({"deleteGroup","Delete group","","Apps are not deleted or hidden",""});}
 else if(page==SettingsDeleteGroup){out.push_back({"cancelDelete","Cancel","","Keep this group",""});out.push_back({"confirmDelete","Delete group","","Remove this group only",""});}
 else if(page==SettingsMembers){A gs=array(prefs,"alvidaa_groups");if(size_t(groupIndex)<gs.size()){A members=array(gs[size_t(groupIndex)],"apps");std::set<std::string> seen;for(const Item& a:all){if(a.id=="206"||a.id=="vidaa-home")continue;seen.insert(a.id);bool member=std::find(members.begin(),members.end(),J(a.id))!=members.end();out.push_back({"member",a.name,member?"Member":"Not a member",visible(a)?"OK: add/remove; earlier groups claim shared apps first":"Hidden app; membership does not change visibility",a.id});}for(const J& id:members)if(seen.insert(id.get<std::string>()).second)out.push_back({"member",id.get<std::string>(),"Member","Unavailable app; OK removes saved membership",id.get<std::string>()});}}
 else if(page==SettingsSideloaded){for(const Item& a:nativeApps()){std::string hint=!a.runAs.empty()?("runAs: "+a.runAs+(a.homeKey.empty()?"":" · homeKey: "+a.homeKey)+" · OK: manage"):"OK: view log or remove";out.push_back({"nativeApp",a.name,a.id.substr(7),hint,a.id});}}
 else if(page==SettingsNativeApp){const std::string slug=removeNativeId.size()>7?removeNativeId.substr(7):removeNativeId;out.push_back({"viewNativeLog","View last log","app-"+slug+".log","Read latest stdout/stderr lines from the TV",removeNativeId});out.push_back({"removeNativeApp","Remove "+removeNativeName,"","Deletes app files from the TV",removeNativeId});}
 else if(page==SettingsRemoveNativeApp){out.push_back({"cancelRemoveNative","Cancel","","Keep this app",""});out.push_back({"confirmRemoveNative","Remove "+removeNativeName,"","Deletes app files from the TV",removeNativeId});}
 return out;}
 void returnFromEditor(){Page target=nameKind==WeatherServer?SettingsRoot:nameKind==InputName?SettingsInputs:nameKind==CreateGroup?SettingsGroups:SettingsGroup;go(target);index=clamp(editorReturnIndex,rows().size());}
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
 const Item* findInput(const std::string& id)const{for(const Item& in:allInputs)if(in.id==id)return &in;return nullptr;}
 void finishName(){J next=prefs;std::string value=trim(draft);if(nameKind==WeatherServer){sockaddr_in address;if(!value.empty()&&!weatherAddress(value,address)){notify("Enter a private IPv4 address and port");return;}next.get<O>()["alvidaa_weather_server"]=J(value);}else if(nameKind==InputName){auto& cmap=next.get<O>()["alvidaa_custom_names"].get<O>();if(const Item* in=findInput(nameId))eraseCustomInputNames(cmap,*in);eraseCustomName(cmap,nameId);if(!value.empty())cmap[nameId]=J(value);}else{if(value.empty()||value.size()>80){notify("Enter a group name (1 to 80 bytes)");return;}A gs=array(prefs,"alvidaa_groups");if(nameKind==CreateGroup){if(gs.size()>=32){notify("Groups are full");return;}gs.push_back(J(O{{"name",J(value)},{"apps",J(A())}}));}else{if(size_t(groupIndex)>=gs.size()){go(SettingsGroups);return;}gs[size_t(groupIndex)].get<O>()["name"]=J(value);}next.get<O>()["alvidaa_groups"]=J(gs);}if(save(next))returnFromEditor();}
 void legacyAdjust(int,int){notify("Native setting changes require a qualified adapter");}
 void tvActivate(bool physical){if(tv.screen()==native_settings::Controller::Screen::Categories&&size_t(index)==tv.rows().size()){action(Settings,"stock-settings",physical);dirty=true;return;}auto before=tv.screen();const std::string title=tv.title();int legacy=tv.itemLegacy(size_t(index));if(!tv.hasAdapter()&&legacy>=0)legacyAdjust(legacy,1);else tv.activate(size_t(index));if(tv.screen()!=before||tv.title()!=title)index=0;dirty=true;}
 void tvNotice(){std::string text=tv.takeNotice();if(!text.empty()&&!volumeNotice(text))notify(text);}
 // Only a settled value moves to the slider; refusals and failures stay as text.
 bool volumeNotice(const std::string& text){
  if(!hooks.volume)return false;
  native_settings::Snapshot level,mute;
  if(!tv.current(native_settings::Contract::Volume,level))return false;
  const bool muted=tv.current(native_settings::Contract::Mute,mute)&&mute.value;
  if(text!="Volume "+std::to_string(level.value)&&text!=std::string("Mute ")+(muted?"On":"Off"))return false;
  if(!hooks.volume(hooks.context,level.value,muted))return false;
  toast.clear();toastUntil=0;dirty=true;
  if(hooks.announce)hooks.announce(hooks.context,text);
  return true;
 }
 void setting(int direction,bool physical=false){if(page==TVSettings){if(direction){int legacy=tv.itemLegacy(size_t(index));if(!tv.hasAdapter()&&legacy>=0)legacyAdjust(legacy,direction);else if(legacy>=0||tv.itemStepable(size_t(index))){if(tv.step(size_t(index),direction)&&tv.screen()!=native_settings::Controller::Screen::Items){tvStepIndex=index;index=0;}tvNotice();}else tv.adjust(direction);}else tvActivate(physical);dirty=true;return;}auto list=rows();if(index<0||size_t(index)>=list.size())return;Row row=list[size_t(index)];if(page==SettingsGroups||page==SettingsGroup||page==SettingsMembers||page==SettingsDeleteGroup){if(!direction)groupSetting(row);return;}if(row.key=="groups")go(SettingsGroups);else if(row.key=="sideloaded"){if(!direction)go(SettingsSideloaded);}else if(row.key=="nativeApp"){if(!direction){removeNativeId=row.id;removeNativeName=row.label;go(SettingsNativeApp);}}else if(row.key=="viewNativeLog"){if(!direction){if(action(ViewNativeAppLog,row.id,physical)){nativeLogLines.clear();nativeLogStatus="loading";nativeLogScroll=0;go(SettingsNativeAppLog);}}}else if(row.key=="removeNativeApp"){if(!direction)go(SettingsRemoveNativeApp);}else if(row.key=="cancelRemoveNative"){if(!direction)back();}else if(row.key=="confirmRemoveNative"){if(!direction){if(action(RemoveNativeApp,row.id,physical)){if(nativeApps().size()<=1)go(SettingsRoot);else go(SettingsSideloaded);}}}else if(row.key=="auto")set("alvidaa_auto_switch",J(!boolean(prefs,"alvidaa_auto_switch")));else if(row.key=="apps")go(SettingsApps);else if(row.key=="inputs")go(SettingsInputs);else if(row.key=="only")set("alvidaa_only_apps",J(A()));else if(row.key=="weatherServer"){if(!direction){nameKind=WeatherServer;draft=str(prefs,"alvidaa_weather_server");editorReturnIndex=index;kb=0;go(Keyboard);}}else if(row.key=="weather"){if(set("alvidaa_show_weather",J(!boolean(prefs,"alvidaa_show_weather"))))nextWeather=0;}else if(row.key=="clock")set("alvidaa_clock_12h",J(!boolean(prefs,"alvidaa_clock_12h")));else if(row.key=="wallpaper"){static const char* walls[]={"fjord","waves","minimal"};std::string cur=wallpaperId();int at=0;for(int i=0;i<3;++i)if(cur==walls[i])at=i;at=(at+(direction<0?2:1))%3;set("alvidaa_wallpaper",J(std::string(walls[at])));}else if(row.key=="theme"){set("alvidaa_theme",J(themes::nextId(themeId(),direction)));}else if(row.key=="native_settings")set("alvidaa_native_settings",J(!nativeSettingsEnabled()));else if(row.key=="launcher"){if(installedLaunchers.size()<=1){notify("No additional executable launchers installed");}else if(!direction){go(SettingsLaunchers);const std::string cur=activeLauncherId();for(size_t i=0;i<installedLaunchers.size();++i)if(installedLaunchers[i].id==cur){index=int(i);break;}}else{const std::string cur=activeLauncherId();size_t at=0;for(size_t i=0;i<installedLaunchers.size();++i)if(installedLaunchers[i].id==cur){at=i;break;}size_t next=(at+(direction<0?installedLaunchers.size()-1:1))%installedLaunchers.size();selectLauncher(installedLaunchers[next].id,physical);}}else if(row.key=="launcherChoice"){if(!direction)selectLauncher(row.id,physical);}else if(row.key=="boot_input"){std::vector<std::string> choices={""};for(const Item& in:orderedInputs())choices.push_back(in.id);std::string cur=lower(trim(str(prefs,"alvidaa_boot_input")));size_t at=0;for(size_t i=0;i<choices.size();++i)if(lower(trim(choices[i]))==cur){at=i;break;}size_t next=(at+(direction<0?choices.size()-1:1))%choices.size();set("alvidaa_boot_input",J(choices[next]));}else if(row.key=="boot_app"){
  std::vector<Item> choices;for(const Item& app:all)if(bootAppEligible(app))choices.push_back(app);
  std::stable_sort(choices.begin(),choices.end(),[](const Item& a,const Item& b){return lower(a.name)<lower(b.name);});
  size_t at=0;const std::string current=str(prefs,"alvidaa_boot_app");
  for(size_t i=0;i<choices.size();++i)if(choices[i].id==current){at=i+1;break;}
  if(at==0&&!current.empty()){set("alvidaa_boot_app",J(""));return;}
  const size_t count=choices.size()+1;
  const size_t next=(at+(direction<0?count-1:1))%count;
  set("alvidaa_boot_app",J(next?choices[next-1].id:""));
 }else if(row.key=="recent")set("alvidaa_recent_order",J(!boolean(prefs,"alvidaa_recent_order",true)));else if(row.key=="idle"){int steps[]={0,1,5,15},at=0;while(at<3&&steps[at]!=int(number(prefs,"alvidaa_idle_minutes")))++at;at=(at+(direction<0?3:1))%4;set("alvidaa_idle_minutes",J(double(steps[at])));}else if(row.key=="reset"){if(!direction){J next=prefs;auto& cmap=next.get<O>()["alvidaa_custom_names"].get<O>();if(const Item* in=findInput(row.id))eraseCustomInputNames(cmap,*in);eraseCustomName(cmap,row.id);save(next);}}else if(row.key=="reorderInputs"){if(!direction)go(SettingsInputOrder);}else if(row.key=="resetInputOrder"){if(!direction&&set("alvidaa_input_order",J(A())))index=0;}else if(row.key=="inputOrderItem"){if(direction){auto ordered=orderedInputs();int at=-1;for(size_t i=0;i<ordered.size();++i)if(ordered[i].id==row.id){at=int(i);break;}int next=at+(direction<0?-1:1);if(at>=0&&next>=0&&size_t(next)<ordered.size()){std::swap(ordered[size_t(at)],ordered[size_t(next)]);A order;for(const Item& in:ordered)order.push_back(J(in.id));if(set("alvidaa_input_order",J(order)))index=next;}}}else if(row.key=="reorderFavorites"){if(!direction)go(SettingsFavoriteOrder);}else if(row.key=="favoriteOrderItem"){if(direction){int next=moveFavorite(row.id,direction<0?-1:1);if(next>=0)index=next;}}else if(row.key=="input"){if(!direction){nameKind=InputName;editorReturnIndex=index;nameId=row.id;draft=prefix(row.label,24);kb=0;go(Keyboard);}else{const Item* item=nullptr;for(const Item& in:allInputs)if(in.id==row.id){item=&in;break;}if(!item)return;toggleInputVisibility(*item);}}else if(row.key=="app"){
  const Item *item=nullptr;for(const Item& a:all)if(a.id==row.id)item=&a;if(!item)return;A values=array(prefs,direction?"alvidaa_favorites":"alvidaa_hidden_apps");if(!direction&&!array(prefs,"alvidaa_only_apps").empty()){notify("Only-list overrides visibility; clear it in Home settings first");return;}bool present=inList(values,*item);values.erase(std::remove_if(values.begin(),values.end(),[&](const J& j){return j.is<std::string>()&&(j.get<std::string>()==item->id||lower(j.get<std::string>())==lower(item->name));}),values.end());if(!present)values.push_back(J(row.id));if(set(direction?"alvidaa_favorites":"alvidaa_hidden_apps",J(values))){
   const auto updated=rows();
   for(size_t i=0;i<updated.size();++i)if(updated[i].id==row.id){index=int(i);break;}
  }
 }}
 void activate(bool physical){if(page==Dock){if(!inputs.empty())action(Input,inputs[size_t(dock)].id,physical);}else if(page==Shortcuts){if(shortcut==0)go(Apps);else if(shortcut==1)openTvSettings(physical);else go(SettingsRoot);}else if(page==Favorites){const auto fav=favorites();if(size_t(favorite)<fav.size())action(Launch,fav[size_t(favorite)].id,physical);}else if(page==Apps){if(!overlay.empty())action(Launch,overlay[size_t(index)].id,physical);else notify("No apps reported");}else if(page==Keyboard){if(nameKind==WeatherServer){const std::string chars="0123456789.:";if(kb<12){if(draft.size()<21)draft+=chars[size_t(kb)];}else if(kb==12){if(!draft.empty())draft.pop_back();}else if(kb==13)draft.clear();else finishName();}else if(kb<36){const std::string chars="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";if(nameKind==InputName?characters(draft)<24:draft.size()<80)draft+=chars[size_t(kb)];}else if(kb==36){if(nameKind==InputName?characters(draft)<24:draft.size()<80)draft+=' ';}else if(kb==37){if(!draft.empty()){size_t at=draft.size()-1;while(at&&((unsigned char)draft[at]&192)==128)--at;draft.resize(at);}}else if(kb==38)draft.clear();else finishName();}else setting(0,physical);dirty=true;}
 void back(){if(page==TVSettings){if(tv.back())go(Shortcuts);else index=0;dirty=true;return;}if(page==Keyboard)returnFromEditor();else if(page==SettingsInputOrder){go(SettingsInputs);index=int(rows().size())-1;}else if(page==SettingsFavoriteOrder){go(SettingsApps);index=int(rows().size())-1;}else if(page==SettingsNativeAppLog){go(SettingsNativeApp);index=0;}else if(page==SettingsRemoveNativeApp){go(SettingsNativeApp);index=1;}else if(page==SettingsNativeApp){go(SettingsSideloaded);const auto list=rows();for(size_t i=0;i<list.size();++i)if(list[i].id==removeNativeId){index=int(i);break;}}else if(page==SettingsLaunchers){go(SettingsRoot);const auto list=rows();index=int(list.size())-1;for(size_t i=0;i<list.size();++i)if(list[i].key=="launcher"){index=int(i);break;}}else if(page==SettingsSideloaded){go(SettingsRoot);const auto list=rows();for(size_t i=0;i<list.size();++i)if(list[i].key=="sideloaded"){index=int(i);break;}}else if(page==SettingsGroups){go(SettingsRoot);const auto list=rows();index=int(list.size())-1;for(size_t i=0;i<list.size();++i)if(list[i].key=="groups"){index=int(i);break;}}else if(page==SettingsGroup){go(SettingsGroups);index=clamp(groupIndex+1,rows().size());}else if(page==SettingsMembers||page==SettingsDeleteGroup){int row=page==SettingsMembers?1:2;go(SettingsGroup);index=row;}else if(page==SettingsApps||page==SettingsInputs)go(SettingsRoot);else if(page==Apps||page==SettingsRoot||page==TVSettings)go(Shortcuts);else if(page==Shortcuts)go(Dock);else if(page==Dock&&favoriteCount()&&nativeHome())go(Favorites);else action(ReturnToTV,"",true);}
 void move(Key key){int dx=key==Left?-1:key==Right?1:0,dy=key==Up?-1:key==Down?1:0;if(page==TVSettings&&tv.editing()){index=clamp(index+dx+dy*10,tv.keyboardSize());dirty=true;return;}if(page==SettingsNativeAppLog){if(dy){int maxScroll=std::max(0,int(nativeLogLines.size())-14);nativeLogScroll=std::max(0,std::min(nativeLogScroll+dy,maxScroll));dirty=true;}return;}if(page==Dock){if(dy>0)go(Shortcuts);else if(dy<0&&favoriteCount()&&nativeHome())go(Favorites);else if(dx){dock=clamp(dock+dx,inputs.size());syncArt();}}else if(page==Shortcuts){if(dy<0)go(Dock);else if(dx)shortcut=clamp(shortcut+dx,shortcutCount());}else if(page==Favorites){if(dy>0)go(Dock);else if(dx)favorite=clamp(favorite+dx,favoriteCount());}else if(page==Keyboard){int next=kb+dx+dy*6;if(next>=0&&next<(nameKind==WeatherServer?15:40))kb=next;}else if(page==Apps){if(groups.empty())index=clamp(index+dx+dy*7,overlay.size());else{size_t g=0;while(g+1<groups.size()&&index>=groups[g].start+groups[g].count)++g;int offset=index-groups[g].start;if(dx)index=groups[g].start+clamp(offset+dx,size_t(groups[g].count));else if(dy<0){if(offset>=7)index=groups[g].start+offset-7;else if(g>0){const Group& up=groups[g-1];int lastRow=((up.count-1)/7)*7;index=up.start+std::min(lastRow+(offset%7),up.count-1);}}else if(dy>0){int groupRows=(groups[g].count+6)/7,curRow=offset/7;if(curRow<groupRows-1)index=groups[g].start+std::min(offset+7,groups[g].count-1);else if(g+1<groups.size()){const Group& down=groups[g+1];index=down.start+std::min(offset%7,down.count-1);}}}updateAppsScroll(false);}else if(dy)index=clamp(index+dy,rows().size());else if(dx)setting(dx);dirty=true;}
 bool repeats(Key key)const{if(key==Up||key==Down)return true;if(key==Left||key==Right)return homePage()||page==Apps||page==Keyboard||(page==TVSettings&&(tv.editing()||tv.screen()==native_settings::Controller::Screen::Scalar));return false;}
 bool key(Key key,bool down,uint64_t at){
  if(!active||key<Up||key>=KeyCount)return false;
  now=at;const uint32_t bit=uint32_t(1)<<unsigned(key);
  if(!down){
   const bool wasHeld=(held&bit)!=0;held&=~bit;
   if(key==Select&&wasHeld&&tileInteraction==TilePressed){
    if(now>=tilePressedAt&&now-tilePressedAt>=tileHoldMs)openTileMenu();
    else{
     const std::string id=tileContextId;clearTileInteraction();
     action(page==Dock?Input:Launch,id,true);
    }
    return true;
   }
   return false;
  }
  if((held&bit)&&!repeats(key))return false;
  held|=bit;lastActivity=now;bootSwitchPending=false;bootAppPending=false;
  if(idle){idle=false;idleStep=0;dirty=true;return true;}
  if(autoAt){autoAt=0;autoBoot=false;autoLaunch=false;notify("Auto-switch cancelled");return true;}
  if(tileInteraction==TilePressed)clearTileInteraction();
  else if(tileInteraction==TileMenu||tileInteraction==TileRearrange){
   if(key==Home||key==Back){clearTileInteraction();return true;}
   if(key==Select){
    if(tileInteraction==TileMenu)selectTileMenu();
    else clearTileInteraction();
   }else if(tileInteraction==TileMenu&&(key==Up||key==Down)){
    tileMenuIndex=clamp(tileMenuIndex+(key==Up?-1:1),3);dirty=true;
   }else if(tileInteraction==TileRearrange&&(key==Left||key==Right)){
    const int direction=key==Left?-1:1;
    if(page==Dock)moveDockInput(tileContextId,direction);
    else{const int next=moveFavorite(tileContextId,direction);if(next>=0)favorite=next;}
   }
   return true;
  }
  if(key==Home){go(firstHomePage());return true;}
  if(key==Back)back();
  else if(key==Select){
   if((page==Favorites||page==Dock)&&payload&&!hooks.journeyTrial){
    const auto tiles=page==Dock?inputs:favorites();
    const int focused=page==Dock?dock:favorite;
    if(size_t(focused)<tiles.size()){
     tileContextId=tiles[size_t(focused)].id;
     tilePressedAt=now;tileInteraction=TilePressed;
    }
   }else activate(true);
  }else if(key>=Digit0){
   if(page==TVSettings&&tv.pinEditing()){tv.typeDigit(unsigned(key-Digit0));dirty=true;return true;}
   if(!homePage())return false;
   if(page!=Dock)go(Dock);
   int digit=int(key)-int(Digit0);
   if(digit==0){dock=0;syncArt();dirty=true;}
   else if(size_t(digit)<=inputs.size()){dock=digit-1;syncArt();activate(true);}
   else return false;
  }else move(key);
  return true;
 }
 std::string focusText()const{
  if(page==TVSettings&&tv.sensitive())return tv.title();
  if(tileInteraction==TileMenu)return tileMenuLabel(tileMenuIndex);
  if(page==Dock)return inputs.empty()?"Inputs":inputName(inputs[size_t(dock)])+(inputs[size_t(dock)].locked?", locked":"");
  if(page==Apps)return overlay.empty()?"No apps":overlay[size_t(index)].name;
  if(page==Shortcuts)return shortcut==0?"Apps":shortcut==1?"TV settings":"Home settings";
  if(page==Favorites){
   const auto fav=favorites();return size_t(favorite)<fav.size()?fav[size_t(favorite)].name:"Favorite";
  }
  if(page==Keyboard){if(nameKind==WeatherServer){const std::string chars="0123456789.:";return kb<12?std::string(1,chars[size_t(kb)]):kb==12?"Backspace":kb==13?"Clear":"Done";}const std::string chars="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";return kb<36?std::string(1,chars[size_t(kb)]):kb==36?"Space":kb==37?"Backspace":kb==38?"Clear":"Done";}
  if(page==SettingsNativeAppLog)return removeNativeName+" log";
  auto list=rows();return list.empty()?"No items":list[size_t(index)].label+" "+list[size_t(index)].value;
 }
 static void themeAddHit(void* ctx,int x,int y,int w,int h,int i){static_cast<Impl*>(ctx)->hit(x,y,w,h,i);}
 static void themeFocusBar(void* ctx,int x,int y,int w,bool snapY,int& fx,int& fy,int& fw){auto* self=static_cast<Impl*>(ctx);self->trackFocusBar(x,y,w,snapY);fx=self->focusX;fy=self->focusY;fw=self->focusW;}
 void formatClock(std::string& timeOut,std::string& dateOut)const{time_t seconds=time_t(wall/1000);struct tm t;localtime_r(&seconds,&t);char timeBuf[24],dateBuf[100];if(boolean(prefs,"alvidaa_clock_12h")){int h=t.tm_hour%12;if(!h)h=12;std::snprintf(timeBuf,sizeof timeBuf,"%d:%02d %s",h,t.tm_min,t.tm_hour>=12?"PM":"AM");}else strftime(timeBuf,sizeof timeBuf,"%H:%M",&t);strftime(dateBuf,sizeof dateBuf,"%A, %B %d",&t);for(char *q=dateBuf;*q;q++)if(*q>='a'&&*q<='z')*q-=32;timeOut=timeBuf;dateOut=dateBuf;}
 void clock(Canvas& c,bool large){std::string timeStr,dateStr;formatClock(timeStr,dateStr);if(large){static const int drift[9][2]={{0,0},{120,-90},{-120,90},{120,90},{-120,-90},{0,-90},{120,0},{0,90},{-120,0}};const int dx=drift[idleStep%9][0],dy=drift[idleStep%9][1];c.text(timeStr,160+dx,365+dy,1600,224,0xfff8fafc,300,1);c.text(dateStr,160+dx,635+dy,1600,30,0xff8e9ab0,500,1);}else{c.text(timeStr,112,56-pan,700,116,0xfff8fafc,300);c.text(dateStr,114,196-pan,1000,22,0xff8e9ab0,600);}}
 std::string shortcutTileSub(int idx,int,int)const{
  if(idx==0)return (apps.empty()?"App drawer":std::to_string(apps.size())+" installed apps")+"  ·  OK to open";
  if(idx==1)return nativeSettingsEnabled()?"Picture, audio & system  ·  OK to open":"Stock TV Settings (press Home to return)  ·  OK to open";
  return "Theme, inputs, apps, clock & idle  ·  OK to open";
 }
 themes::View buildThemeView(std::vector<themes::InputView>& inViews,std::vector<themes::ShortcutView>& scViews){
  inViews.clear();inViews.reserve(inputs.size());
  for(const Item& in:inputs){
   themes::InputView iv;iv.id=in.id;iv.label=inputName(in);iv.portName=trim(in.portName.empty()?in.id:in.portName);
   if(!iv.portName.empty()&&lower(iv.portName)!=lower(trim(iv.label)))iv.portTag=clipped(iv.portName,20);
   iv.artKey=hwArtFor(in);iv.iconKey=in.icon;iv.connected=in.connected;iv.signalKnown=in.signalKnown;iv.isBoot=isBootInput(in);
   inViews.push_back(std::move(iv));
  }
  int pending=0,favCount=0;(void)pending;(void)favCount;
  scViews.clear();scViews.reserve(3);
  for(int i=0;i<3;++i){
   themes::ShortcutView sv;
   if(i==0){sv.label="Apps";sv.iconKey="hw_door-apps";sv.isDoor=true;sv.isApps=true;}
   else if(i==1){sv.label="TV settings";sv.iconKey="hw_door-settings";sv.isDoor=true;sv.isTvSettings=true;}
   else{sv.label="Home settings";sv.iconKey="hw_door-launcher";sv.isDoor=true;sv.isHomeSettings=true;}
   scViews.push_back(std::move(sv));
  }
  themes::View v;
  v.onDock=page==Dock;v.onShortcuts=page==Shortcuts;v.payload=payload;v.snapshot=snapshot;v.nativeSettings=nativeSettingsEnabled();
  v.pan=pan;v.panning=pan!=panTo;v.dock=dock;v.shortcut=shortcut;v.appsCount=int(apps.size());v.wallpaper=wallpaperId();
  formatClock(v.timeText,v.dateText);
  if(!inputs.empty()){
   const std::string heroLow=lower(clipped(inputName(inputs[size_t(dock)]),30));
   v.heroVerb=(hasWord(heroLow,"tv")||hasSub(heroLow,"channel")||hasSub(heroLow,"antenna")||hasSub(heroLow,"tuner"))?"OK to watch":"OK to switch";
  }
  v.shortcutSub=shortcutTileSub(shortcut,pending,favCount);
  v.currentArt=currentArt;v.artBefore=artBefore;v.artBlend=artBefore.empty()?1.0:std::min(1.0,double(now-artAt)/300.0);
  v.inputs=&inViews;v.shortcuts=&scViews;v.addHit=themeAddHit;v.focusBar=themeFocusBar;v.ctx=this;
  return v;
 }
 void hit(int x,int y,int w,int h,int i,int targetPage=-1){if(x>=0&&y>=0&&x+w<=1920&&y+h<=1080)hits.push_back({x,y,w,h,i,targetPage});}
 void drawAppIcon(Canvas& c,const std::string& icon,int cx,int cy,int size){
  // Let the raster fit wide wordmarks to the tile without stretching squares.
  uint32_t tint=0;
  if(icon=="symbol_chevron_right")tint=0xfff9ad1b;
  else if(icon=="symbol_partly_cloudy_day")tint=0xffffb74a;
  else if(icon=="symbol_play")tint=0xff63e6cb;
  else if(icon=="symbol_apps"||icon=="symbol_home"||icon=="symbol_cast")tint=0xff72c7ff;
  else if(icon=="icon_spotify")tint=0xff1ed760;
  int width=size*2;
  int radius=icon.compare(0,4,"app_")==0?size/5:0;
  c.add(3,cx-width/2,cy-size/2,width,size,tint,radius,icon);
 }
 void tile(Canvas& c,int x,int y,int w,int h,bool focus){c.gradient(x,y,w,h,focus?0xff232a36:0xff161b24,focus?0xff141822:0xff0d1017,28);if(focus){c.rect(x+28,y,w-56,2,0x70ffffff);c.rect(x+28,y+h-2,w-56,2,0x40ffffff);}}
 // The existing settings adapter queues the RPC on its owned worker.
 void updateNetwork(){
  if(now<nextNetwork)return;
  nextNetwork=now+1000;
  native_settings::Snapshot snapshot;
  int mode=0,link=-1;
  if(tv.networkStatus(snapshot)){
   if(snapshot.networkMode==1||snapshot.networkMode==2)mode=snapshot.networkMode;
   link=snapshot.value;
  }
  if(mode!=networkMode||link!=networkLink){networkMode=mode;networkLink=link;dirty=true;}
  // HID reports live remote/controller connections; the vendor list is
  // qualified for audio profiles 4/5. Deduplicate their address formats.
  std::ifstream input("/proc/bus/input/devices");
  native_settings::Snapshot bt;
  const bool supported=tv.bluetoothStatus(bt);
  const int count=connectedBluetoothDevices(input,supported,bt.bluetoothDevices);
  if(count!=bluetoothCount){bluetoothCount=count;dirty=true;}
 }
 bool validWeather(const J& value)const{
  const auto city=str(value,"city");
  if(city.empty()||city.size()>256||number(value,"updated")<=0||!field(value,"daylight").is<bool>())return false;
  auto inRange=[](const J& item,const char* key,int lo,int hi){const double v=number(item,key,hi+1);return v>=lo&&v<=hi&&v==std::floor(v);};
  if(!inRange(value,"temperature",-100,70)||!inRange(value,"code",0,99))return false;
  const A days=array(value,"days");if(days.size()!=3)return false;
  for(const J& day:days){const std::string label=str(day,"day");if(label!="Mon"&&label!="Tue"&&label!="Wed"&&label!="Thu"&&label!="Fri"&&label!="Sat"&&label!="Sun")return false;
   if(!inRange(day,"high",-100,70)||!inRange(day,"low",-100,70)||!inRange(day,"code",0,99))return false;
  }
  return true;
 }
 static std::string fetchInternetWeather(const std::string& caFile){
  const J location=parse(weatherHttps("https://ipapi.co/json/",caFile));
  const double lat=number(location,"latitude",1000),lon=number(location,"longitude",1000);
  const std::string city=trim(str(location,"city"));
  if(lat < -90||lat > 90||lon < -180||lon > 180||city.empty()||city.size()>256)return {};
  const std::string url="https://api.open-meteo.com/v1/forecast?latitude="+std::to_string(lat)+
   "&longitude="+std::to_string(lon)+"&timezone=auto&forecast_days=3"
   "&current=temperature_2m,weather_code,is_day&daily=weather_code,temperature_2m_max,temperature_2m_min";
  const J forecast=parse(weatherHttps(url,caFile));
  const J& current=field(forecast,"current");const J& daily=field(forecast,"daily");
  const A dates=array(daily,"time"),codes=array(daily,"weather_code"),highs=array(daily,"temperature_2m_max"),lows=array(daily,"temperature_2m_min");
  if(dates.size()!=3||codes.size()!=3||highs.size()!=3||lows.size()!=3)return {};
  auto integer=[](const J& value)->J{if(!value.is<double>()||!std::isfinite(value.get<double>()))throw std::runtime_error("weather number");return J(std::round(value.get<double>()));};
  A days;const char* labels[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
  for(size_t i=0;i<3;++i){
   if(!dates[i].is<std::string>())return {};
   struct tm date{};date.tm_hour=12;date.tm_isdst=-1;
   const char* text=dates[i].get<std::string>().c_str();const char* end=strptime(text,"%Y-%m-%d",&date);
   if(!end||*end||mktime(&date)==time_t(-1))return {};
   days.push_back(J(O{{"day",J(labels[date.tm_wday])},{"code",integer(codes[i])},{"high",integer(highs[i])},{"low",integer(lows[i])}}));
  }
  return J(O{{"city",J(city)},{"temperature",integer(field(current,"temperature_2m"))},
   {"code",integer(field(current,"weather_code"))},{"daylight",J(number(current,"is_day")==1)},
   {"days",J(days)},{"updated",J(double(time(nullptr)))}}).serialize();
 }
 void updateWeather(){
  if(!boolean(prefs,"alvidaa_show_weather")){
   if(weatherRequest.valid()&&weatherRequest.wait_for(std::chrono::seconds(0))==std::future_status::ready){try{weatherRequest.get();}catch(...){}}
   return;
  }
  const std::string endpoint=str(prefs,"alvidaa_weather_server");
  if(!weatherCacheLoaded||endpoint!=weatherEndpoint){
   weatherCacheLoaded=true;weatherEndpoint=endpoint;weather=J();nextWeather=0;dirty=true;
   try{const J cached=parse(readFile(state,"weather-cache.json",true));if(str(cached,"endpoint")==endpoint&&validWeather(field(cached,"forecast")))weather=field(cached,"forecast");}catch(...){}
  }
  if(weatherRequest.valid()){
   if(weatherRequest.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
   try{const J result=parse(weatherRequest.get());if(weatherRequestEndpoint==endpoint&&validWeather(result)){weather=result;dirty=true;nextWeather=now+600000;atomicFile(state,J(O{{"endpoint",J(endpoint)},{"forecast",weather}}).serialize(),"weather-cache.json");}}catch(...){}
  }
  if(now>=nextWeather){
   nextWeather=now+60000;
   try{
    weatherRequestEndpoint=endpoint;
    if(endpoint.empty())weatherRequest=std::async(std::launch::async,fetchInternetWeather,"/proc/self/fd/"+std::to_string(assets)+"/weather-ca.pem");
    else weatherRequest=std::async(std::launch::async,fetchWeather,endpoint);
   }catch(...){}
  }
 }
 static const char* weatherIcon(int code,bool daylight=true){
  if(code==0)return daylight?"symbol_sunny":"symbol_clear_night";
  if(code<=2)return daylight?"symbol_partly_cloudy_day":"symbol_partly_cloudy_night";
  if(code==3)return "symbol_cloud";
  if(code<=48)return "symbol_foggy";
  if((code>=71&&code<=77)||code==85||code==86)return "symbol_snowflake";
  if(code>=95)return "symbol_thunderstorm";
  return "symbol_rainy";
 }
 static const char* weatherLabel(int code){
  if(code==0)return "Clear sky";
  if(code<=2)return "Partly cloudy";
  if(code==3)return "Overcast";
  if(code<=48)return "Fog";
  if((code>=71&&code<=77)||code==85||code==86)return "Snow";
  if(code>=95)return "Thunderstorms";
  return "Rain";
 }
 void drawWidgets(Canvas& c){
  // Each theme owns its top-right/edge area differently, so place the weather card
  // and status chips where that theme leaves room (native/tvos/fmtv: top-right).
  const std::string tid=themeId();
  const bool deskbox=tid=="deskbox",minimal=tid=="minimal";
  const int chipWifiX=deskbox?1466:1750,chipBtX=deskbox?1360:1644;
  // Header moves with the home canvas when navigating to the apps row.
  if(networkMode&&networkLink>=0&&networkLink<=15){
   const bool connected=networkLink==0||networkLink==10||networkLink==11;
   const bool waiting=networkLink==1||networkLink==2||networkLink==8;
   const uint32_t color=connected?0xff34d399:waiting||networkLink==4?0xfffbbf24:networkLink==5?0xff94a3b8:0xfff87171;
   const int x=chipWifiX,y=54-pan;
   c.rect(x-8,y-5,66,54,0x60101827,19);
   c.image(networkMode==2?"status_wifi":"status_ethernet",x+5,y+2,40,40,color);
  }
  if(bluetoothCount>=0){
   const int x=chipBtX,y=54-pan;
   const uint32_t color=bluetoothCount?0xff93c5fd:0xff94a3b8;
   c.rect(x-6,y-5,98,54,0x60101827,19);
   c.image("status_bluetooth",x+1,y+2,40,40,color);
   c.text(std::to_string(bluetoothCount),x+41,y+3,44,28,color,600,1);
  }
  if(!boolean(prefs,"alvidaa_show_weather"))return;
  const int w=592,x=1216,y=(deskbox?502:minimal?452:116)-pan;
  if(y<0)return;
  c.gradient(x,y,w,208,0x99182230,0x80101827,24);
  const double age=double(wall)/1000-number(weather,"updated");
  if(!validWeather(weather)||age>86400||age< -300){
   c.image("symbol_cloud",x+24,y+24,56,56,0xff94a3b8);
   c.text("Weather",x+100,y+22,w-124,28,0xfff8fafc,600);
   c.text("Waiting for forecast",x+100,y+64,w-124,21,0xff94a3b8);
   return;
  }
  const int code=int(number(weather,"code"));
  c.image(weatherIcon(code,boolean(weather,"daylight")),x+24,y+24,64,64,0xffe2e8f0);
  c.text(std::to_string(int(number(weather,"temperature")))+"°",x+102,y+12,146,58,0xfff8fafc,300);
  c.text(clipped(str(weather,"city"),25),x+246,y+18,322,25,0xfff8fafc,600);
  c.text(std::string(weatherLabel(code))+(age>1800?"  ·  Cached":""),x+246,y+52,322,19,0xff94a3b8);
  c.rect(x+24,y+98,w-48,1,0x40ffffff);
  int col=0;for(const J& day:array(weather,"days")){
   int dx=x+24+col*184;
   c.text(col?str(day,"day"):"Today",dx,y+111,174,18,0xff94a3b8,600);
   c.image(weatherIcon(int(number(day,"code"))),dx,y+140,36,36,0xffcbd5e1);
   c.text(std::to_string(int(number(day,"high")))+"°  /  "+std::to_string(int(number(day,"low")))+"°",dx+44,y+141,130,21,0xffe2e8f0,500);
   ++col;
  }
  c.text("Open-Meteo",x+24,y+182,w-48,13,0xff94a3b8,400,2);
 }
 void drawHome(Canvas& c){
  clock(c,false);drawWidgets(c);
  const auto fav=favorites();const int count=int(payload?fav.size():pendingFavoriteCount());
  if(count){
   const int first=(favorite/6)*6,last=std::min(count,first+6),y=848-pan;
   c.text("FAVORITES",112,y-36,600,22,0xff94a3b8,600);
   if(count>6)c.text(std::to_string(first+1)+"–"+std::to_string(last)+" of "+std::to_string(count),908,y-36,900,20,0xff94a3b8,500,2);
   for(int i=first;i<last;++i){
    const int x=112+(i-first)*284;const bool focused=page==Favorites&&i==favorite;
    tile(c,x,y,264,180,focused);
    if(!payload)c.rect(x+100,y+34,64,64,0x18ffffff,16);
    else{const Item& app=fav[size_t(i)];if(!app.icon.empty())drawAppIcon(c,app.icon,x+132,y+70,80);else{c.rect(x+100,y+34,64,64,brand(app.name),16);c.text(initial(app.name),x+100,y+45,64,38,0xffffffff,600,1);}c.text(clipped(app.name,20),x+8,y+126,248,24,0xfff8fafc,500,1);}
    if(focused){
     trackFocusBar(x+28,y+177,208,true);
     const bool moving=tileInteraction==TileRearrange;
     c.rect(focusX,focusY,focusW,3,moving?0xfffbbf24:0xfff8fafc,1);
     if(moving){
      if(i>0)c.text("‹",x+10,y+56,34,32,0xfffbbf24,600,1);
      if(i+1<count)c.text("›",x+220,y+56,34,32,0xfffbbf24,600,1);
     }
    }
    if(homePage())hit(x,y,264,180,i,Favorites);
   }
   if(first)c.text("‹",80,y+57,24,32,0xff94a3b8,500,1);
   if(last<count)c.text("›",1820,y+57,24,32,0xff94a3b8,500,1);
   if(page==Favorites&&tileInteraction!=TileMenu){
    const std::string name=payload?clipped(fav[size_t(favorite)].name,30):"Favorites";
    c.text(name,112,660-pan,1696,84,0xfff8fafc,700);
    c.rect(114,764-pan,10,10,0xfffbbf24,5);
    c.text(tileInteraction==TileRearrange?"← → Move app  ·  OK or Back to finish":payload?"OK to open  ·  Hold OK for options":"Loading saved favorites…",134,752-pan,1560,26,0xff94a3b8);
   }
  }
  const int inputBase=homeOffset(Dock)-pan;const int inputY=inputBase+(count?232:624);
  if(!inputs.empty()&&page==Dock){
   const Item& focus=inputs[size_t(dock)];const std::string hero=clipped(inputName(focus),30);
   const bool boot=isBootInput(focus);const std::string rawPort=trim(focus.portName.empty()?focus.id:focus.portName);
   const std::string portTag=(!rawPort.empty()&&lower(rawPort)!=lower(trim(inputName(focus))))?clipped(rawPort,20):"";
   const std::string heroLow=lower(hero);
   const std::string verb=(hasWord(heroLow,"tv")||hasSub(heroLow,"channel")||hasSub(heroLow,"antenna")||hasSub(heroLow,"tuner"))?"OK to watch":"OK to switch";
   const std::string statusLabel=snapshot?"saved input status":focus.connected?"connected":focus.signalKnown?"no signal":"signal unknown";
   std::string cue=statusLabel;if(!portTag.empty())cue+="  ·  "+portTag;cue+="  ·  "+verb+"  ·  Hold OK for options";if(tileInteraction==TileRearrange)cue="← → Move input  ·  OK or Back to finish";
   const int heroY=inputBase+(count?700:420);
   c.text(hero,112,heroY,1696,84,focus.connected?0xfff8fafc:0xff64748b,700);
   int cueX=114;if(boot){c.rect(114,heroY+94,72,30,0x2838bdf8,15);c.text("BOOT",114,heroY+99,72,16,0xff7dd3fc,600,1);cueX=200;}
   c.rect(cueX,heroY+104,10,10,focus.connected&&!snapshot?0xff10b981:0xff64748b,5);
   c.text(cue,cueX+20,heroY+92,1808-(cueX+20),26,focus.connected&&!snapshot?0xff34d399:0xff94a3b8);
  }
  c.text("INPUTS & SOURCES",112,inputY-36,500,22,0xff94a3b8,600);int start=(dock/6)*6,end=std::min(int(inputs.size()),start+6);
  if(!payload){for(int i=0;i<6;i++){int x=112+i*284;tile(c,x,inputY,264,180,false);c.image("hw_hdmi",x+70,inputY+40,124,84,0);}}else if(inputs.empty())c.text("no inputs reported",112,inputY+40,1500,28,0xff475569);
  int dockFocusX=-1,dockFocusY=0;
  for(int i=start;i<end;i++){const Item& in=inputs[size_t(i)];int x=112+(i-start)*284,y=inputY;bool focus=page==Dock&&i==dock,boot=isBootInput(in);tile(c,x,y,264,180,focus);if(focus){dockFocusX=x;dockFocusY=y;}if(in.connected&&!snapshot){c.rect(x+16,y+16,96,34,0x2910b981,17);c.rect(x+30,y+30,6,6,0xff10b981,3);c.text("LIVE",x+44,y+22,64,18,0xff34d399,600);if(boot){c.rect(x+118,y+18,68,30,0x2838bdf8,15);c.text("BOOT",x+118,y+23,68,16,0xff7dd3fc,600,1);}}else if(boot){c.rect(x+16,y+16,104,34,0x2838bdf8,17);c.rect(x+30,y+30,6,6,0xff38bdf8,3);c.text("BOOT",x+44,y+22,72,18,0xff7dd3fc,600);}else{c.rect(x+16,y+16,124,34,0x0affffff,17);c.rect(x+30,y+30,6,6,0xff64748b,3);c.text(snapshot?"SAVED":in.signalKnown?"STANDBY":"UNKNOWN",x+44,y+22,100,18,0xff64748b,600);}if(i<9){c.rect(x+216,y+16,32,32,focus?0x29ffffff:0x0dffffff,8);c.text(std::to_string(i+1),x+216,y+20,32,18,0xff94a3b8,600,1);}if(in.icon.empty())c.image(hwArtFor(in),x+70,y+40,124,84,0);else c.image(in.icon,x+104,y+40,56,56,0);c.text(clipped(inputName(in),20),x+8,y+126,248,26,focus?0xffffffff:0xff94a3b8,500,1);if(homePage())hit(x,y,264,180,i,Dock);}
  if(dockFocusX>=0){
   trackFocusBar(dockFocusX+28,dockFocusY+177,208,true);
   const bool moving=tileInteraction==TileRearrange;
   c.rect(focusX,focusY,focusW,3,moving?0xfffbbf24:0xfff8fafc,1);
   if(moving){
    if(dock>0)c.text("‹",dockFocusX+10,dockFocusY+56,34,32,0xfffbbf24,600,1);
    if(size_t(dock+1)<inputs.size())c.text("›",dockFocusX+220,dockFocusY+56,34,32,0xfffbbf24,600,1);
   }
  }
  if(start)c.text("‹",80,inputY+57,24,32,0xff94a3b8,500,1);
  if(end<int(inputs.size()))c.text("›",1820,inputY+57,24,32,0xff94a3b8,500,1);
  const int shortcutY=homeOffset(Shortcuts)+(count?472:864)-pan;
  c.text("SHORTCUTS",112,shortcutY-36,600,22,0xff94a3b8,600);
  static const char* names[]={"Apps","TV settings","Home settings"};
  static const char* icons[]={"hw_door-apps","hw_door-settings","hw_door-launcher"};
  for(int i=0;i<3;++i){
   const int x=112+i*284,y=shortcutY;const bool focused=page==Shortcuts&&i==shortcut;
   tile(c,x,y,264,180,focused);c.image(icons[i],x+70,y+32,124,84,0);c.text(names[i],x+8,y+126,248,24,0xfff8fafc,500,1);
   if(focused){trackFocusBar(x+28,y+177,208,true);c.rect(focusX,focusY,focusW,3,0xfff8fafc,1);}
   if(homePage())hit(x,y,264,180,i,Shortcuts);
  }
  if(page==Shortcuts){const std::string hint=shortcut==0?std::to_string(apps.size())+" installed apps  ·  OK to open":shortcut==1?"Picture, audio & system  ·  OK to open":"Inputs, apps, clock & idle  ·  OK to open";const int heroY=inputBase+(count?700:420);c.text(shortcut==0?"All Apps":names[shortcut],112,heroY,1696,56,0xfff8fafc,700);c.rect(114,heroY+94,10,10,0xff94a3b8,5);c.text(hint,134,heroY+84,1560,24,0xff94a3b8,500);}
 }
 void drawApps(Canvas& c){c.rect(0,0,1920,1080,0xdc030509);c.gradient(64,64,1792,952,0xfa10151d,0xfa080b11,32);const Item* focusedApp=(!overlay.empty()&&index>=0&&size_t(index)<overlay.size())?&overlay[size_t(index)]:nullptr;if(focusedApp){c.gradient(64,64,1792,420,alpha(brand(focusedApp->name),.20),0x00000000,32);}c.text("Apps",120,90,700,42,0xfff8fafc,700);c.text("Back to close",120,978,1600,18,0xff64748b);if(overlay.empty()){c.text("No apps reported",120,240,1600,28,0xff94a3b8);return;}
  if(focusedApp){
   std::string groupLabel;for(const Group& g:groups)if(index>=g.start&&index<g.start+g.count){groupLabel=g.name;break;}
   std::string sub;if(!groupLabel.empty())sub+=clipped(groupLabel,24)+"  ·  ";
   sub+=clipped(focusedApp->name,32)+"  ·  "+std::to_string(index+1)+" of "+std::to_string(overlay.size());
   if(inList(array(prefs,"alvidaa_favorites"),*focusedApp))sub+="  ·  ★ Pinned";
   c.text(sub,120,154,1360,20,0xff94a3b8,500);
   c.text("OK to open  ·  Back to close",1400,110,400,18,0xff64748b,500,2);
  }
  struct Slot{int y,index;std::string header;};std::vector<Slot> slots;int y=0;if(groups.empty()){for(size_t i=0;i<overlay.size();i++){int row=int(i)/7;slots.push_back({row*192,int(i),""});}y=((int(overlay.size())+6)/7)*192;}else for(const Group& g:groups){slots.push_back({y,-1,g.name});y+=48;for(int i=0;i<g.count;i++){slots.push_back({y+(i/7)*192,g.start+i,""});}y+=((g.count+6)/7)*192+24;}
  int maxScroll=0,targetScroll=computeAppsScroll(&maxScroll),scroll=appsScrollInit?std::max(0,std::min(appsScroll,maxScroll)):targetScroll,col=0,appFocusX=-1,appFocusY=0;for(const Slot& s:slots){int top=208+s.y-scroll;if(s.index<0){col=0;if(top>=208&&top+38<952)c.text(s.header,120,top,1600,26,0xff94a3b8,600);continue;}int x=120+(col%7)*248;col++;if(top<208||top+160>952)continue;const Item& app=overlay[size_t(s.index)];bool focused=s.index==index;c.gradient(x,top,192,160,focused?0xff263244:0xff141b25,focused?0xff172130:0xff0e141c,20);if(focused){appFocusX=x;appFocusY=top;}if(!app.icon.empty())drawAppIcon(c,app.icon,x+96,top+60,80);else{c.rect(x+56,top+16,80,80,brand(app.name),20);c.text(initial(app.name),x+56,top+29,80,38,0xffffffff,600,1);}c.text(clipped(app.name,20),x+8,top+116,176,22,0xfff8fafc,500,1);hit(x,top,192,160,s.index);}
  if(appFocusX>=0){trackFocusBar(appFocusX+20,appFocusY+157,152,appsScroll!=appsScrollTo);c.rect(focusX,focusY,focusW,3,0xfff8fafc,1);}
  if(maxScroll>0){const int trackH=744;double ratio=std::max(0.14,double(trackH)/double(trackH+maxScroll));int thumbH=std::max(36,int(std::round(double(trackH)*ratio)));int maxTop=trackH-thumbH;double progress=std::max(0.0,std::min(1.0,double(scroll)/double(maxScroll)));int thumbY=208+int(std::round(double(maxTop)*progress));c.rect(1828,208,4,trackH,0x10ffffff,2);c.rect(1828,thumbY,4,thumbH,0x48ffffff,2);}
 }
 void drawSettings(Canvas& c){c.rect(0,0,1920,1080,0xdc030509);c.gradient(300,100,1320,880,0xfc141b25,0xfc0a1018,32);std::string title=page==SettingsApps?"Apps":page==SettingsFavoriteOrder?"Reorder favorites":page==SettingsInputs?"Inputs":page==SettingsInputOrder?"Reorder inputs":page==SettingsSideloaded?"Sideloaded apps":page==SettingsLaunchers?"Launcher":page==SettingsNativeApp?clipped(removeNativeName,32):page==SettingsNativeAppLog?clipped(removeNativeName,24)+" — log":page==SettingsRemoveNativeApp?"Remove "+clipped(removeNativeName,28)+"?":page==Keyboard?(nameKind==WeatherServer?"Weather server":nameKind==InputName?"Rename input":nameKind==CreateGroup?"Create group":"Rename group"):page==TVSettings?tv.title():page==SettingsGroups?"App groups":page==SettingsMembers?"Group members":page==SettingsDeleteGroup?"Delete group?":page==SettingsGroup?str(array(prefs,"alvidaa_groups")[size_t(groupIndex)],"name"):"Home settings";c.text(title,356,136,1208,40,0xfff8fafc,700);c.text(page==SettingsApps?"OK: show/hide   ← →: pin/unpin   Back: return":page==SettingsFavoriteOrder?"← →: move favorite   Back: return":page==SettingsInputs?"OK: rename   ← →: show/hide   Back: return":page==SettingsInputOrder?"← →: move input   Back: return":page==SettingsSideloaded?"OK: manage app   Back: return":page==SettingsLaunchers?"OK: switch launcher   Back: return":page==SettingsNativeApp?nativeAppMeta(removeNativeId):page==SettingsNativeAppLog?"↑ ↓: scroll   Back: return":page==SettingsRemoveNativeApp?"OK: confirm   Back: cancel":page==Keyboard?"Arrows move; OK enters; Back cancels":"Arrows navigate; OK selects; Back returns",356,198,1208,20,0xff64748b);
  if(page==TVSettings&&tv.editing()){c.rect(356,254,1208,88,0xff0a1018,12);c.text(clipped(tv.editorDisplay(),48)+"|",380,275,1130,30,0xfff8fafc);for(size_t k=0;k<tv.keyboardSize();++k){int x=356+int(k%10)*120,y=360+int(k/10)*56;c.rect(x,y,112,48,int(k)==index?0xff334155:0xff151f2d,8);c.text(tv.keyboardLabel(k),x+2,y+9,108,18,0xfff8fafc,600,1);hit(x,y,112,48,int(k));}return;}
  if(page==Keyboard){c.rect(356,254,1208,88,0xff0a1018,12);c.text(nameDisplay()+"│",380,275,1130,34,0xfff8fafc);const bool weatherEditor=nameKind==WeatherServer;const std::string chars=weatherEditor?"0123456789.:":"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";for(int k=0;k<(weatherEditor?15:40);k++){int x=356+(k%6)*204,y=374+(k/6)*74;bool selected=k==kb;c.rect(x,y,188,62,selected?0xff334155:0xff151f2d,12);std::string label=weatherEditor?(k<12?std::string(1,chars[size_t(k)]):k==12?"BACKSPACE":k==13?"CLEAR":"DONE"):(k<36?std::string(1,chars[size_t(k)]):k==36?"SPACE":k==37?"BACKSPACE":k==38?"CLEAR":"DONE");c.text(label,x+4,y+14,180,k<int(chars.size())?26:16,0xfff8fafc,600,1);hit(x,y,188,62,k);}return;}
  if(page==SettingsNativeAppLog){c.rect(340,246,1240,656,0xff0a1018,16);if(nativeLogStatus=="loading"){c.text("Loading log...",370,280,1180,22,0xff94a3b8);}else if(nativeLogStatus=="failed"){c.text("Could not read app log.",370,280,1180,22,0xfff87171);}else if(nativeLogLines.empty()){c.text("No log output yet — launch this app once to capture stdout/stderr.",370,280,1180,22,0xff94a3b8);}else{const int visible=14,total=int(nativeLogLines.size()),maxScroll=std::max(0,total-visible),start=std::max(0,std::min(nativeLogScroll,maxScroll)),end=std::min(total,start+visible);for(int i=start;i<end;++i)c.text(clipped(nativeLogLines[size_t(i)],92),368,268+(i-start)*42,1184,19,0xffe2e8f0,400);c.text("Lines "+std::to_string(start+1)+"–"+std::to_string(end)+" of "+std::to_string(total),356,916,1208,17,0xff64748b);}return;}
  auto list=rows();int first=std::max(0,std::min(index-6,int(list.size())-7)),rowFocusY=-1;if(list.empty())c.text(page==SettingsInputs||page==SettingsInputOrder?"no inputs reported":page==SettingsSideloaded?"no sideloaded apps":"no apps reported",356,280,1208,24,0xff94a3b8);for(int i=first;i<std::min(int(list.size()),first+7);i++){int y=254+(i-first)*88;const Row& row=list[size_t(i)];c.rect(340,y,1240,80,i==index?0xff243247:0xff111a27,14);if(i==index)rowFocusY=y+16;c.text(clipped(row.label,44),364,y+8,850,24,0xfff8fafc,600);c.text(row.hint,364,y+44,980,17,0xff64748b);c.text(row.value,1190,y+16,360,22,0xff94a3b8,500,2);hit(340,y,1240,80,i);}if(rowFocusY>=0){trackFocusBar(344,rowFocusY,4);c.rect(focusX,focusY,focusW,48,themeAccent(),2);}if(page==SettingsApps&&!array(prefs,"alvidaa_only_apps").empty())c.text("Only-list overrides hidden apps; clear it in Home settings before visibility edits",356,914,1208,17,0xff94a3b8);}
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
 Canvas scene(){Canvas c;hits.clear();if(noSignal){drawNoSignal(c);return c;}
  if(themeId()=="alvidaa"){
   c.gradient(0,0,1920,1080,0xff101827,0xff07080c);const std::string wp=wallpaperId();if(wp!="minimal"){const bool day=wp=="fjord"&&fjordDaylight()&&fjordDayAsset();c.image(wp=="waves"?"wallpaper_waves":day?"wallpaper_fjord_day":"wallpaper_fjord",0,0,1920,1080);c.gradient(0,0,1920,1080,day?0x5005070c:0x1a05070c,day?0xa805070c:0xb805070c);}if(idle){clock(c,true);return c;}
   if(page==Dock&&!favoriteCount()&&!currentArt.empty()){double t=artBefore.empty()?1.0:std::min(1.0,double(now-artAt)/300);if(!artBefore.empty()&&t<1)c.image(artBefore,960,boolean(prefs,"alvidaa_show_weather")?310:210,660,boolean(prefs,"alvidaa_show_weather")?340:440,alpha(0x2294a3b8,1-t));c.image(currentArt,960,boolean(prefs,"alvidaa_show_weather")?310:210,660,boolean(prefs,"alvidaa_show_weather")?340:440,alpha(0x2294a3b8,t));}else if(page==Favorites&&payload){auto fav=favorites();if(size_t(favorite)<fav.size())c.gradient(0,0,1920,1080,alpha(brand(fav[size_t(favorite)].name),.15),0x00000000);}
   drawHome(c);
  if(tileInteraction==TileMenu){
   const int x=tileMenuX(),y=tileMenuY(),w=tileMenuWidth;
   c.gradient(x,y,w,280,0xff26303e,0xff111722,24);
   const auto fav=favorites();
   c.text(clipped(page==Dock?inputName(inputs[size_t(dock)]):fav[size_t(favorite)].name,24),x+22,y+16,w-44,22,0xff94a3b8,600);
   for(int row=0;row<3;++row){
    const int ry=tileMenuRowY(row);
    const bool selected=row==tileMenuIndex;
    if(selected)c.rect(x+12,ry,w-24,tileMenuRowHeight-6,0xff35465b,14);
    c.text(tileMenuLabel(row),x+26,ry+16,w-52,24,selected?0xfff8fafc:0xffcbd5e1,selected?600:500);
   }
   c.text("OK to select  ·  Back to close",x+20,y+246,w-40,18,0xff94a3b8);
  }
  }else{
   std::vector<themes::InputView> inViews;std::vector<themes::ShortcutView> scViews;themes::View view=buildThemeView(inViews,scViews);const themes::ThemeSpec& theme=currentTheme();if(idle){themes::drawWallpaperBackdrop(c,view);clock(c,true);return c;}theme.drawBackground(c,view);theme.drawHome(c,view);drawWidgets(c);
  }
  if(page==Apps){hits.clear();drawApps(c);}else if(!homePage()&&page>=SettingsRoot){hits.clear();drawSettings(c);}if(!toast.empty()||autoAt){std::string message=toast;if(autoAt){std::string target=autoLaunch?bootAppLabel():autoId;if(!autoLaunch)for(const Item& in:allInputs)if(in.id==autoId){target=inputName(in);break;}message=(autoLaunch?"Opening ":"Switching to ")+target+" in "+std::to_string((autoAt-now+999)/1000)+"s — press any key to stay";}c.rect(340,1000,1240,56,0xf01b2635,28);c.text(clipped(message,100),360,1013,1200,18,0xfff8fafc,500,1);}return c;}
};
Shell::Shell(int assets,int state,Hooks hooks):p(new Impl(assets,state,hooks)){}
Shell::~Shell(){}
bool Shell::catalog(const std::string& json){return p->loadCatalog(json);}
bool Shell::launchers(const std::string& json){return p->loadLaunchers(json);}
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
 p->now=now;p->lastActivity=now;p->bootSwitchPending=false;p->bootAppPending=false;
 if(p->tileInteraction!=Impl::TileNormal)p->clearTileInteraction();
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
  if(!p->nativeSettingsEnabled()){p->action(Settings,"stock-settings",true);return true;}
  if(p->page==Impl::TVSettings&&p->tv.screen()==native_settings::Controller::Screen::Categories)p->go(Impl::Dock);
  else if(p->page==Impl::TVSettings){p->tv.enter(now);p->index=0;p->dirty=true;}
  else p->go(Impl::TVSettings);
  break;
 case native_hotkeys::Kind::Picture:
 case native_hotkeys::Kind::Sound:
  if(p->tv.pending()){p->notify("Settings operation is unsettled; ownership transfer blocked");return false;}
  if(!p->nativeSettingsEnabled()){p->action(Settings,"stock-settings",true);return true;}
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
  p->tv.tick(now);
  p->tvNotice();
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
 p->now=now;p->nextCatalog=0;p->notify(text);
}
void Shell::nativeLogReady(const std::string& appId,const std::string& status,uint64_t now){
 if(p->hooks.navigationOnly||p->hooks.plexTrial||p->hooks.settingsTrial||p->hooks.journeyTrial||!p->active||appId.empty())return;
 p->now=now;
 if(p->removeNativeId!="native_"+appId&&p->removeNativeId!=appId)return;
 p->nativeLogLines.clear();p->nativeLogScroll=0;
 if(status=="ok"){
  try{
   const std::string data=readFile(p->state,"native-app-log.json",true);
   if(data.empty()){p->nativeLogStatus="empty";p->dirty=true;return;}
   J root=parse(data);
   if(str(root,"id")!=appId||!field(root,"lines").is<A>()){p->nativeLogStatus="failed";p->dirty=true;return;}
   for(const J& entry:array(root,"lines")){
    if(p->nativeLogLines.size()>=64)break;
    if(entry.is<std::string>()){
     std::string line=entry.get<std::string>();
     if(line.size()>256)line.resize(256);
     p->nativeLogLines.push_back(line);
    }
   }
   p->nativeLogStatus=p->nativeLogLines.empty()?"empty":"ok";
   p->nativeLogScroll=std::max(0,int(p->nativeLogLines.size())-14);
  }catch(...){p->nativeLogLines.clear();p->nativeLogStatus="failed";}
 }else if(status=="empty"){
  p->nativeLogStatus="empty";
 }else{
  p->nativeLogStatus="failed";
 }
 p->dirty=true;
}
bool Shell::pointer(int x,int y,bool activate,unsigned displayed,uint64_t now){if(p->hooks.navigationOnly||p->hooks.plexTrial)return false;if(!p->active||p->dirty||displayed!=p->rev||x<0||x>=1920||y<0||y>=1080)return false;p->now=now;p->lastActivity=now;p->bootSwitchPending=false;p->bootAppPending=false;if(p->idle){p->idle=false;p->idleStep=0;p->dirty=true;return true;}if(p->autoAt){p->autoAt=0;p->autoBoot=false;p->autoLaunch=false;p->notify("Auto-switch cancelled");return true;}if(p->tileInteraction==Impl::TileMenu){
 const int mx=p->tileMenuX();
 if(x>=mx+12&&x<mx+Impl::tileMenuWidth-12){
  for(int row=0;row<3;++row){
   const int ry=p->tileMenuRowY(row);
   if(y>=ry&&y<ry+Impl::tileMenuRowHeight-6){
    p->tileMenuIndex=row;p->dirty=true;
    if(activate)p->selectTileMenu();
    return true;
   }
  }
 }
 return false;
 }if(p->tileInteraction==Impl::TileRearrange)return false;
 if(p->tileInteraction==Impl::TilePressed)p->clearTileInteraction();
 for(auto i=p->hits.rbegin();i!=p->hits.rend();++i)if(x>=i->x&&x<i->x+i->w&&y>=i->y&&y<i->y+i->h){if(p->homePage()&&i->page>=0){if(p->pan!=p->panTo||p->homeOffset(Impl::Page(i->page))!=p->pan)return false;p->go(Impl::Page(i->page));if(p->page==Impl::Dock){p->dock=i->index;p->syncArt();}else if(p->page==Impl::Shortcuts)p->shortcut=i->index;else if(p->page==Impl::Favorites)p->favorite=i->index;}else if(p->page==Impl::Keyboard)p->kb=i->index;else{p->index=i->index;if(p->page==Impl::Apps)p->updateAppsScroll(false);}p->dirty=true;if(activate)p->activate(true);return true;}
 return false;
}
bool Shell::tick(uint64_t now,int64_t wall){if(!p->active)return false;if(now<p->now)p->lastActivity=now;p->now=now;p->wall=wall;if(p->noSignal)return p->dirty;
 if(p->tileInteraction==Impl::TilePressed&&now>=p->tilePressedAt&&now-p->tilePressedAt>=Impl::tileHoldMs)p->openTileMenu();
 if(wall/60000!=p->minute){p->minute=wall/60000;if(p->idle)++p->idleStep;p->dirty=true;}if(p->toastUntil&&now>=p->toastUntil){p->toast.clear();p->toastUntil=0;p->dirty=true;}if(p->autoAt&&now>=p->autoAt){std::string id=p->autoId;const bool launch=p->autoLaunch;p->autoAt=0;p->autoBoot=false;p->autoLaunch=false;p->action(launch?Launch:Input,id,false);if(!p->active)return false;}else if(p->autoAt)p->dirty=true;
 auto beforeSettings=p->tv.screen();if(p->tv.tick(now)){p->dirty=true;if(beforeSettings!=p->tv.screen()){p->index=p->tv.screen()==native_settings::Controller::Screen::Items&&p->tvStepIndex>=0?clamp(p->tvStepIndex,p->rows().size()):0;p->tvStepIndex=-1;}else if(p->page==Impl::TVSettings&&!p->tv.editing())p->index=clamp(p->index,p->rows().size());}
 if(p->homePage()&&!p->idle&&!p->hooks.navigationOnly&&!p->hooks.plexTrial&&!p->hooks.journeyTrial){p->updateNetwork();p->updateWeather();}
 p->tvNotice();
 if(p->page==Impl::TVSettings&&now>=p->nextSettings){p->nextSettings=now+500;p->dirty=true;}
 int idle=int(number(p->prefs,"alvidaa_idle_minutes"));if(idle&&!p->idle&&p->homePage()&&now-p->lastActivity>=uint64_t(idle)*60000){p->idle=true;p->idleStep=0;if(p->tileInteraction!=Impl::TileNormal)p->clearTileInteraction();p->dirty=true;}if(p->pan!=p->panTo){const double fraction=std::min(1.0,double(now>=p->panAt?now-p->panAt:0)/300.0);const double eased=fraction*fraction*(3.0-2.0*fraction);const int next=fraction>=1.0?p->panTo:p->panFrom+int((p->panTo-p->panFrom)*eased);if(next!=p->pan){p->pan=next;p->dirty=true;}}if(!p->artBefore.empty()&&now-p->artAt<300)p->dirty=true;else p->artBefore.clear();
 if(p->appsScroll!=p->appsScrollTo){double t=std::min(1.0,double(now-p->appsScrollAt)/180.0);t=t*t*(3.0-2.0*t);int next=t>=1.0?p->appsScrollTo:p->appsScrollFrom+int((p->appsScrollTo-p->appsScrollFrom)*t);p->appsScroll=next;p->dirty=true;}
 if(p->focusInit&&(p->focusX!=p->focusToX||p->focusY!=p->focusToY||p->focusW!=p->focusToW)){double t=std::min(1.0,double(now-p->focusAt)/130.0);t=t*t*(3.0-2.0*t);p->focusX=t>=1.0?p->focusToX:p->focusFromX+int((p->focusToX-p->focusFromX)*t);p->focusY=t>=1.0?p->focusToY:p->focusFromY+int((p->focusToY-p->focusFromY)*t);p->focusW=t>=1.0?p->focusToW:p->focusFromW+int((p->focusToW-p->focusFromW)*t);p->dirty=true;}
 if(now>=p->nextCatalog){p->nextCatalog=now+1000;try{std::string data=readFile(p->state,"catalog.json",true);if(!data.empty()&&data!=p->lastCatalog)p->loadCatalog(data);}catch(...){p->notify("Catalog unavailable; retaining current inputs/apps");}try{std::string ldata=readFile(p->state,"launchers.json",true);if(!ldata.empty()&&ldata!=p->lastLaunchers)p->loadLaunchers(ldata);}catch(...){}}
 return p->dirty;}
bool Shell::suspend(){if(p->raster)fmtv_raster_detach_window(p->raster); // before any caller releases the window
 if(!p->tv.suspend()){p->page=Impl::TVSettings;p->index=0;p->autoAt=0;p->autoBoot=false;p->dirty=true;return false;}if(p->page==Impl::TVSettings)p->index=0;p->active=false;p->clearTileInteraction();p->bootAppPending=false;p->held=0;p->autoAt=0;p->autoBoot=false;p->idle=false;p->idleStep=0;p->noSignal=false;p->noSignalId.clear();p->noSignalLabel.clear();p->noSignalStep=0;if(p->raster){fmtv_raster_close(p->raster);p->raster=nullptr;}return true;}
void Shell::resume(uint64_t now,int64_t wall){p->active=true;p->clearTileInteraction();p->held=0;p->lastActivity=now;p->now=now;p->wall=wall;p->dirty=true;p->nextCatalog=0;p->nextNetwork=0;p->networkMode=0;p->networkLink=-1;p->bluetoothCount=-1;}
void Shell::onStrResume(uint64_t now){
 if(p->hooks.navigationOnly||p->hooks.plexTrial||p->hooks.settingsTrial||p->hooks.journeyTrial||!p->active)return;
 p->now=now;p->lastActivity=now;p->clearTileInteraction();p->held=0;p->idle=false;p->idleStep=0;p->nextCatalog=0;p->autoAt=0;p->autoBoot=false;p->dirty=true;
 // The next native input poll is usually byte-identical across a wake; reload it anyway so a deferred switch arms.
 p->nativeInputBytes.clear();
 p->bootAppPending=true;p->bootAppWake=true;p->autoLaunch=false;
 if(!str(p->prefs,"alvidaa_boot_app").empty()){p->bootSwitchPending=false;p->armBootApp();}
 else if(p->resolveBootInput()&&p->sourceReady&&!p->snapshot){p->bootSwitchPending=false;p->armBootSwitch();}
 else p->bootSwitchPending=true;
}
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
  const int savedPage=p->page==Impl::Favorites?int(Impl::Favorites):p->page==Impl::Keyboard&&p->nameKind==Impl::WeatherServer?int(Impl::SettingsRoot):p->page==Impl::SettingsInputOrder?int(Impl::SettingsInputs):p->page==Impl::SettingsFavoriteOrder?int(Impl::SettingsApps):((p->page==Impl::SettingsSideloaded||p->page==Impl::SettingsRemoveNativeApp||p->page==Impl::SettingsNativeApp||p->page==Impl::SettingsNativeAppLog||p->page==Impl::SettingsLaunchers)?int(Impl::SettingsRoot):((p->page>=Impl::SettingsGroups||(p->page==Impl::Keyboard&&p->nameKind!=Impl::InputName))?int(Impl::SettingsGroups):int(p->page)));
  const auto fav=p->favorites();const std::string favoriteId=size_t(p->favorite)<fav.size()?fav[size_t(p->favorite)].id:"";
  J v(O{{"version",J(2.0)},{"favorite",J(double(p->favorite))},{"favoriteId",J(favoriteId)},{"page",J(double(savedPage))},{"index",J(double(p->index))},{"shortcut",J(double(p->shortcut))},{"keyboard",J(double(p->kb))},{"draft",J(p->nameKind!=Impl::InputName?"":p->draft)},{"nameId",J(p->nameKind!=Impl::InputName?"":p->nameId)},{"input",J(p->inputs.empty()?"":p->inputs[size_t(p->dock)].id)},{"app",J(p->overlay.empty()?"":p->overlay[size_t(clamp(p->index,p->overlay.size()))].id)}});
  atomicFile(fd,v.serialize(),"view.json");close(fd);return true;
 }catch(...){if(fd>=0)close(fd);return false;}
}
bool Shell::restoreView(int directory){
 if(p->hooks.navigationOnly||p->hooks.plexTrial)return false;
 int fd=-1;try{fd=ownedDirectory(directory,true);std::string data=readFile(fd,"view.json",true);close(fd);fd=-1;if(data.empty())return true;if(data.size()>4096)return false;J v=parse(data);
  auto integer=[&](const char *key,int max){const J& x=field(v,key);if(!x.is<double>()||!std::isfinite(x.get<double>())||x.get<double>()<0||x.get<double>()>max||std::floor(x.get<double>())!=x.get<double>())throw std::runtime_error("view index");return int(x.get<double>());};
  const int version=integer("version",2);if(version<1)return false;
  int page=integer("page",version==1?8:18),index=integer("index",255),shortcut=integer("shortcut",version==1?7:2),keyboard=integer("keyboard",39);
  if(page>8&&page!=Impl::Favorites)return false;
  int favorite=version==2?integer("favorite",127):0;
  if(version==1&&shortcut>0){const int count=int(std::min(size_t(5),p->favoriteCount()));if(shortcut<=count){if(page==Impl::Shortcuts){page=Impl::Favorites;favorite=shortcut-1;}shortcut=0;}else shortcut=shortcut-count;}
  const std::string draft=str(v,"draft"),name=str(v,"nameId"),input=str(v,"input"),app=str(v,"app"),favoriteId=str(v,"favoriteId");if(favoriteId.size()>80||draft.size()>96||characters(draft)>24||name.size()>80||input.size()>80||app.size()>80)return false;
  if(!p->tv.suspend())return false;
  if(page==Impl::TVSettings&&!p->nativeSettingsEnabled()){page=Impl::Shortcuts;index=0;}
  if(page==Impl::TVSettings){p->tv.enter(p->now);index=0;}p->page=Impl::Page(page);p->index=index;p->shortcut=shortcut;p->favorite=favorite;p->kb=keyboard;p->draft=draft;p->nameId=name;p->nameKind=Impl::InputName;p->editorReturnIndex=0;
  bool hasName=false;for(size_t i=0;i<p->inputs.size();i++)if(p->inputs[i].id==input)p->dock=int(i);
  for(size_t i=0;i<p->allInputs.size();i++)if(p->allInputs[i].id==name)hasName=true;
  if(p->page==Impl::Keyboard&&!hasName)p->page=Impl::SettingsInputs;
  p->index=p->page==Impl::Apps?clamp(index,p->overlay.size()):clamp(index,p->rows().size());
  if(p->page==Impl::Apps)for(size_t i=0;i<p->overlay.size();i++)if(p->overlay[i].id==app){p->index=int(i);break;}
  p->shortcut=clamp(shortcut,p->shortcutCount());p->favorite=clamp(favorite,p->favoriteCount());const auto fav=p->favorites();for(size_t i=0;i<fav.size();++i)if(fav[i].id==favoriteId){p->favorite=int(i);break;}if(p->page==Impl::Favorites&&!p->favoriteCount())p->page=Impl::Dock;if(p->homePage())p->positionHome(true);else p->pan=p->panFrom=p->panTo=p->homeOffset(Impl::Shortcuts);p->focusInit=false;if(p->page==Impl::Apps)p->updateAppsScroll(true);p->held=0;p->clearTileInteraction();p->idle=false;p->idleStep=0;p->autoAt=0;p->autoBoot=false;p->bootAppPending=false;p->hits.clear();p->syncArt();p->dirty=true;return true;
 }catch(...){if(fd>=0)close(fd);return false;}
}
std::string Shell::status()const{J result(O{{"page",J(double(p->page))},{"dock",J(double(p->dock))},{"shortcut",J(double(p->shortcut))},{"navigationStep",J(double(p->navigationStep))},{"index",J(double(p->index))},{"idle",J(p->idle)},{"theme",J(p->themeId())},{"launcher",J(p->activeLauncherId())},{"nativeSettings",J(p->nativeSettingsEnabled())},{"revision",J(double(p->rev))},{"apps",J(double(p->apps.size()))},{"inputs",J(double(p->inputs.size()))},{"toast",J(p->toast)},{"renderMicros",J(double(p->lastRender))}});if(p->hooks.plexTrial){result.get<O>()["plexStep"]=J(double(p->plexStep));result.get<O>()["selectedApp"]=J(p->page==Impl::Apps&&!p->overlay.empty()?p->overlay[size_t(p->index)].id:"");}return result.serialize();}
}
