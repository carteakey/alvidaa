#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "source-fetch.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static uint64_t clock_ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
struct waiting {uint64_t deadline;ag_control_client_cancelled cancelled;void *user;int wake;};
static bool wait_socket(int fd,short events,struct waiting *w){
 for(;;){uint64_t now=clock_ms();if(now>=w->deadline||(w->cancelled&&w->cancelled(w->user)))return false;
  struct pollfd p[2]={{.fd=fd,.events=events},{.fd=w->wake,.events=POLLIN}};unsigned remaining=(unsigned)(w->deadline-now);
  int result=poll(p,w->wake>=0?2:1,(int)(remaining>25?25:remaining));
  if(result<0){if(errno==EINTR)continue;return false;}
  if(w->wake>=0&&p[1].revents)return false;
  if(p[0].revents&(events|POLLHUP))return true;if(p[0].revents&(POLLERR|POLLNVAL))return false;
 }
}
static bool decode_http(unsigned char *data,size_t size,uint64_t revision,ag_home_source_catalog *out){
 size_t header=0;for(size_t i=0;i+3<size&&i<2048;i++)if(!memcmp(data+i,"\r\n\r\n",4)){header=i+4;break;}
 if(!header||header>2048||size<header||memcmp(data,"HTTP/1.1 200 ",13))return false;
 size_t line=0;while(line+1<header&&memcmp(data+line,"\r\n",2))line++;if(line+1>=header)return false;line+=2;
 bool length_seen=false,type_seen=false;size_t length=0;
 while(line+2<header){
  size_t end=line;while(end+1<header&&memcmp(data+end,"\r\n",2))end++;if(end+1>=header||end==line||data[line]==' '||data[line]=='\t')return false;
  size_t colon=line;while(colon<end&&data[colon]!=':')colon++;if(colon==line||colon==end)return false;
  for(size_t i=line;i<end;i++)if(data[i]<32&&data[i]!='\t')return false;
  size_t start=colon+1;while(start<end&&(data[start]==' '||data[start]=='\t'))start++;size_t stop=end;while(stop>start&&(data[stop-1]==' '||data[stop-1]=='\t'))stop--;
  if(colon-line==14&&!strncasecmp((char *)data+line,"Content-Length",14)){
   if(length_seen||start==stop)return false;length_seen=true;
   for(size_t i=start;i<stop;i++){if(data[i]<'0'||data[i]>'9'||length>AG_HOME_SOURCE_WIRE_MAX/10)return false;length=length*10+data[i]-'0';if(length>AG_HOME_SOURCE_WIRE_MAX)return false;}
  }else if(colon-line==12&&!strncasecmp((char *)data+line,"Content-Type",12)){
   if(type_seen||stop-start!=24||strncasecmp((char *)data+start,"application/octet-stream",24))return false;type_seen=true;
  }else if(colon-line==17&&!strncasecmp((char *)data+line,"Transfer-Encoding",17))return false;
  line=end+2;
 }
 ag_home_source_catalog c;if(!length_seen||!type_seen||length!=size-header||!ag_home_source_catalog_decode(data+header,length,&c)||c.revision!=revision)return false;*out=c;return true;
}
bool ag_home_source_fetch(unsigned port,uint64_t revision,unsigned timeout,ag_control_client_cancelled cancelled,void *user,int wake,ag_home_source_catalog *out){
 if(!out||!revision||port<1024||port>65535||!timeout||timeout>2000||wake< -1)return false;
 uint64_t now=clock_ms();if(now>INT64_MAX-timeout||(cancelled&&cancelled(user)))return false;
 struct waiting w={.deadline=now+timeout,.cancelled=cancelled,.user=user,.wake=wake};
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return false;
 bool ok=false;int flags=fcntl(fd,F_GETFL);if(flags<0||fcntl(fd,F_SETFL,flags|O_NONBLOCK)||fcntl(fd,F_SETFD,FD_CLOEXEC))goto done;
#ifdef SO_NOSIGPIPE
 {int one=1;if(setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof(one)))goto done;}
#endif
 struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr={.s_addr=htonl(INADDR_LOOPBACK)}};
 if(connect(fd,(struct sockaddr *)&addr,sizeof(addr))){if(errno!=EINPROGRESS||!wait_socket(fd,POLLOUT,&w))goto done;int err=0;socklen_t n=sizeof(err);if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&n)||err)goto done;}
 char request[256];int length=snprintf(request,sizeof(request),"GET /api/native-sources?revision=%llu HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nConnection: close\r\nAccept: application/octet-stream\r\n\r\n",(unsigned long long)revision,port);
 if(length<=0||(size_t)length>=sizeof(request))goto done;
 for(size_t sent=0;sent<(size_t)length;){if(!wait_socket(fd,POLLOUT,&w))goto done;
  int sendflags=0;
#ifdef MSG_NOSIGNAL
  sendflags=MSG_NOSIGNAL;
#endif
  ssize_t n=send(fd,request+sent,(size_t)length-sent,sendflags);if(n<0){if(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK)continue;goto done;}if(!n)goto done;sent+=(size_t)n;
 }
 {unsigned char response[2048+AG_HOME_SOURCE_WIRE_MAX+1];size_t used=0;
  for(;;){if(used==sizeof(response)||!wait_socket(fd,POLLIN,&w))goto done;ssize_t n=recv(fd,response+used,sizeof(response)-used,0);
   if(n<0){if(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK)continue;goto done;}if(!n)break;used+=(size_t)n;
  }
  if(clock_ms()>=w.deadline||(cancelled&&cancelled(user)))goto done;
  ok=decode_http(response,used,revision,out);
 }
done:close(fd);return ok;
}
