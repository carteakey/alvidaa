#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#include "control-client.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <sys/ucred.h>
#endif

static size_t directory_length(const char *directory) {
    size_t n=0;
    while(n<AG_CONTROL_DIRECTORY_BYTES && directory[n])n++;
    return n;
}
bool ag_control_client_config_valid(const ag_control_client_config *c) {
    if(!c || !c->peer_pid || c->peer_pid>INT32_MAX || c->peer_uid==UINT32_MAX ||
        !c->timeout_ms || c->timeout_ms>AG_CONTROL_CLIENT_MAX_TIMEOUT_MS)return false;
    size_t n=directory_length(c->directory);
    struct sockaddr_un address;
    if(n<2 || n==AG_CONTROL_DIRECTORY_BYTES || n+sizeof("/control.sock")>sizeof(address.sun_path) ||
        c->directory[0]!='/' || c->directory[n-1]=='/')return false;
    for(size_t start=1,i=1;i<=n;i++) {
        unsigned char ch=(unsigned char)c->directory[i];
        if(i<n && (ch<32 || ch==127))return false;
        if(i==n || ch=='/') {
            size_t length=i-start;
            if(!length || (length==1&&c->directory[start]=='.') ||
                (length==2&&c->directory[start]=='.'&&c->directory[start+1]=='.'))return false;
            start=i+1;
        }
    }
    return true;
}
static bool same_file(const struct stat *a,const struct stat *b) {
    return a->st_dev==b->st_dev && a->st_ino==b->st_ino;
}
static bool private_directory(const struct stat *st,uint32_t uid) {
    return S_ISDIR(st->st_mode) && (uint64_t)st->st_uid==uid && (st->st_mode&07777)==0700;
}
static bool private_socket(const struct stat *st,uint32_t uid) {
    return S_ISSOCK(st->st_mode) && (uint64_t)st->st_uid==uid && (st->st_mode&07777)==0600;
}
static int open_directory(const char *path,uint32_t owner) {
    int fd=open("/",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if(fd<0)return -1;
    const char *part=path+1;
    while(*part) {
        const char *end=strchr(part,'/');size_t length=end?(size_t)(end-part):strlen(part);
        char name[AG_CONTROL_DIRECTORY_BYTES];memcpy(name,part,length);name[length]=0;
        int next=openat(fd,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
        close(fd);if(next<0)return -1;
        struct stat st;
        if(fstat(next,&st) || (st.st_uid!=0 && (uint64_t)st.st_uid!=owner) ||
            ((st.st_mode&0022) && !(st.st_mode&S_ISVTX))) {
            close(next);return -1;
        }
        fd=next;
        if(!end)break;
        part=end+1;
    }
    return fd;
}
static bool endpoint_current(int directory,const ag_control_client_config *c,
    const struct stat *original_directory,const struct stat *original_socket) {
    struct stat parent,entry,path;
    if(fstat(directory,&parent) || !private_directory(&parent,c->peer_uid) ||
        !same_file(&parent,original_directory) ||
        fstatat(directory,"control.sock",&entry,AT_SYMLINK_NOFOLLOW) ||
        !private_socket(&entry,c->peer_uid) || !same_file(&entry,original_socket))return false;
    int resolved=open_directory(c->directory,c->peer_uid);
    if(resolved<0)return false;
    bool valid=!fstat(resolved,&path) && private_directory(&path,c->peer_uid) && same_file(&path,original_directory);
    close(resolved);return valid;
}
static bool peer_matches(int fd,const ag_control_client_config *c) {
#ifdef __linux__
    struct credentials { int32_t pid; uint32_t uid,gid; } credentials;
    socklen_t size=sizeof(credentials);
    return !getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&credentials,&size) && size==sizeof(credentials) &&
        credentials.pid>0 && (uint32_t)credentials.pid==c->peer_pid && credentials.uid==c->peer_uid;
#elif defined(__APPLE__)
    uid_t uid;gid_t gid;pid_t pid=0;socklen_t size=sizeof(pid);
    return !getpeereid(fd,&uid,&gid) && (uint64_t)uid==c->peer_uid &&
        !getsockopt(fd,SOL_LOCAL,LOCAL_PEERPID,&pid,&size) && size==sizeof(pid) &&
        pid>0 && (uint64_t)pid==c->peer_pid;
#else
    (void)fd;(void)c;return false;
#endif
}
static bool clock_ms(uint64_t *out) {
    struct timespec now;
    if(clock_gettime(CLOCK_MONOTONIC,&now) || now.tv_sec<0 || now.tv_nsec<0 ||
        now.tv_nsec>=1000000000L ||
        (uint64_t)now.tv_sec>(UINT64_MAX-AG_CONTROL_CLIENT_MAX_TIMEOUT_MS-999)/1000)return false;
    *out=(uint64_t)now.tv_sec*1000+(uint64_t)now.tv_nsec/1000000;return true;
}
static bool cancelled(ag_control_client_cancelled cancel,void *user) {
    return cancel && cancel(user);
}
static bool wait_socket(int fd,short events,uint64_t deadline,ag_control_client_cancelled cancel,
    void *user,int wake_fd,ag_control_client_outcome *outcome) {
    for(;;) {
        if(cancelled(cancel,user)){*outcome=AG_CONTROL_CLIENT_CANCELLED;return false;}
        uint64_t now;
        if(!clock_ms(&now)){*outcome=AG_CONTROL_CLIENT_UNSUPPORTED;return false;}
        if(now>=deadline){*outcome=AG_CONTROL_CLIENT_TIMED_OUT;return false;}
        struct pollfd descriptors[2]={{.fd=fd,.events=events},{.fd=wake_fd,.events=POLLIN}};
        int ready=poll(descriptors,wake_fd>=0?2:1,(int)(deadline-now));
        if(ready<0) {
            if(errno==EINTR)continue;
            *outcome=AG_CONTROL_CLIENT_IO_ERROR;return false;
        }
        if(!ready)continue;
        if(wake_fd>=0 && descriptors[1].revents) {
            if(descriptors[1].revents&(POLLERR|POLLNVAL|POLLHUP)) {
                *outcome=AG_CONTROL_CLIENT_IO_ERROR;return false;
            }
            unsigned char discard[64];ssize_t n=read(wake_fd,discard,sizeof(discard));
            if(!n || (n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR)) {
                *outcome=AG_CONTROL_CLIENT_IO_ERROR;return false;
            }
            if(cancelled(cancel,user)){*outcome=AG_CONTROL_CLIENT_CANCELLED;return false;}
        }
        if(descriptors[0].revents&POLLNVAL){*outcome=AG_CONTROL_CLIENT_IO_ERROR;return false;}
        if(descriptors[0].revents&(events|POLLHUP|POLLERR))return true;
    }
}
bool ag_control_client_exchange(const ag_control_client_config *c,const ag_control_request *request,
    ag_control_client_cancelled cancel,void *user,int wake_fd,ag_control_client_result *out) {
    if(!out || !ag_control_client_config_valid(c) || !ag_control_request_valid(request) || wake_fd< -1)return false;
    if(wake_fd>=0) {
        int flags=fcntl(wake_fd,F_GETFL);
        if(flags<0 || !(flags&O_NONBLOCK))return false;
    }
    ag_control_client_result result={.outcome=AG_CONTROL_CLIENT_UNAVAILABLE,
        .response={.request=*request,.status=AG_CONTROL_UNAVAILABLE,.reason=AG_CONTROL_REASON_TRANSPORT}};
    int directory=-1,fd=-1;uint64_t start=0;
    if(cancelled(cancel,user)){result.outcome=AG_CONTROL_CLIENT_CANCELLED;goto finished;}
    if(!clock_ms(&start)){result.outcome=AG_CONTROL_CLIENT_UNSUPPORTED;goto finished;}
    uint64_t deadline=start+c->timeout_ms;
    directory=open_directory(c->directory,c->peer_uid);
    if(directory<0)goto finished;
    struct stat parent,entry;
    if(fstat(directory,&parent) || !private_directory(&parent,c->peer_uid) ||
        fstatat(directory,"control.sock",&entry,AT_SYMLINK_NOFOLLOW) || !private_socket(&entry,c->peer_uid)) {
        result.outcome=AG_CONTROL_CLIENT_PEER_REJECTED;goto finished;
    }
    struct sockaddr_un address={.sun_family=AF_UNIX};
    int length=snprintf(address.sun_path,sizeof(address.sun_path),"%s/control.sock",c->directory);
    if(length<0 || (size_t)length>=sizeof(address.sun_path))goto finished;
#ifdef __linux__
    fd=socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
#else
    fd=socket(AF_UNIX,SOCK_STREAM,0);
#endif
    if(fd<0)goto finished;
    if(fcntl(fd,F_SETFD,FD_CLOEXEC)<0 || fcntl(fd,F_SETFL,O_NONBLOCK)<0)goto io_error;
#ifdef __APPLE__
    int one=1;
    if(setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof(one)))goto io_error;
#endif
    if(cancelled(cancel,user)){result.outcome=AG_CONTROL_CLIENT_CANCELLED;goto finished;}
    if(connect(fd,(struct sockaddr *)&address,(socklen_t)(offsetof(struct sockaddr_un,sun_path)+(size_t)length+1))) {
        if(errno!=EINPROGRESS && errno!=EALREADY && errno!=EINTR)goto finished;
        if(!wait_socket(fd,POLLOUT,deadline,cancel,user,wake_fd,&result.outcome))goto finished;
        int error=0;socklen_t size=sizeof(error);
        if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&size) || error)goto finished;
    }
    if(!peer_matches(fd,c) || !endpoint_current(directory,c,&parent,&entry)) {
        result.outcome=AG_CONTROL_CLIENT_PEER_REJECTED;goto finished;
    }
    unsigned char frame[AG_CONTROL_FRAME_BYTES];
    if(!ag_control_request_encode(request,frame,sizeof(frame)))goto io_error;
    size_t sent=0;
    while(sent<sizeof(frame)) {
        if(!wait_socket(fd,POLLOUT,deadline,cancel,user,wake_fd,&result.outcome))goto finished;
#ifdef __linux__
        ssize_t n=send(fd,frame+sent,sizeof(frame)-sent,MSG_NOSIGNAL);
#else
        ssize_t n=send(fd,frame+sent,sizeof(frame)-sent,0);
#endif
        if(n<0 && (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK))continue;
        if(n<=0)goto io_error;
        sent+=(size_t)n;
        if(sent==sizeof(frame))result.request_fully_sent=true;
    }
    /* Even close without this shutdown could deliver EOF and dispatch now. */
    if(shutdown(fd,SHUT_WR))goto io_error;
    size_t received=0;
    while(received<sizeof(frame)) {
        if(!wait_socket(fd,POLLIN,deadline,cancel,user,wake_fd,&result.outcome))goto finished;
        ssize_t n=recv(fd,frame+received,sizeof(frame)-received,0);
        if(n<0 && (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK))continue;
        if(n<0)goto io_error;
        if(!n){result.outcome=AG_CONTROL_CLIENT_BAD_REPLY;goto finished;}
        received+=(size_t)n;
    }
    for(;;) {
        if(!wait_socket(fd,POLLIN,deadline,cancel,user,wake_fd,&result.outcome))goto finished;
        unsigned char extra;ssize_t n=recv(fd,&extra,1,0);
        if(n<0 && (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK))continue;
        if(n<0)goto io_error;
        if(n){result.outcome=AG_CONTROL_CLIENT_BAD_REPLY;goto finished;}
        break;
    }
    ag_control_response response;
    if(!ag_control_response_decode(frame,sizeof(frame),&response) || !ag_control_response_matches(&response,request)) {
        result.outcome=AG_CONTROL_CLIENT_BAD_REPLY;goto finished;
    }
    result.response=response;result.outcome=AG_CONTROL_CLIENT_REPLIED;goto finished;
io_error:
    result.outcome=AG_CONTROL_CLIENT_IO_ERROR;
finished:
    if(fd>=0)close(fd);
    if(directory>=0)close(directory);
    if(result.outcome!=AG_CONTROL_CLIENT_REPLIED && result.request_fully_sent) {
        result.response.status=AG_CONTROL_UNCERTAIN;
        result.response.reason=result.outcome==AG_CONTROL_CLIENT_TIMED_OUT?
            AG_CONTROL_REASON_DEADLINE:AG_CONTROL_REASON_TRANSPORT;
    }
    *out=result;return true;
}
