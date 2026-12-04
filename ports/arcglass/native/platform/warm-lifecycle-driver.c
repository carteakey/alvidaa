#include "warm-lifecycle-driver.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum { CAPACITY=8, ADMISSION=1, RUNNING, STATUS };
typedef struct {
    unsigned kind;
    union {ag_csp_owned_admission admission;ag_csp_owned_running running;ag_csp_owned_status status;} value;
} event;
struct ag_warm_driver {
    ag_warm_controller controller;
    ag_csp_register_name own; /* Immutable callback validation identity. */
    uint64_t epoch,last_ms,deadline_ms;
    ag_warm_driver_send sender;void *context;
    pthread_mutex_t mutex;
    event events[CAPACITY];unsigned head,count;
    atomic_uint fault;
    int closed,pumping;
};
static int terminal(ag_warm_phase phase){
    return phase==AG_WARM_EARLY_UNKNOWN||phase==AG_WARM_PRIORITY_RELEASE_UNKNOWN||
        phase==AG_WARM_EXIT_REQUIRED||phase==AG_WARM_EXIT_REQUIRED_UNREGISTER_UNCONFIRMED;
}
static ag_warm_driver *create(const void *own,size_t length,uint64_t epoch,
    uint64_t start,uint32_t duration,ag_warm_driver_send sender,void *context,int prearmed){
    ag_warm_controller controller;
    if(!sender||!duration||duration>120000||start>UINT64_MAX-duration||
       !(prearmed?ag_warm_init_prearmed(&controller,own,length,epoch):ag_warm_init(&controller,own,length,epoch)))return NULL;
    ag_warm_driver *d=calloc(1,sizeof(*d));if(!d)return NULL;
    if(pthread_mutex_init(&d->mutex,NULL)){free(d);return NULL;}
    d->controller=controller;d->own=controller.application;d->epoch=epoch;
    d->last_ms=start;d->deadline_ms=start+duration;d->sender=sender;d->context=context;
    atomic_init(&d->fault,0);return d;
}
ag_warm_driver *ag_warm_driver_create(const void *own,size_t length,uint64_t epoch,
    uint64_t start,uint32_t duration,ag_warm_driver_send sender,void *context){return create(own,length,epoch,start,duration,sender,context,0);}
ag_warm_driver *ag_warm_driver_create_prearmed(const void *own,size_t length,uint64_t epoch,
    uint64_t start,uint32_t duration,ag_warm_driver_send sender,void *context){return create(own,length,epoch,start,duration,sender,context,1);}
void ag_warm_driver_destroy(ag_warm_driver *d){
    if(!d||d->pumping)return;
    /* Detachment/join belongs to the independent provider, not this mailbox. */
    pthread_mutex_destroy(&d->mutex);free(d);
}
static void fail(ag_warm_driver *d,ag_warm_failure why){
    if(!terminal(d->controller.phase))(void)ag_warm_fail(&d->controller,d->epoch,why);
}
static int enqueue(ag_warm_driver *d,const event *e){
    if(pthread_mutex_lock(&d->mutex)){atomic_store(&d->fault,AG_WARM_FAILURE_SUPERVISOR);return 0;}
    int accepted=0;
    if(!d->closed&&!atomic_load(&d->fault)){
        if(d->count==CAPACITY)atomic_store(&d->fault,AG_WARM_FAILURE_UNEXPECTED_EVENT);
        else{d->events[(d->head+d->count)%CAPACITY]=*e;d->count++;accepted=1;}
    }
    pthread_mutex_unlock(&d->mutex);return accepted;
}
int ag_warm_driver_admission(ag_warm_driver *d,uint64_t epoch,const ag_csp_admission_view *v){
    event e={.kind=ADMISSION};
    if(!d||epoch!=d->epoch||ag_csp_admission_copy(&e.value.admission,&d->own,v)!=AG_CSP_ADMISSION_ACCEPTED)return 0;
    return enqueue(d,&e);
}
int ag_warm_driver_running(ag_warm_driver *d,uint64_t epoch,const ag_csp_running_view *v){
    event e={.kind=RUNNING};
    if(!d||epoch!=d->epoch||!ag_csp_running_copy(&e.value.running,&d->own,v))return 0;
    return enqueue(d,&e);
}
int ag_warm_driver_status(ag_warm_driver *d,uint64_t epoch,const ag_csp_status_reply_view *v){
    event e={.kind=STATUS};
    if(!d||epoch!=d->epoch||!ag_csp_status_reply_copy(&e.value.status,&d->own,v))return 0;
    return enqueue(d,&e);
}
void ag_warm_driver_disconnected(ag_warm_driver *d){if(d)atomic_store(&d->fault,AG_WARM_FAILURE_DISCONNECT);}
static int pop(ag_warm_driver *d,event *out){
    if(pthread_mutex_lock(&d->mutex)){atomic_store(&d->fault,AG_WARM_FAILURE_SUPERVISOR);return 0;}
    int ready=d->count!=0;
    if(ready){*out=d->events[d->head];d->head=(d->head+1)%CAPACITY;d->count--;}
    pthread_mutex_unlock(&d->mutex);return ready;
}
static int queue_empty(ag_warm_driver *d){
    if(pthread_mutex_lock(&d->mutex)){atomic_store(&d->fault,AG_WARM_FAILURE_SUPERVISOR);return 0;}
    int empty=d->count==0&&!d->closed;
    pthread_mutex_unlock(&d->mutex);return empty;
}
static void drain(ag_warm_driver *d){
    for(unsigned i=0;i<CAPACITY&&!terminal(d->controller.phase);i++){
        unsigned fault=atomic_load(&d->fault);if(fault){fail(d,(ag_warm_failure)fault);break;}
        event e;if(!pop(d,&e))break;int accepted=0;
        if(e.kind==ADMISSION){
            ag_csp_owned_admission *a=&e.value.admission;
            ag_csp_admission_view v={a->metadata,a->transport_words,AG_CSP_TRANSPORT_WORDS,
                {a->source.bytes,a->source.length},{a->application.bytes,a->application.length},{a->event.bytes,a->event.length}};
            accepted=ag_warm_on_admission(&d->controller,d->epoch,&v);
        }else if(e.kind==RUNNING){
            ag_csp_owned_running *r=&e.value.running;
            ag_csp_running_view v={r->metadata,r->transport_words,AG_CSP_TRANSPORT_WORDS,
                {r->application.bytes,r->application.length},{r->argument.bytes,r->argument.length}};
            accepted=ag_warm_on_running(&d->controller,d->epoch,&v);
        }else if(e.kind==STATUS){
            ag_csp_owned_status *s=&e.value.status;
            ag_csp_status_reply_view v={s->metadata,s->transport_words,AG_CSP_TRANSPORT_WORDS,
                {s->application.bytes,s->application.length},{s->application.bytes,s->application.length},{s->status_text,s->status_length}};
            accepted=ag_warm_on_status(&d->controller,d->epoch,&v);
        }
        if(!accepted)fail(d,AG_WARM_FAILURE_UNEXPECTED_EVENT);
    }
}
int ag_warm_driver_pump(ag_warm_driver *d,uint64_t now){
    if(!d||d->pumping)return 0;
    d->pumping=1;
    if(now<d->last_ms)fail(d,AG_WARM_FAILURE_SUPERVISOR);
    else if(now>=d->deadline_ms)fail(d,AG_WARM_FAILURE_TIMEOUT);
    d->last_ms=now;
    drain(d);
    if(!terminal(d->controller.phase)){
        unsigned fault=atomic_load(&d->fault);
        if(fault)fail(d,(ag_warm_failure)fault);
        else if(queue_empty(d)){
            ag_warm_action action;
            if(ag_warm_next_action(&d->controller,d->epoch,&action)){
                int sent=d->sender(d->context,&action);
                if(!ag_warm_send_completed(&d->controller,d->epoch,action.ticket,sent==1))fail(d,AG_WARM_FAILURE_SEND);
                drain(d);
            }
        }
    }
    if(terminal(d->controller.phase)){
        pthread_mutex_lock(&d->mutex);d->closed=1;d->count=0;pthread_mutex_unlock(&d->mutex);
    }
    d->pumping=0;return 1;
}
int ag_warm_driver_home(ag_warm_driver *d){return d&&!d->pumping&&ag_warm_begin_home(&d->controller,d->epoch);}
int ag_warm_driver_stop(ag_warm_driver *d){return d&&ag_warm_stop(&d->controller,d->epoch);}
ag_warm_phase ag_warm_driver_phase(const ag_warm_driver *d){return d?d->controller.phase:0;}
ag_warm_failure ag_warm_driver_failure(const ag_warm_driver *d){return d?d->controller.failure:AG_WARM_FAILURE_SUPERVISOR;}
