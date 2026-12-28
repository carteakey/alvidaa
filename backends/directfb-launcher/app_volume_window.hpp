// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "volume_digits.hpp"

// Volume slider shared by the launcher and every app: a small, input-transparent
// DirectFB window at the right edge. No focus, grabs or UI visibility changes,
// even when a keyboard is already open over the player.
struct AppVolumeWindow {
    // The window is larger than the card so the pop can overshoot.
    static constexpr int margin=16,card_width=92,card_height=392;
    static constexpr int width=card_width+2*margin,height=card_height+2*margin;
    static constexpr int track_top=84,track_height=224,track_width=12;
    static constexpr unsigned pop_ms=260,fade_ms=180,hold_ms=1800;

    IDirectFB* dfb=nullptr;
    bool owns_dfb=false;
    IDirectFBDisplayLayer* layer=nullptr;
    IDirectFBWindow* window=nullptr;
    IDirectFBSurface* surface=nullptr;
    std::vector<uint32_t> base,card;
    uint64_t expires=0,last=0;
    float progress=0;       // 0 hidden, 1 fully shown
    float shown=0;          // filled level, gliding toward the target
    int target=0,opacity=0;
    bool muted=false,dirty=false,resting=false;

    void close(){
        if(window)window->SetOpacity(window,0);
        if(surface)surface->Release(surface);
        if(window){window->Destroy(window);window->Release(window);}
        if(layer)layer->Release(layer);
        if(dfb&&owns_dfb)dfb->Release(dfb);
        *this=AppVolumeWindow();
    }
    // DirectFB is configured once per process. While the launcher is drawing it
    // lends its own instance, which must outlive this window; an app session has
    // none, so the window creates and releases one itself.
    bool open(IDirectFB* shared){
        dfb=shared;
        if(!dfb){
            if(create_graphics(&dfb)!=DFB_OK||!dfb){dfb=nullptr;return false;}
            owns_dfb=true;
        }
        if(dfb->GetDisplayLayer(dfb,1,&layer)!=DFB_OK)layer=nullptr;
        if(!layer)return false;
        // The rounded corners need per-pixel alpha, which the vendor only allows
        // on a window created with this capability. Without it the corners are
        // black, so still show the slider if the first request is refused.
        if(!create(true)&&!create(false))return false;
        if(window->GetSurface(window,&surface)!=DFB_OK)surface=nullptr;
        if(!surface)return false;
        int w=0,h=0;
        DFBSurfacePixelFormat format={};
        return surface->GetSize(surface,&w,&h)==DFB_OK&&w==width&&h==height&&
            surface->GetPixelFormat(surface,&format)==DFB_OK&&format==DSPF_ARGB;
    }
    bool create(bool alpha){
        DFBWindowDescription desc={};
        desc.flags=static_cast<decltype(desc.flags)>(
            (alpha?DWDESC_CAPS:0)|DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_POSX|DWDESC_POSY|
            DWDESC_OPTIONS|DWDESC_PIXELFORMAT);
        desc.caps=alpha?DWCAPS_ALPHACHANNEL:0;
        desc.width=width;desc.height=height;
        desc.posx=1920-48-card_width-margin;desc.posy=(1080-height)/2;
        desc.options=static_cast<DFBWindowOptions>(DWOP_GHOST|(alpha?DWOP_ALPHACHANNEL:0));
        desc.pixelformat=DSPF_ARGB;
        // A failed call may leave garbage in the output pointer.
        if(layer->CreateWindow(layer,&desc,&window)!=DFB_OK)window=nullptr;
        return window!=nullptr;
    }

    // Shapes are signed distances in pixels (negative inside), sampled at pixel
    // centers. Half a pixel either side of the edge becomes partial coverage.
    static float box(float x,float y,float cx,float cy,float hw,float hh,float r){
        const float dx=std::fabs(x-cx)-hw+r,dy=std::fabs(y-cy)-hh+r;
        return std::min(std::max(dx,dy),0.f)+std::hypot(std::max(dx,0.f),std::max(dy,0.f))-r;
    }
    static float line(float x,float y,float ax,float ay,float bx,float by,float r){
        const float px=x-ax,py=y-ay,dx=bx-ax,dy=by-ay;
        const float t=std::min(1.f,std::max(0.f,(px*dx+py*dy)/(dx*dx+dy*dy)));
        return std::hypot(px-t*dx,py-t*dy)-r;
    }
    // Arc opening to the right, 45 degrees either side, with round ends.
    static float arc(float x,float y,float cx,float cy,float radius,float r){
        const float px=x-cx,py=std::fabs(y-cy),end=radius*0.70710678f;
        return (px>=py?std::fabs(std::hypot(px,py)-radius):std::hypot(px-end,py-end))-r;
    }
    // Drawn around its own origin: the vertical middle of the cone's wide end.
    static float speaker(float x,float y){
        static constexpr float points[6][2]={{-15,-5},{-9,-5},{0,-13},{0,13},{-9,5},{-15,5}};
        float distance=1e9f;bool inside=false;
        for(int i=0,j=5;i<6;j=i++){
            const float *a=points[i],*b=points[j];
            distance=std::min(distance,line(x,y,a[0],a[1],b[0],b[1],0));
            if((a[1]>y)!=(b[1]>y)&&x<(b[0]-a[0])*(y-a[1])/(b[1]-a[1])+a[0])inside=!inside;
        }
        return (inside?-distance:distance)-2;
    }
    static uint32_t mix(uint32_t below,uint32_t color,float amount){
        uint32_t out=0xff000000;
        for(int shift=0;shift<24;shift+=8){
            const float a=below>>shift&255,b=color>>shift&255;
            out|=uint32_t(a+(b-a)*amount+0.5f)<<shift;
        }
        return out;
    }
    template<class Shape> static void fill(uint32_t* pixels,int x0,int y0,int x1,int y1,uint32_t color,Shape shape){
        for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){
            const float cover=std::min(1.f,std::max(0.f,0.5f-shape(x+0.5f,y+0.5f)));
            if(cover>0)pixels[y*card_width+x]=mix(pixels[y*card_width+x],color,cover);
        }
    }
    static float track(float x,float y){
        return box(x,y,card_width/2.f,track_top+track_height/2.f,track_width/2.f,track_height/2.f,track_width/2.f);
    }
    // The parts that never change: card, outline and empty track.
    static void paint_base(uint32_t* pixels){
        constexpr float cx=card_width/2.f,cy=card_height/2.f,radius=32;
        std::fill(pixels,pixels+card_width*card_height,0xff34425au);
        fill(pixels,0,0,card_width,card_height,0xff121c2c,[&](float x,float y){
            return box(x,y,cx,cy,cx-1.5f,cy-1.5f,radius-1.5f);});
        fill(pixels,38,track_top-1,54,track_top+track_height+1,0xff36445a,track);
        // Scaling the color with alpha leaves no bright fringe whichever way the
        // compositor blends the edge.
        for(int y=0;y<card_height;++y)for(int x=0;x<card_width;++x){
            const float cover=0.5f-box(x+0.5f,y+0.5f,cx,cy,cx,cy,radius);
            if(cover>=1)continue;
            auto& pixel=pixels[y*card_width+x];
            pixel=cover<=0?0:(mix(0,pixel,cover)&0xffffff)|uint32_t(cover*255+0.5f)<<24;
        }
    }
    static void paint_level(uint32_t* pixels,float level,int number,bool muted){
        const uint32_t ink=muted?0xff8b98ac:0xfff5f8ff;
        const auto text=std::to_string(number);
        int left=(card_width-int(text.size())*volume_digits::width)/2;
        const int text_top=48-volume_digits::height/2;
        for(char c:text){
            for(int y=0;y<volume_digits::height;++y)for(int x=0;x<volume_digits::width;++x){
                const char v=volume_digits::rows[c-'0'][y][x];
                auto& pixel=pixels[(text_top+y)*card_width+left+x];
                pixel=mix(pixel,ink,(v<='9'?v-'0':v-'a'+10)/15.f);
            }
            left+=volume_digits::width;
        }
        if(level>0){
            // Clip a rounded end against the track, so low levels keep their length.
            const float bottom=track_top+track_height+track_width,top=track_top+track_height*(1-level/100);
            fill(pixels,38,std::max(int(track_top),int(top))-1,54,track_top+track_height+1,muted?ink:0xff5fe2c0,
                [&](float x,float y){return std::max(track(x,y),
                    box(x,y,card_width/2.f,(top+bottom)/2,track_width/2.f,(bottom-top)/2,track_width/2.f));});
        }
        // Shift each icon so that what is visible stays centered on the card.
        const bool far=!muted&&number>=50;
        const float x0=muted?41:number==0?54:far?43:47,y0=346;
        fill(pixels,20,326,72,366,ink,[&](float x,float y){return speaker(x-x0,y-y0);});
        if(muted)fill(pixels,20,326,72,366,0xffff7979,[&](float x,float y){
            return std::min(line(x,y,x0+11,y0-6,x0+23,y0+6,1.75f),line(x,y,x0+11,y0+6,x0+23,y0-6,1.75f));});
        else{
            if(number>0)fill(pixels,20,326,72,366,ink,[&](float x,float y){return arc(x,y,x0,y0,11,1.75f);});
            if(far)fill(pixels,20,326,72,366,ink,[&](float x,float y){return arc(x,y,x0,y0,20,1.75f);});
        }
    }
    // Place the card in the window, resampling only while the pop is running.
    static void place(const uint32_t* card,void* memory,int pitch,float scale,float slide){
        uint32_t row[width];
        for(int y=0;y<height;++y){
            std::memset(row,0,sizeof row);
            if(scale==1&&slide==0){
                if(y>=margin&&y<margin+card_height)
                    std::memcpy(row+margin,card+(y-margin)*card_width,card_width*4);
            }else{
                const float v=(y+0.5f-height/2.f)/scale+card_height/2.f-0.5f;
                const int vy=int(std::floor(v)),fy=int((v-vy)*256);
                if(vy>=-1&&vy<card_height)for(int x=0;x<width;++x){
                    const float u=(x+0.5f-width/2.f-slide)/scale+card_width/2.f-0.5f;
                    const int ux=int(std::floor(u)),fx=int((u-ux)*256);
                    if(ux<-1||ux>=card_width)continue;
                    auto at=[&](int px,int py){return px<0||py<0||px>=card_width||py>=card_height?0u:card[py*card_width+px];};
                    const uint32_t a=at(ux,vy),b=at(ux+1,vy),c=at(ux,vy+1),d=at(ux+1,vy+1);
                    if(a==b&&a==c&&a==d){row[x]=a;continue;}
                    for(int shift=0;shift<32;shift+=8){
                        const uint32_t top=(a>>shift&255)*(256-fx)+(b>>shift&255)*fx;
                        const uint32_t low=(c>>shift&255)*(256-fx)+(d>>shift&255)*fx;
                        row[x]|=((top*(256-fy)+low*fy)>>16)<<shift;
                    }
                }
            }
            std::memcpy(static_cast<unsigned char*>(memory)+y*pitch,row,sizeof row);
        }
    }

    bool animating()const{return window&&!resting;}
    bool show(int level,bool mute,uint64_t now,IDirectFB* shared=nullptr){
        if(level<0||level>100)return false;
        if(!surface){
            if(!open(shared)){close();return false;}
            base.resize(card_width*card_height);
            paint_base(base.data());
            shown=level;last=now;
        }
        dirty|=level!=target||mute!=muted||card.empty();
        target=level;muted=mute;expires=now+hold_ms;
        if(resting)last=now;    // Time spent at rest is not animation time.
        resting=false;
        return true;
    }
    // Advance the animation. The window closes itself once it has faded out.
    void tick(uint64_t now){
        if(!window)return;
        const bool leaving=now>=expires;
        if(resting){
            if(!leaving)return;
            resting=false;last=expires;
        }
        // A stalled frame must not skip the whole pop.
        const float elapsed=now>last?std::min<uint64_t>(now-last,50):0;
        last=now;
        progress=leaving?progress-elapsed/fade_ms:std::min(1.f,progress+elapsed/pop_ms);
        if(leaving&&progress<=0){close();return;}
        if(shown!=target){
            shown+=(target-shown)*(1-std::exp(-elapsed/60));
            if(std::fabs(target-shown)<0.2f)shown=target;
            dirty=true;
        }
        if(!draw(leaving)){close();return;}
        resting=!leaving&&progress>=1&&shown==target;
    }
    bool draw(bool leaving){
        if(dirty){
            card=base;
            paint_level(card.data(),shown,target,muted);
            dirty=false;
        }
        // Ease out with a slight overshoot on entry; shrink a little on exit.
        const float rest=progress-1;
        const float ease=progress>=1?1:leaving?progress:1+rest*rest*(2.70158f*rest+1.70158f);
        const float scale=progress>=1?1:leaving?0.9f+0.1f*ease:0.7f+0.3f*ease;
        const float slide=progress>=1?0:18*(1-std::min(1.f,ease));
        void* memory=nullptr;int pitch=0;
        if(surface->Lock(surface,DSLF_WRITE,&memory,&pitch)!=DFB_OK)return false;
        const bool valid=memory&&pitch>=width*4&&pitch<=65536;
        if(valid)place(card.data(),memory,pitch,scale,slide);
        if(surface->Unlock(surface)!=DFB_OK||!valid)return false;
        if(surface->Flip(surface,nullptr,DSFLIP_WAITFORSYNC)!=DFB_OK)return false;
        const int wanted=int(245*std::min(1.f,progress*(leaving?1.f:2.f)));
        if(wanted==opacity)return true;
        opacity=wanted;
        return window->SetOpacity(window,static_cast<unsigned char>(wanted))==DFB_OK;
    }
};
