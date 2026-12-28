// SPDX-License-Identifier: MIT
#pragma once
#include <fcntl.h>
#include <string>
#include <sys/stat.h>

namespace alvidaa {
// Resolve once per catalog refresh. Only the local asset pack supplies images.
// Fixed IDs also cover translated or renamed tiles. Match names exactly so
// e.g. YouTube Kids and unrelated third-party clients don't inherit YouTube.
inline std::string appIcon(int assets,const std::string& id,const std::string& name){
    auto available=[assets](const std::string& key){
        struct stat st={};
        return fstatat(assets,(key+".rgba").c_str(),&st,AT_SYMLINK_NOFOLLOW)==0 &&
               S_ISREG(st.st_mode) && st.st_size>12 && !(st.st_mode&0022);
    };
    if(!id.empty() && id.size()<=76 &&
       id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos &&
       available("app_"+id))return "app_"+id;

    static const struct {const char *id,*label,*key;} icons[]={
        {"1","netflix","icon_netflix"},{"2","primevideo","icon_prime"},
        {"","amazonprimevideo","icon_prime"},{"3","youtube","icon_youtube"},
        {"38","youtubekids","icon_youtubekids"},{"47","deezer","icon_deezer"},
        {"2378","max","icon_max"},{"","hbomax","icon_max"},
        {"2256","spotify","icon_spotify"},{"","googleplay","icon_googleplay"},
        {"","redbulltv","icon_redbull"},{"","ted","icon_ted"},
        {"","steamlink","icon_steam"},{"","steam","icon_steam"},{"","foxsports","icon_fox"},
        {"tile_jellyfin-web","jellyfin","icon_jellyfin"},
        {"tile_home-assistant","homeassistant","symbol_home"},
        {"16","tvbrowser","app_16"},{"","browser","app_16"},
        {"15","accuweather","symbol_partly_cloudy_day"},{"44","media","symbol_play"},
        {"42","plex","symbol_chevron_right"},{"164","appstore","symbol_apps"},
        {"","airplay","symbol_cast"},{"","livetv","symbol_live_tv"}
    };
    std::string label;
    for(char ch:name){
        if(ch==' '||ch=='-'||ch=='_'||ch=='\t')continue;
        label+=ch>='A'&&ch<='Z'?char(ch+32):ch;
    }
    for(const auto& icon:icons)
        if(*icon.id && id==icon.id && available(icon.key))return icon.key;
    for(const auto& icon:icons)
        if(label==icon.label && available(icon.key))return icon.key;
    return {};
}
}
