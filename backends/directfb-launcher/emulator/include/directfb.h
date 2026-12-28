/* SPDX-License-Identifier: MIT
 * Host software interface ONLY. Not the firmware ABI; never package for TV.
 */
#ifndef ALVIDAA_EMULATOR_DIRECTFB_H
#define ALVIDAA_EMULATOR_DIRECTFB_H
#include <stdint.h>
typedef uint8_t u8;
typedef int DFBResult;
enum {DFB_OK=0,DFB_FAILURE=-1,DFB_INVARG=-2,DFB_BUFFEREMPTY=-3};
typedef int DFBDisplayLayerID;
typedef int DFBWindowOptions;
typedef int DFBSurfacePixelFormat;
typedef int DFBSurfaceDrawingFlags;
typedef int DFBSurfaceFlipFlags;
typedef int DFBSurfaceLockFlags;
enum {DSLF_WRITE=1};
typedef int DFBInputDeviceKeySymbol;
enum {DWOP_NONE=0,DWOP_GHOST=1,DWOP_ALPHACHANNEL=2,DWCAPS_ALPHACHANNEL=1,DSPF_UNKNOWN=0,DSPF_ARGB=1,DSDRAW_NOFX=0,DSFLIP_WAITFORSYNC=1};
enum {DWDESC_WIDTH=1,DWDESC_HEIGHT=2,DWDESC_POSX=4,DWDESC_POSY=8,DWDESC_OPTIONS=16,DWDESC_PIXELFORMAT=32,DWDESC_CAPS=64};
enum {DIKS_CURSOR_UP=1,DIKS_CURSOR_DOWN,DIKS_CURSOR_LEFT,DIKS_CURSOR_RIGHT,DIKS_ENTER,DIKS_OK,DIKS_SELECT,DIKS_BACK,DIKS_ESCAPE,DIKS_EXIT,DIKS_HOME,DIKS_BACKSPACE};
enum {DFEC_WINDOW=1,DWET_KEYDOWN=1,DWET_KEYUP,DWET_LOSTFOCUS,DWET_CLOSE,DWET_DESTROYED};
typedef struct {int x,y,w,h;} DFBRectangle;
typedef struct {int x1,y1,x2,y2;} DFBRegion;
typedef struct {unsigned flags,caps;int width,height,posx,posy;DFBWindowOptions options;DFBSurfacePixelFormat pixelformat;} DFBWindowDescription;
typedef union {int clazz;struct {int clazz,type;DFBInputDeviceKeySymbol key_symbol;} window;} DFBEvent;
typedef struct IDirectFB IDirectFB;
typedef struct IDirectFBDisplayLayer IDirectFBDisplayLayer;
typedef struct IDirectFBWindow IDirectFBWindow;
typedef struct IDirectFBSurface IDirectFBSurface;
typedef struct IDirectFBEventBuffer IDirectFBEventBuffer;
struct IDirectFB {DFBResult (*GetDisplayLayer)(IDirectFB*,DFBDisplayLayerID,IDirectFBDisplayLayer**);};
struct IDirectFBDisplayLayer {DFBResult (*CreateWindow)(IDirectFBDisplayLayer*,const DFBWindowDescription*,IDirectFBWindow**);DFBResult (*Release)(IDirectFBDisplayLayer*);};
struct IDirectFBWindow {
 DFBResult (*GetOpacity)(IDirectFBWindow*,u8*);
 DFBResult (*SetOpacity)(IDirectFBWindow*,u8);
 DFBResult (*GetSurface)(IDirectFBWindow*,IDirectFBSurface**);
 DFBResult (*CreateEventBuffer)(IDirectFBWindow*,IDirectFBEventBuffer**);
 DFBResult (*SetOptions)(IDirectFBWindow*,DFBWindowOptions);
 DFBResult (*RequestFocus)(IDirectFBWindow*);
 DFBResult (*GrabKeyboard)(IDirectFBWindow*);
 DFBResult (*UngrabKeyboard)(IDirectFBWindow*);
 DFBResult (*GrabPointer)(IDirectFBWindow*);
 DFBResult (*UngrabPointer)(IDirectFBWindow*);
 DFBResult (*Destroy)(IDirectFBWindow*);
 DFBResult (*Release)(IDirectFBWindow*);
};
struct IDirectFBSurface {
 DFBResult (*GetSize)(IDirectFBSurface*,int*,int*);
 DFBResult (*GetPixelFormat)(IDirectFBSurface*,DFBSurfacePixelFormat*);
 DFBResult (*SetDrawingFlags)(IDirectFBSurface*,DFBSurfaceDrawingFlags);
 DFBResult (*Clear)(IDirectFBSurface*,u8,u8,u8,u8);
 DFBResult (*SetColor)(IDirectFBSurface*,u8,u8,u8,u8);
 DFBResult (*FillRectangle)(IDirectFBSurface*,int,int,int,int);
 DFBResult (*FillRectangles)(IDirectFBSurface*,const DFBRectangle*,unsigned);
 DFBResult (*Flip)(IDirectFBSurface*,const DFBRegion*,DFBSurfaceFlipFlags);
 DFBResult (*Release)(IDirectFBSurface*);
 DFBResult (*Lock)(IDirectFBSurface*,DFBSurfaceLockFlags,void**,int*);
 DFBResult (*Unlock)(IDirectFBSurface*);
};
struct IDirectFBEventBuffer {DFBResult (*GetEvent)(IDirectFBEventBuffer*,DFBEvent*);DFBResult (*Release)(IDirectFBEventBuffer*);};
#endif
