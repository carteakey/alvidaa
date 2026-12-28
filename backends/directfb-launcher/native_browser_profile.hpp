// SPDX-License-Identifier: MIT
#pragma once
#include "model_record.hpp"
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace native_browser {
inline std::string quote(const std::string& value) {
    const char* digits="0123456789abcdef";std::string out="\"";
    for(unsigned char c:value){
        if(c=='"'||c=='\\'){out+='\\';out+=char(c);}
        else if(c<32){out+="\\u00";out+=digits[c>>4];out+=digits[c&15];}
        else out+=char(c);
    }
    return out+'"';
}
struct Policy {
    std::string route,profileSha256;
    unsigned generation=0,revision=0;
    bool privacy=false,consent=false,resources=false,ownership=false,profile=false;
};
// Only trusted compiled integration may construct these. No catalogue/pipe/FD
// deserializer exists. The registry copies the definitions and exposes const refs.
struct Profile {
    std::string appId,url,profileSha256,appConfigs;
    unsigned storeType=0;
    bool isGameApp=false;
    // Explicit qualification of THIS app's normal Exit, never inherited Plex evidence.
    bool returnQualified=false;
    std::string returnLast,returnInput;
    std::function<Policy(unsigned,unsigned)> sample;
    // Trusted message implementation checks the exact permitted reply schema and
    // outstanding app/session request; braces alone never authorize a message.
    std::function<bool(const std::string&,unsigned)> replyAllowed;
    std::string route() const {return "app:"+appId;}
};
inline bool engine(unsigned store,std::string& type,std::string& resolution) {
    resolution="720P";
    switch(store){
    case 93:type="netrange";break;case 95:type="opera";break;
    case 97:type="hbbtv";break;case 98:type="store";break;
    case 99:type="store";resolution="1080P";break;
    case 100:type="hibrowser";resolution="1080P";break;
    case 101:type="oppapp";resolution="";break;
    case 102:type="googleassistant";resolution="";break;
    default:return false;
    }
    return true;
}
// Numeric runtime IDs that P1015 537.js At()/it() dispatch to the third-party
// browser class ot. Plex (42) keeps its own pinned launch path. Membership is not
// launch authority: the root broker re-resolves the catalog launch fields and
// reads the app config before admission and again at launch.
inline bool catalog_app_id(const std::string& id) {
    if(id.empty()||id.size()>16||id.find_first_not_of("0123456789")!=std::string::npos||id[0]=='0')return false;
    for(const char* native:{"42","1","2","3","4","16","38","188","190","193","2105","2359","165","364","365","370","44","34","206","369","1724","391"})if(id==native)return false;
    return true;
}
inline bool is_browser_app_id(const std::string& id) {return id=="16";}
// Side-loaded web tile (Appinfo.json row with a non-numeric Id): "tile_" + Id,
// [A-Za-z0-9_.-]{1,48}, not all digits. The root broker owns the Appinfo.json read
// and the URL policy (sideLoadedTiles); see supervisor/app_profile.hpp.
inline bool side_loaded_tile_id(const std::string& id) {
    if(id.compare(0,5,"tile_")!=0||id.size()<6||id.size()>53)return false;
    const std::string raw=id.substr(5);
    if(raw.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")!=std::string::npos)return false;
    return raw.find_first_not_of("0123456789")!=std::string::npos;
}
inline bool valid(const Profile& p) {
    if(!catalog_app_id(p.appId))return false;
    std::string type,resolution;
    return engine(p.storeType,type,resolution)&&p.url.compare(0,8,"https://")==0&&p.url.size()>8&&p.url.size()<=2048&&
        p.url.find_first_of(" \t\r\n") == std::string::npos&&p.profileSha256.size()==64&&
        p.profileSha256.find_first_not_of("0123456789abcdef")==std::string::npos&&
        !p.appConfigs.empty()&&p.appConfigs.size()<=10240&&p.returnQualified&&
        !p.returnLast.empty()&&p.returnLast.size()<=512&&p.returnInput=="HDMI3"&&bool(p.sample)&&bool(p.replyAllowed);
}
class Registry {
    const std::vector<Profile> profiles_;
public:
    explicit Registry(std::vector<Profile> profiles={}):profiles_(std::move(profiles)){}
    const Profile* find(const std::string& route) const {
        const Profile* found=nullptr;
        for(const auto& p:profiles_)if(p.route()==route){if(found||!valid(p))return nullptr;found=&p;}
        return found;
    }
    bool allows(const std::string& route) const {return route=="42"||find(route);}
    // Catalogue IDs select only an independently registered profile, never a URL.
    std::string ui_route(const std::string& id) const {
        if(id=="42")return id;
        const Profile* profile=find(id);
        if(!profile)profile=find("app:"+id);
        return profile?profile->route():std::string();
    }
};
// Deliberately empty. Actual 9Now1671 is NOT a qualified registration.
inline Registry production_profiles(){return Registry();}
inline bool allows(const Profile& p,const Policy& e,unsigned generation,unsigned revision) {
    return e.route==p.route()&&e.profileSha256==p.profileSha256&&e.generation==generation&&e.revision==revision&&
        e.privacy&&e.consent&&e.resources&&e.ownership&&e.profile;
}
inline std::string identity(const Profile& p,unsigned generation) {
    return ",\"route\":"+quote(p.route())+",\"generation\":"+std::to_string(generation);
}
inline std::string policy_receipt(const Profile& p,const Policy& e,unsigned generation,unsigned revision) {
    return ",\"appPolicy\":{\"route\":"+quote(p.route())+",\"generation\":"+std::to_string(generation)+
        ",\"revision\":"+std::to_string(revision)+",\"profileSha256\":"+quote(e.profileSha256)+
        ",\"privacy\":"+(e.privacy?"true":"false")+",\"consent\":"+(e.consent?"true":"false")+
        ",\"resources\":"+(e.resources?"true":"false")+",\"ownership\":"+(e.ownership?"true":"false")+
        ",\"profile\":"+(allows(p,e,generation,revision)?"true":"false")+"}";
}
// 537.js class ot, ordinary launcher (pid 206), unpackaged, no extra options,
// no canary URL, no kid preload. sendCMD in sdk.js adds uptime and invokes [t,4,JSON].
inline std::string payload(const Profile& p,uint64_t timestamp,uint64_t uptime) {
    std::string type,resolution;if(!valid(p)||!engine(p.storeType,type,resolution))return {};
    return "{\"id\":"+quote(p.appId)+",\"name\":\"browser\",\"pid\":\"206\",\"appType\":\"browserType\",\"url\":"+quote(p.url)+
        ",\"type\":"+quote(type)+",\"resolution\":"+quote(resolution)+",\"reason\":4,\"option\":{\"resolution\":"+quote(resolution)+
        ",\"startby\":\"\",\"AppConfigs\":"+quote(p.appConfigs)+",\"appStartTime\":"+std::to_string(timestamp)+
        ",\"grayURL\":\"\",\"preload\":0},\"issuer\":\"\",\"isGameApp\":"+(p.isGameApp?"true":"false")+
        ",\"ExitBy\":\"\",\"starttime\":"+std::to_string(uptime)+"}";
}
// The class ot request as submitted and TV-qualified for Plex (app 42): same keys
// and order; reloadTV/grayURL/extraInfo are undefined for launcher tiles and
// therefore absent. isGameApp is !!AppConfigs.isGameApplication, as in 537.js.
inline std::string launch_payload(const std::string& appId,const std::string& url,const std::string& type,
                                  const std::string& resolution,const std::string& appConfigs,bool isGameApp,
                                  uint64_t timestamp,uint64_t starttime) {
    // HiBrowser's headless style keeps its virtual mouse while omitting its UI.
    const std::string style = appId == "tile_homeassistant" && type == "hibrowser"
        ? ",\"style\":\"headless\"" : "";
    // Keep the catalogue's browser token as the admission identity. Set the
    // home page only in the actual Browser launch request.
    const std::string launchUrl = appId == "16" && type == "hibrowser" && url == "browser"
        ? "https://html.duckduckgo.com/html/" : url;
    return "{\"id\":"+quote(appId)+",\"name\":\"browser\",\"pid\":\"206\",\"appType\":\"browserType\",\"url\":"+quote(launchUrl)+
        ",\"type\":"+quote(type)+",\"resolution\":"+quote(resolution)+",\"reason\":4,\"option\":{\"resolution\":"+quote(resolution)+
        ",\"startby\":\"\",\"preload\":0,\"AppConfigs\":"+quote(appConfigs)+",\"appStartTime\":"+std::to_string(timestamp)+style+
        "}"+style+",\"issuer\":\"\",\"isGameApp\":"+(isGameApp?"true":"false")+",\"ExitBy\":\"\",\"starttime\":"+std::to_string(starttime)+"}";
}
// Launch fields for a catalog browser app, supplied by the root broker with the
// launch command: store type and URL from AllAppsData, AppConfigs read from
// /opt/webengine/configs/<id>_config.json at launch time. Bounds only here.
struct CatalogLaunch { std::string appId,url,type,resolution,appConfigs; bool isGameApp=false; };
// Longest service line carrying one: hex URL (2048) + hex config (10240) + fields.
constexpr unsigned catalog_launch_line=24832;
inline bool unhex(const std::string& hex,size_t maximum,std::string& out) {
    if(hex.empty()||hex.size()%2||hex.size()>maximum*2)return false;
    auto digit=[](char c)->int{return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;};
    out.clear();
    for(size_t i=0;i<hex.size();i+=2){
        int a=digit(hex[i]),b=digit(hex[i+1]);if(a<0||b<0)return false;
        const char c=char(a*16+b);if(c=='\0')return false;out+=c;
    }
    return true;
}
inline bool catalog_launch(const std::string& appId,const std::string& store,const std::string& urlHex,
                           const std::string& configHex,const std::string& game,CatalogLaunch& out,const char** why=nullptr) {
    // why (optional): fixed diagnostic literal naming the failed check, never a value.
    auto fail=[&](const char* reason){if(why)*why=reason;return false;};
    const bool tile=side_loaded_tile_id(appId);
    const bool browser=is_browser_app_id(appId);
    if(!catalog_app_id(appId)&&!tile&&!browser)return fail("catalog-app");
    if(store.empty()||store.size()>3||store.find_first_not_of("0123456789")!=std::string::npos)return fail("catalog-store");
    if(game!="0"&&game!="1")return fail("catalog-game");
    CatalogLaunch value;value.appId=appId;value.isGameApp=game=="1";
    if(!engine(unsigned(std::stoul(store)),value.type,value.resolution))return fail("catalog-engine");
    if(!unhex(urlHex,2048,value.url))return fail("catalog-url-hex");
    if(!unhex(configHex,10240,value.appConfigs))return fail("catalog-config-hex");
    // Store apps: https only. Tiles may also be file:/// pages or plain http (LAN by default, checked by the broker).
    const bool https=value.url.compare(0,8,"https://")==0;
    const bool tile_scheme=value.url.compare(0,8,"file:///")==0||value.url.compare(0,7,"http://")==0;
    if(browser){
        if(value.url!="browser"||value.type!="hibrowser")return fail("catalog-browser-shell");
    }else if((!https&&!(tile&&tile_scheme))||value.url.size()<=8)return fail("catalog-url-scheme");
    for(unsigned char c:value.url)if(c<=32||c==127)return fail("catalog-url-chars");
    out=std::move(value);return true;
}
// Native app families started from the launcher bar (finding 142): 537.js At()
// classes $e (Netflix), ze (YouTube/Kids/TV), Je (Prime) and ct (Freevee). Same
// transport as the browser launch; only the payload differs. Refused natives:
// Vudu 4 (url parser crashes on an empty url), Google Play Movies 188 (stock
// sends no name: dead), EPOS 190 / Yeelight 2359 (not on the
// launcher bar path qualified here) and the it() system IDs (pages rendered by
// hisenseUI itself, nothing to start without the stock UI).
struct NativeFamily { const char* appId; const char* name; bool issuer; bool recordUrl; };
inline const NativeFamily* native_family(const std::string& id) {
    static const NativeFamily families[]={
        {"1","netflix",true,false},{"2","amazon",true,true},{"3","youtube",true,false},
        {"38","youtube_kids",true,true},{"193","youtube_tv",true,true},{"2105","freevee",false,true}};
    for(const auto& family:families)if(id==family.appId)return &family;
    return nullptr;
}
// IDs the launcher may start: catalog browser apps, native families, side-loaded
// tiles and the TV browser shell. Plex 42 has its own pinned route.
inline bool launch_app_id(const std::string& id){return catalog_app_id(id)||native_family(id)||side_loaded_tile_id(id)||is_browser_app_id(id);}
// Request-driven only. An app with a built-in keyboard need not send IME events.
inline bool keyboard_app_id(const std::string& id){return launch_app_id(id)||id=="42";}
inline bool keyboard_sender(const std::string& app,const std::string& sender){
    const auto* family=native_family(app);
    return keyboard_app_id(app)&&(sender=="browser"||sender==app||
        (family&&sender==family->name)||(app=="42"&&sender=="plex"));
}
// Stock builder key order for a launcher-bar start (startMethod LAUNCHER_*, pid
// 206). sendCMD appends reason 4 (natives never set it) and starttime. No option,
// AppConfigs, resolution, isGameApp or ExitBy. YouTube 3 sends the fixed Cobalt
// launch string; Netflix sends url "" (a record url would become "deeplink:"+url);
// Prime, Kids, YouTube TV and Freevee send their AllAppsData record url.
inline std::string native_launch_payload(const NativeFamily& family,const std::string& url,uint64_t starttime) {
    const bool youtube=std::string(family.appId)=="3";
    // The CRLF of the YouTube launch string as JSON.stringify writes it; record
    // urls never contain control characters (native_launch). quote() is left
    // unchanged so browser payloads stay byte-identical.
    return "{\"id\":"+quote(family.appId)+",\"name\":"+quote(family.name)+",\"pid\":\"206\",\"appType\":\"nativeType\",\"url\":"+
        (youtube?std::string("\"source:youtube\\r\\nlaunch:launcher\\r\\nurl:?launch=launcher\""):quote(family.recordUrl?url:""))+
        ",\"type\":"+quote(youtube?"launcher":"")+",\"reloadTV\":\"1\""+(family.issuer?",\"issuer\":\"\"":"")+
        ",\"reason\":4,\"starttime\":"+std::to_string(starttime)+"}";
}
// Launch fields for a native family, supplied by the root broker with the launch
// command: "-" (no url) or the hex AllAppsData record url for recordUrl families.
struct NativeLaunch { const NativeFamily* family=nullptr; std::string url; };
inline bool native_launch(const std::string& appId,const std::string& urlHex,NativeLaunch& out,const char** why=nullptr) {
    auto fail=[&](const char* reason){if(why)*why=reason;return false;};
    NativeLaunch value;value.family=native_family(appId);
    if(!value.family)return fail("native-app");
    if(urlHex!="-"){
        if(!value.family->recordUrl)return fail("native-url-unexpected");
        if(!unhex(urlHex,2048,value.url))return fail("native-url-hex");
        for(unsigned char c:value.url)if(c<32||c==127)return fail("native-url-chars");
    }
    out=std::move(value);return true;
}
// Model record holds key1=value1 and key2=value2 under the shared record rule
// (model_record.hpp, same as the supervisor and native_service.cjs).
inline bool pair(const std::string& json,const std::string& key1,const std::string& value1,
                 const std::string& key2,const std::string& value2) {
    std::map<std::string,std::string> fields;
    return alvidaa_model_record::decode(json,{key1,key2},fields)&&fields[key1]==value1&&fields[key2]==value2;
}
// Screen Sharing is a source path, not a physical input or catalogue app.
inline const char* screen_share_id(){return "MIRACAST";}
// Stock 537.js local-page start (he()) for the miracast source, then sdk.js::sendCMD.
inline std::string screen_share_payload(uint64_t starttime) {
    return "{\"name\":\"miracast\",\"id\":\"miracast\",\"pid\":\"206\",\"appType\":\"uiAppType\",\"url\":\"\",\"type\":\"\",\"reloadTV\":\"0\",\"reason\":4,\"starttime\":"+
        std::to_string(starttime)+"}";
}
inline bool is_airplay_route(const std::string& id) { return id=="AirPlayBridge"; }
inline bool valid_airplay_from(const std::string& from) {
    return from=="AirPlayApp"||from=="SwitchInput"||from=="TVInput"||from=="Setting"||from=="HomeKitSetting";
}
inline bool valid_airplay_session_id(const std::string& sid) {
    return !sid.empty()&&alvidaa_model_record::simple_value(sid);
}
// Stock system-ui/apps/air-play/js/app.js (R/O) + sdk.js::sendCMD payload for
// launching AirPlayApp via AirPlayBridge on MTK9602/VIDAA when AirPlay starts.
inline std::string airplay_launch_payload(const std::string& from,const std::string& sessionid,
                                          uint64_t starttime,int& reason_out) {
    if(!valid_airplay_from(from))return {};
    if((from=="AirPlayApp"||from=="SwitchInput")&&!valid_airplay_session_id(sessionid))return {};
    if(!sessionid.empty()&&!valid_airplay_session_id(sessionid))return {};
    reason_out=(from=="AirPlayApp"||from=="Setting"||from=="HomeKitSetting")?4:16;
    const std::string param="{\"type\":\"AirPlayMessage\",\"source\":\"launcher\",\"cmd\":\"start\",\"from\":"+
        quote(from)+",\"sessionid\":"+quote(sessionid)+"}";
    return "{\"id\":\"AirPlayBridge\",\"name\":\"AirPlayBridge\",\"pid\":\"\",\"appType\":\"nativeType\",\"type\":null,\"param\":"+
        quote(param)+",\"reason\":"+std::to_string(reason_out)+",\"multiviewMsg\":{},\"reloadTV\":\"1\",\"starttime\":"+
        std::to_string(starttime)+"}";
}
}
