// SPDX-License-Identifier: MIT
#pragma once
#include "alvidaa/canvas.hpp"
#define PICOJSON_USE_LOCALE 0
#include "alvidaa/vendor/picojson.h"

namespace browser_keyboard {
using Json = picojson::value;
using Row = std::vector<std::string>;

inline size_t next(const std::string& text, size_t offset) {
    if(offset >= text.size()) return text.size();
    do { ++offset; } while(offset < text.size() && (text[offset] & 0xc0) == 0x80);
    return offset;
}
inline size_t previous(const std::string& text, size_t offset) {
    if(!offset) return 0;
    do { --offset; } while(offset && (text[offset] & 0xc0) == 0x80);
    return offset;
}
// Chromium and JavaScript count UTF-16 code units. Editing uses UTF-8 byte offsets.
inline size_t units(const std::string& text, size_t start=0) {
    size_t count=0;
    for(size_t i=start;i<text.size();i=next(text,i))
        count+=static_cast<unsigned char>(text[i])>=240?2:1;
    return count;
}
inline Row letters(const std::string& text) {
    Row keys;
    for(size_t i=0;i<text.size();i=next(text,i))
        keys.push_back(text.substr(i,next(text,i)-i));
    return keys;
}

// One physical press can arrive as both an APM callback and a window event.
// The first path to report a key owns it; the other path's copy is dropped.
struct KeyPaths {
    struct Last { int symbol=0, path=-1; uint64_t at=0; } last[8];
    bool admit(int symbol,int path,uint64_t now) {
        Last* slot=&last[0];
        for(auto& item:last){
            if(item.symbol==symbol){slot=&item;break;}
            if(item.at<slot->at)slot=&item;
        }
        if(slot->symbol==symbol && slot->path!=path && now-slot->at<500)return false;
        slot->symbol=symbol;slot->path=path;slot->at=now;
        return true;
    }
};

struct Keyboard {
    bool upper=false, password=false, deferred=false;
    int symbols=0, row=1, column=4;
    std::string text, app="16"; // app: the runtime ID that receives replies.
    size_t cursor=0, limit=4096;
    std::vector<Row> rows;

    void layout() {
        rows.clear();
        if(symbols){
            if(symbols==1){
                rows={letters("1234567890"),letters("!@#$%^&*()_"),letters("-+=[]{}<>:/"),letters(".,?;'\u0022|~`\\")};
            }else{
                rows={letters("1234567890"),letters("€£¥¢§©®™№°"),letters("±×÷√π•…–—"),letters("«»“”‘’„¿¡")};
            }
            rows[3].insert(rows[3].begin(),symbols==1?"2/2":"1/2");
        }else{
            rows={letters("1234567890"),letters(upper?"QWERTYUIOP":"qwertyuiop"),
                  letters(upper?"ASDFGHJKL./":"asdfghjkl./"),letters(upper?"ZXCVBNM,@-":"zxcvbnm,@-")};
        }
        if(!symbols)rows[3].insert(rows[3].begin(),upper?"abc":"ABC");
        rows[0].push_back("Del");
        rows[1].push_back("Clear");
        rows.push_back({symbols?"ABC":"#+=","Space","<",">",".","Done"});
        column=std::min(column,int(rows[row].size())-1);
    }
    void open(const Json& params) {
        const auto& value=params.get("keyWords");
        text=value.is<std::string>()?value.get<std::string>():"";
        password=params.get("inputType").to_str()=="password";
        deferred=params.get("showInput").evaluate_as_boolean();
        const auto& max=params.get("maxLength");
        limit=max.is<double>() && max.get<double>()>=0 && max.get<double>()<4096?
            size_t(max.get<double>()):4096;
        cursor=text.size();
        const auto& offset=params.get("cursorPositionOffset");
        if(offset.is<double>() && offset.get<double>()>=0){
            size_t pos=0;
            cursor=0;
            while(cursor<text.size()){
                pos+=static_cast<unsigned char>(text[cursor])>=240?2:1;
                if(pos>offset.get<double>())break;
                cursor=next(text,cursor);
            }
        }
        symbols=0;
        upper=false;
        row=params.get("inputType").to_str().find("number")==0?0:1;
        column=4;
        layout();
    }
    int edge(int r,int c) const {
        static const int bottom[]={0,150,780,905,1030,1155,1400};
        return r==4?bottom[c]:1400*c/int(rows[r].size());
    }
    void move(int dx,int dy) {
        int x=(edge(row,column)+edge(row,column+1))/2;
        row=(row+dy+5)%5;
        int n=int(rows[row].size());
        if(dx)column=(column+dx+n)%n;
        else{
            column=0;
            while(column+1<n && edge(row,column+1)<=x)++column;
        }
    }
    int select() {
        std::string key=rows[row][column];
        if(row==4){
            switch(column){
            case 0:symbols=symbols?0:1;layout();return 0;
            case 1:key=" ";break;
            case 2:cursor=previous(text,cursor);return 14;
            case 3:cursor=next(text,cursor);return 14;
            case 5:return 10;
            }
        }else if(row==3 && column==0){
            if(symbols)symbols=3-symbols;
            else upper=!upper;
            layout();
            return 0;
        }else if(row<2 && column==int(rows[row].size())-1){
            size_t start=row==0?previous(text,cursor):0;
            text.erase(start,row==0?cursor-start:std::string::npos);
            cursor=start;
            return 9;
        }
        if(units(text)+units(key)>limit)return 0;
        text.insert(cursor,key);
        cursor+=key.size();
        return 2;
    }
    std::string reply(int code) const {
        picojson::object params;
        params["keyWords"]=Json(text);
        params["display"]=Json(double(code==14?2:code));
        params["currentKeyDisPlay"]=Json(double(code));
        params["inputLan"]=Json(std::string("ENG"));
        params["cursorPositionOffset"]=Json(-double(units(text,cursor)));
        picojson::object message;
        message["type"]=Json(std::string("IMEMessage"));
        message["source"]=Json(std::string("launcher"));
        message["DestAppID"]=Json(app);
        message["msgType"]=Json(std::string("virtualkeyboard"));
        message["action"]=Json(std::string("vidaaInputMethod"));
        message["params"]=Json(params);
        return Json(message).serialize();
    }
    alvidaa::Canvas draw() const {
        alvidaa::Canvas canvas;
        canvas.rect(0,0,1920,1080,0xff101623);
        size_t left=cursor,right=cursor;
        for(int i=0;i<36;++i)left=previous(text,left);
        for(int i=0;i<12;++i)right=next(text,right);
        auto preview=[&](size_t begin,size_t end){
            auto part=text.substr(begin,end-begin);
            return password?std::string(units(part),'*'):part;
        };
        canvas.text(preview(left,cursor)+"|"+preview(cursor,right),264,23,1250,32);
        canvas.text("EN",1530,23,120,28,0xff93c5fd,600,1);
        for(int r=0;r<5;++r){
            for(int c=0;c<int(rows[r].size());++c){
                int x=260+edge(r,c),w=edge(r,c+1)-edge(r,c)-8,y=84+r*84;
                bool focus=r==row && c==column;
                canvas.rect(x,y,w,76,focus?0xfff8fafc: r==4 && c==5?0xff1754a4:0xff293449,12);
                const auto& key=rows[r][c];
                int size=units(key)>5 && w<150?22:units(key)>2?27:34;
                canvas.text(key,x,y+(76-size*135/100)/2,w,size,focus?0xff101623:0xfff8fafc,600,1);
            }
        }
        return canvas;
    }
};
}
