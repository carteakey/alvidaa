#include "modal-paint.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#define W AG_HOME_LOGICAL_WIDTH
#define H AG_HOME_LOGICAL_HEIGHT
static bool content_valid(const ag_home_modal_content *c){
 if(!c||c->notice>6||c->sources.count>AG_HOME_SOURCE_PAGE_ITEMS||c->recovery_feedback>AG_HOME_SOURCE_FEEDBACK_BUSY)return false;
 if(c->notice)return true;
 if(c->recovery)return true;
 const ag_home_source_view *v=&c->sources;
 if(!v->is_open||v->feedback>AG_HOME_SOURCE_FEEDBACK_BUSY||v->pages>6||
    (v->pages?v->page>=v->pages:v->page!=0)||v->empty!=(v->pages==0)||v->empty!=(v->count==0))return false;
 for(unsigned i=0;i<v->count;i++){
  const ag_home_source_card *a=&v->cards[i];ag_home_source_catalog test={.revision=1,.count=1};test.items[0]=a->item;
  if(!ag_home_source_catalog_valid(&test)||a->index!=v->page*6+i||a->x!=72+(i%3)*384||a->y!=180+(i/3)*180||a->w!=360||a->h!=156||!isfinite(a->target_scale)||a->target_scale<1||a->target_scale>1.04f)return false;
 }
 return true;
}
bool ag_home_modal_font_valid(const ag_home_modal_font *f){
 if(!f||!f->codepoints||!f->advances||!f->alpha||!f->count||f->count>1024||!f->columns||f->columns>64||
    !f->cell_width||f->cell_width>64||!f->cell_height||f->cell_height>64||
    f->width!=f->columns*f->cell_width||f->width>2048||f->height>2048||
    f->height<((f->count+f->columns-1)/f->columns)*f->cell_height)return false;
 bool fallback=false;
 for(unsigned i=0;i<f->count;i++){
  if((i&&f->codepoints[i]<=f->codepoints[i-1])||!isfinite(f->advances[i])||f->advances[i]<=0||f->advances[i]>f->cell_width)return false;
  fallback|=f->codepoints[i]==0xfffd;
 }
 return fallback;
}
static bool item_equal(const ag_home_source_item *a,const ag_home_source_item *b){
 return !strcmp(a->id,b->id)&&!strcmp(a->name,b->name)&&a->kind==b->kind&&a->enabled==b->enabled&&
  a->signal_known==b->signal_known&&a->signal==b->signal&&a->active_known==b->active_known&&a->active==b->active;
}
bool ag_home_modal_content_equal(const ag_home_modal_content *a,const ag_home_modal_content *b){
 if(!content_valid(a)||!content_valid(b)||a->recovery!=b->recovery||a->notice!=b->notice||a->source_refresh_failed!=b->source_refresh_failed)return false;
 if(a->notice)return true;
 if(a->recovery)return a->recovery_feedback==b->recovery_feedback;
 const ag_home_source_view *x=&a->sources,*y=&b->sources;
 if(x->page!=y->page||x->pages!=y->pages||x->count!=y->count||x->pending!=y->pending||x->confirmation!=y->confirmation||x->feedback!=y->feedback)return false;
 for(unsigned i=0;i<x->count;i++)if(!item_equal(&x->cards[i].item,&y->cards[i].item))return false;
 return true;
}
static unsigned glyph(const ag_home_modal_font *f,uint32_t cp){
 unsigned lo=0,hi=f->count;
 while(lo<hi){unsigned m=lo+(hi-lo)/2;if(f->codepoints[m]<cp)lo=m+1;else hi=m;}
 if(lo<f->count&&f->codepoints[lo]==cp)return lo;
 for(unsigned i=0;i<f->count;i++)if(f->codepoints[i]==0xfffd)return i;
 return 0;
}
static uint32_t scalar(const unsigned char **p){
 uint32_t v=*(*p)++;unsigned n=0;
 if(v>=0xf0){n=3;v&=7;}else if(v>=0xe0){n=2;v&=15;}else if(v>=0xc0){n=1;v&=31;}
 while(n--)v=v<<6|(*(*p)++&63);return v;
}
static void text(unsigned char *out,const ag_home_modal_font *f,const char *s,int x,int y,int maxw,unsigned light){
 int start=x;const unsigned char *p=(const unsigned char *)s;
 while(*p){unsigned g=glyph(f,scalar(&p));int advance=(int)ceilf(f->advances[g]);
  if(x+advance>start+maxw)break;
  unsigned sx=g%f->columns*f->cell_width,sy=g/f->columns*f->cell_height;
  for(unsigned iy=0;iy<f->cell_height;iy++)for(unsigned ix=0;ix<f->cell_width;ix++){
   int dx=x+(int)ix,dy=y+(int)iy;if(dx<start||dx>=start+maxw||dx<0||dx>=W||dy<0||dy>=H)continue;
   unsigned a=f->alpha[(sy+iy)*f->width+sx+ix];unsigned char *pixel=out+((size_t)dy*W+dx)*3;
   for(unsigned c=0;c<3;c++)pixel[c]=(unsigned char)((pixel[c]*(255-a)+light*a+127)/255);
  }
  x+=advance;
 }
}
static void dim(unsigned char *out,int x,int y,int w,int h,unsigned amount){
 for(int iy=y;iy<y+h;iy++)for(int ix=x;ix<x+w;ix++)for(unsigned c=0;c<3;c++){
  unsigned char *p=out+((size_t)iy*W+ix)*3+c;*p=(unsigned char)((*p*(255-amount)+16*amount+127)/255);
 }
}
static const char *feedback(ag_home_source_feedback f){
 switch(f){case AG_HOME_SOURCE_FEEDBACK_DISABLED:return "This source is unavailable";
 case AG_HOME_SOURCE_FEEDBACK_REQUESTED:return "Request sent";
 case AG_HOME_SOURCE_FEEDBACK_FAILED:return "Could not send request. Try again explicitly.";
 case AG_HOME_SOURCE_FEEDBACK_UNCERTAIN:return "Result unknown. Check the TV before trying again.";
 case AG_HOME_SOURCE_FEEDBACK_REJECTED:return "Request refused. Refresh the source list.";
 case AG_HOME_SOURCE_FEEDBACK_BUSY:return "Another request is still finishing";
 default:return "BACK to close";}
}
bool ag_home_modal_paint(const ag_home_modal_content *c,const ag_home_modal_font *f,const ag_home_texture *bg,unsigned char *out,size_t bytes){
 if(!content_valid(c)||!ag_home_modal_font_valid(f)||!bg||bg->format!=AG_HOME_PIXEL_RGB8||!bg->rgba||!bg->width||!bg->height||bg->width>4096||bg->height>4096||bg->bytes!=(size_t)bg->width*bg->height*3||!out||bytes!=(size_t)W*H*3)return false;
 for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++){
  const unsigned char *p=bg->rgba+((size_t)(y*bg->height/H)*bg->width+x*bg->width/W)*3;
  for(unsigned k=0;k<3;k++)out[((size_t)y*W+x)*3+k]=(unsigned char)((p[k]*105+16*150)/255);
 }
 if(c->notice){
  const char *messages[]={"","Preferences not saved. Press BACK to retry saving.","Storage durability unconfirmed. Press BACK to retry saving.","Requested action is unavailable in this session.","Request failed. Choose the action again to retry.","Result unknown. Check the TV before trying again.","Another request is still finishing. Try again afterward."};
  text(out,f,messages[c->notice],72,630,1140,255);return true;
 }
 text(out,f,c->recovery?"Return to stock Home?":"Sources",72,64,1100,255);
 if(c->recovery||c->sources.confirmation){
  text(out,f,c->recovery?"Open the original VIDAA launcher?":"Watch TV Channels?",220,220,900,255);
  text(out,f,c->recovery?"Your ArcGlass preferences will be kept.":"Channels start only after choosing Watch.",220,268,900,210);
  dim(out,220,370,360,100,100);dim(out,620,370,360,100,100);
  text(out,f,"Cancel",250,400,300,255);text(out,f,c->recovery?"Open stock Home":"Watch",650,400,300,255);
 }else if(c->sources.empty)text(out,f,"No sources available. Refresh the list to try again.",72,250,1100,235);
 else for(unsigned i=0;i<c->sources.count;i++){
  const ag_home_source_card *card=&c->sources.cards[i];const ag_home_source_item *item=&card->item;
  int x=(int)card->x,y=(int)card->y;dim(out,x,y,360,156,110);
  text(out,f,item->name,x+24,y+30,312,item->enabled?255:160);
  const char *status=!item->enabled?"Unavailable":item->active_known&&item->active?"Current source":
   item->signal_known?(item->signal?"Signal detected":"No signal"):"";
  text(out,f,status,x+24,y+86,312,190);
 }
 char page[48];if(!c->recovery&&!c->sources.confirmation&&c->sources.pages){snprintf(page,sizeof(page),"%u / %u",c->sources.page+1,c->sources.pages);text(out,f,page,1080,70,120,205);}
 text(out,f,!c->recovery&&c->sources.pending?"Sending request...":!c->recovery&&c->source_refresh_failed&&c->sources.feedback==AG_HOME_SOURCE_FEEDBACK_NONE?"Could not refresh. Showing the previous source list.":feedback(c->recovery?c->recovery_feedback:c->sources.feedback),72,630,1140,220);
 return true;
}
static ag_home_quad crop(unsigned index,float x,float y,float w,float h,float scale,bool bright){
 return (ag_home_quad){.x=x-w*(scale-1)/2,.y=y-h*(scale-1)/2,.w=w*scale,.h=h*scale,.radius=18,
  .opacity=1,.color={bright?1:.82f,bright?1:.82f,bright?1:.82f,1},.texture_index=(int)index,.uv={x/W,y/H,w/W,h/H}};
}
bool ag_home_modal_quads(const ag_home_modal_content *c,bool watch,unsigned index,ag_home_quad *q,size_t cap,size_t *count){
 if(!q||!count||*count>cap||*count>AG_HOME_MAX_QUADS||index>=AG_HOME_MAX_TEXTURES||!content_valid(c))return false;
 ag_home_quad out[10];size_t n=0;
 if(c->notice){if(*count>=cap||*count>=AG_HOME_MAX_QUADS)return false;q[(*count)++]=crop(index,0,610,W,110,1,true);return true;}
 out[n++]=(ag_home_quad){.x=0,.y=0,.w=W,.h=H,.opacity=.72f,.color={.025f,.03f,.05f,1},.texture_index=-1};
 out[n++]=crop(index,0,0,W,150,1,true);out[n++]=crop(index,0,610,W,110,1,true);
 if(c->recovery||c->sources.confirmation){
  out[n++]=crop(index,180,190,920,130,1,true);
  out[n++]=crop(index,220,370,360,100,watch?1:1.04f,!watch);
  out[n++]=crop(index,620,370,360,100,watch?1.04f:1,watch);
 }else if(c->sources.empty)out[n++]=crop(index,0,180,W,160,1,true);
 else for(unsigned i=0;i<c->sources.count;i++){
  const ag_home_source_card *a=&c->sources.cards[i];out[n++]=crop(index,a->x,a->y,a->w,a->h,a->target_scale,a->selected);
 }
 if(n>cap-*count||n>AG_HOME_MAX_QUADS-*count)return false;
 memcpy(q+*count,out,n*sizeof(*q));*count+=n;return true;
}
