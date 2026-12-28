// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
namespace alvidaa {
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
