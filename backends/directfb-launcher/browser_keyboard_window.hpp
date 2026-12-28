// SPDX-License-Identifier: MIT
#pragma once
#include "browser_keyboard.hpp"
extern "C" {
#include "fmtv/raster.h"
}

namespace browser_keyboard {
struct Window {
    IDirectFB* dfb=nullptr;
    IDirectFBDisplayLayer* layer=nullptr;
    IDirectFBWindow* window=nullptr;
    IDirectFBSurface* surface=nullptr;
    IDirectFBEventBuffer* events=nullptr;
    fmtv_raster* raster=nullptr;
    Keyboard keyboard;
    unsigned revision=0;
    unsigned generation=0;
    bool dirty=false, keys_grabbed=false, pointer_grabbed=false;
    bool saw_key=false, lost_focus=false;
    int overlay_previous=-1;
    KeyPaths paths;

    void close() {
        ime_open=false;
        if(overlay_previous>=0)set_overlay(overlay_previous);
        if(pointer_grabbed)window->UngrabPointer(window);
        if(keys_grabbed)window->UngrabKeyboard(window);
        if(window)window->SetOpacity(window,0);
        if(raster){
            fmtv_raster_detach_window(raster);
            fmtv_raster_close(raster);
        }
        if(events)events->Release(events);
        if(surface)surface->Release(surface);
        if(window){
            window->Destroy(window);
            window->Release(window);
        }
        if(layer)layer->Release(layer);
        if(dfb)dfb->Release(dfb);
        *this=Window();
    }
    bool draw() {
        auto scene=keyboard.draw();
        scene.finish(++revision);
        dirty=false;
        return fmtv_raster_draw(raster,scene.bytes.data(),scene.bytes.size())==0;
    }
    bool show(unsigned id) {
        if(window)return draw();
        generation=id;
        if(create_graphics(&dfb)!=DFB_OK)return false;
        if(dfb->GetDisplayLayer(dfb,1,&layer)!=DFB_OK){layer=nullptr;return false;}
        DFBWindowDescription desc={};
        desc.flags=static_cast<decltype(desc.flags)>(
            DWDESC_WIDTH|DWDESC_HEIGHT|DWDESC_POSX|DWDESC_POSY|DWDESC_OPTIONS|DWDESC_PIXELFORMAT);
        desc.width=1920;
        desc.height=1080;
        // The FMTV renderer uses a fixed full-HD viewport. Only the top
        // 530 pixels of this window are visible along the bottom of the TV.
        desc.posy=550;
        desc.options=DWOP_GHOST;
        desc.pixelformat=DSPF_ARGB;
        if(!layer || layer->CreateWindow(layer,&desc,&window)!=DFB_OK){window=nullptr;return false;}
        if(!window || window->GetSurface(window,&surface)!=DFB_OK){surface=nullptr;return false;}
        if(!surface || window->CreateEventBuffer(window,&events)!=DFB_OK){events=nullptr;return false;}
        raster=fmtv_raster_open_fd(9);
        if(!raster || !events)return false;
        fmtv_raster_attach_window(raster,surface);
        if(!draw() || window->SetOptions(window,DWOP_NONE)!=DFB_OK ||
           window->SetOpacity(window,255)!=DFB_OK || window->RequestFocus(window)!=DFB_OK)return false;
        // A browser pointer moving outside this bottom window can take focus
        // back. Keep both input streams on this window until close().
        keys_grabbed=window->GrabKeyboard(window)==DFB_OK;
        pointer_grabbed=window->GrabPointer(window)==DFB_OK;
        // DirectFB grabs alone do not stop Chromium receiving the arrows.
        // Announce the overlay the way the stock keyboard does.
        overlay_previous=set_overlay(1);
        ime_open=true;
        // 1 keyboard grab, 2 pointer grab, 4 overlay flag set, 8 flag was already set.
        report_result("browser-ime-grabs",(keys_grabbed?1:0)|(pointer_grabbed?2:0)|
                      (overlay_previous>=0?4:0)|(overlay_previous>0?8:0));
        return true;
    }
    int key(int symbol) {
        dirty=true;
        switch(symbol){
            case DIKS_CURSOR_LEFT:keyboard.move(-1,0);break;
            case DIKS_CURSOR_RIGHT:keyboard.move(1,0);break;
            case DIKS_CURSOR_UP:keyboard.move(0,-1);break;
            case DIKS_CURSOR_DOWN:keyboard.move(0,1);break;
            case DIKS_OK:case DIKS_ENTER:case DIKS_SELECT:return keyboard.select();
            case DIKS_BACK:case DIKS_ESCAPE:case DIKS_BACKSPACE:case DIKS_EXIT:return 4;
            default:dirty=false;
        }
        return 0;
    }
};
}
