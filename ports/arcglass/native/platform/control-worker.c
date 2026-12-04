#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "control-worker.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct ag_control_worker {
    ag_control_client_config config;
    pthread_t thread;
    pthread_mutex_t mutex;
    int wake[2];
    _Atomic bool stop, cancelled, exited;
    uint64_t last_token;
    bool busy, ready, joined;
    ag_control_request request;
    ag_control_client_result result;
};

static bool notify(ag_control_worker *worker, bool retry_interrupt) {
    const unsigned char byte=1;
    ssize_t sent;
    do { sent=write(worker->wake[1],&byte,1); }
    while(sent<0 && errno==EINTR && retry_interrupt);
    /* The read end stays owned/open until join, including after thread exit. */
    return sent==1 || (sent<0 && (errno==EAGAIN || errno==EWOULDBLOCK));
}
static bool cancelled(void *user) {
    ag_control_worker *worker=user;
    return atomic_load_explicit(&worker->stop,memory_order_acquire) ||
        atomic_load_explicit(&worker->cancelled,memory_order_acquire);
}
static ag_control_client_result failed_result(const ag_control_request *request,
    bool fully_sent) {
    ag_control_client_result result={.outcome=AG_CONTROL_CLIENT_IO_ERROR,
        .request_fully_sent=fully_sent,.response={.request=*request,
        .status=fully_sent?AG_CONTROL_UNCERTAIN:AG_CONTROL_UNAVAILABLE,
        .reason=AG_CONTROL_REASON_TRANSPORT}};
    return result;
}
static void *run(void *user) {
    ag_control_worker *worker=user;
    for (;;) {
        if (pthread_mutex_lock(&worker->mutex)) break;
        bool has_work=worker->busy&&!worker->ready;
        bool stopping=atomic_load_explicit(&worker->stop,memory_order_acquire);
        ag_control_request request=worker->request;
        if (pthread_mutex_unlock(&worker->mutex)) break;
        if (has_work) {
            ag_control_client_result result=failed_result(&request,false);
            bool accepted=ag_control_client_exchange(&worker->config,&request,
                cancelled,worker,worker->wake[0],&result);
            if (!accepted) result=failed_result(&request,false);
            else if (!ag_control_response_matches(&result.response,&request) ||
                result.outcome<AG_CONTROL_CLIENT_REPLIED || result.outcome>AG_CONTROL_CLIENT_UNSUPPORTED)
                result=failed_result(&request,result.request_fully_sent);
            if (pthread_mutex_lock(&worker->mutex)) break;
            worker->result=result;worker->ready=true;
            if (pthread_mutex_unlock(&worker->mutex)) break;
            continue;
        }
        if (stopping) break;
        struct pollfd wake={.fd=worker->wake[0],.events=POLLIN};
        int polled=poll(&wake,1,-1);
        if (polled<0) { if(errno==EINTR)continue; break; }
        if (wake.revents&(POLLERR|POLLHUP|POLLNVAL)) break;
        if (wake.revents&POLLIN) {
            unsigned char bytes[64];
            ssize_t count=read(worker->wake[0],bytes,sizeof(bytes));
            if(count<0 && errno!=EINTR && errno!=EAGAIN && errno!=EWOULDBLOCK)break;
        }
    }
    atomic_store_explicit(&worker->exited,true,memory_order_release);
    return NULL;
}
static bool make_pipe(int fds[2]) {
#if defined(__linux__)
    return pipe2(fds,O_CLOEXEC|O_NONBLOCK)==0;
#else
    if (pipe(fds)) return false;
    for(unsigned i=0;i<2;i++) {
        int flags=fcntl(fds[i],F_GETFL);
        if(flags<0 || fcntl(fds[i],F_SETFL,flags|O_NONBLOCK)<0 ||
            fcntl(fds[i],F_SETFD,FD_CLOEXEC)<0) {
            close(fds[0]);close(fds[1]);return false;
        }
    }
    return true;
#endif
}
ag_control_worker *ag_control_worker_create(const ag_control_client_config *config) {
    if (!ag_control_client_config_valid(config)) return NULL;
    ag_control_worker *worker=calloc(1,sizeof(*worker));
    if (!worker) return NULL;
    worker->config=*config;worker->wake[0]=worker->wake[1]=-1;
    atomic_init(&worker->stop,false);atomic_init(&worker->cancelled,false);atomic_init(&worker->exited,false);
    if (!atomic_is_lock_free(&worker->stop) || !atomic_is_lock_free(&worker->cancelled) ||
        !atomic_is_lock_free(&worker->exited) || !make_pipe(worker->wake)) {
        free(worker);return NULL;
    }
    if (pthread_mutex_init(&worker->mutex,NULL)) {
        close(worker->wake[0]);close(worker->wake[1]);free(worker);return NULL;
    }
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes)) {
        pthread_mutex_destroy(&worker->mutex);close(worker->wake[0]);close(worker->wake[1]);free(worker);return NULL;
    }
    int configured=pthread_attr_setstacksize(&attributes,AG_CONTROL_WORKER_STACK_BYTES);
    size_t stack_bytes=0;
    if (!configured && (pthread_attr_getstacksize(&attributes,&stack_bytes) ||
        stack_bytes!=AG_CONTROL_WORKER_STACK_BYTES)) configured=EINVAL;
    int created=configured?configured:pthread_create(&worker->thread,&attributes,run,worker);
    (void)pthread_attr_destroy(&attributes);
    if (created) {
        pthread_mutex_destroy(&worker->mutex);close(worker->wake[0]);close(worker->wake[1]);free(worker);return NULL;
    }
    return worker;
}
bool ag_control_worker_submit(ag_control_worker *worker, const ag_control_request *request) {
    if (!worker || !ag_control_request_valid(request) ||
        atomic_load_explicit(&worker->stop,memory_order_acquire) ||
        atomic_load_explicit(&worker->exited,memory_order_acquire) ||
        pthread_mutex_trylock(&worker->mutex)) return false;
    bool submitted=false;
    if (!worker->busy && request->token>worker->last_token &&
        !atomic_load_explicit(&worker->stop,memory_order_acquire)) {
        worker->request=*request;worker->busy=true;worker->ready=false;
        atomic_store_explicit(&worker->cancelled,false,memory_order_release);
        if (notify(worker,false)) {worker->last_token=request->token;submitted=true;}
        else {worker->busy=false;memset(&worker->request,0,sizeof(worker->request));}
    }
    (void)pthread_mutex_unlock(&worker->mutex);
    return submitted;
}
bool ag_control_worker_take_result(ag_control_worker *worker, ag_control_client_result *out) {
    if (!worker || !out || pthread_mutex_trylock(&worker->mutex)) return false;
    bool taken=worker->busy&&worker->ready;
    if (taken) {
        *out=worker->result;worker->busy=worker->ready=false;
        memset(&worker->request,0,sizeof(worker->request));
        memset(&worker->result,0,sizeof(worker->result));
    }
    (void)pthread_mutex_unlock(&worker->mutex);
    return taken;
}
bool ag_control_worker_cancel(ag_control_worker *worker, uint64_t token) {
    if (!worker || !token || pthread_mutex_trylock(&worker->mutex)) return false;
    bool accepted=worker->busy&&!worker->ready&&worker->request.token==token;
    if (accepted) {
        atomic_store_explicit(&worker->cancelled,true,memory_order_release);
        accepted=notify(worker,false);
    }
    (void)pthread_mutex_unlock(&worker->mutex);
    return accepted;
}
bool ag_control_worker_request_stop(ag_control_worker *worker) {
    if (!worker) return false;
    atomic_store_explicit(&worker->stop,true,memory_order_release);
    return notify(worker,false);
}
bool ag_control_worker_is_exited(const ag_control_worker *worker) {
    return worker && atomic_load_explicit(&worker->exited,memory_order_acquire);
}
bool ag_control_worker_destroy(ag_control_worker *worker) {
    if (!worker) return false;
    atomic_store_explicit(&worker->stop,true,memory_order_release);
    (void)notify(worker,true);
    if (!worker->joined) {
        if (pthread_join(worker->thread,NULL)) return false;
        worker->joined=true;
    }
    if (pthread_mutex_destroy(&worker->mutex)) return false;
    close(worker->wake[0]);close(worker->wake[1]);free(worker);return true;
}
