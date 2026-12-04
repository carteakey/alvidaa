#include "web-preview-clock.h"
#include <limits.h>
#include <stddef.h>
#define MARKER UINT64_C(0x414757434c4f434b)
static bool valid(const ag_web_preview_clock *c,uint64_t now){
 return c&&c->marker==MARKER&&now<=INT64_MAX&&now>=c->last_ms&&c->deadline_ms&&
  c->deadline_ms<=INT64_MAX&&c->animate_until_ms<=c->deadline_ms;
}
bool ag_web_preview_clock_init(ag_web_preview_clock *c,uint64_t now,unsigned lifetime){
 if(!c||!lifetime||lifetime>45000||now>(uint64_t)INT64_MAX-lifetime)return false;
 *c=(ag_web_preview_clock){MARKER,now,now+lifetime,now+(lifetime<150?lifetime:150)};return true;
}
bool ag_web_preview_clock_changed(ag_web_preview_clock *c,uint64_t now){
 if(!valid(c,now)||now>=c->deadline_ms)return false;
 uint64_t remaining=c->deadline_ms-now;c->animate_until_ms=now+(remaining<150?remaining:150);c->last_ms=now;return true;
}
bool ag_web_preview_clock_plan(ag_web_preview_clock *c,uint64_t now,ag_web_preview_plan *out){
 if(!out||!valid(c,now))return false;
 ag_web_preview_plan plan={.expired=now>=c->deadline_ms};
 if(!plan.expired){plan.draw=now<=c->animate_until_ms;if(!plan.draw){uint64_t remaining=c->deadline_ms-now;plan.wait_ms=(unsigned)(remaining<20?remaining:20);}}
 c->last_ms=now;*out=plan;return true;
}
