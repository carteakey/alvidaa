// SPDX-License-Identifier: MIT
#pragma once
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <dlfcn.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace alvidaa {
// Only a private IPv4 literal and explicit port are accepted. No DNS or redirects.
inline bool weatherAddress(const std::string& endpoint, sockaddr_in& address) {
    const auto colon=endpoint.find(':');
    if(colon==std::string::npos||colon==0||endpoint.size()>21)return false;
    const std::string port=endpoint.substr(colon+1);
    if(port.empty()||port.size()>5||port.find_first_not_of("0123456789")!=std::string::npos)return false;
    const int p=std::stoi(port);
    address={};address.sin_family=AF_INET;address.sin_port=htons(p);
    if(p<1||p>65535||inet_pton(AF_INET,endpoint.substr(0,colon).c_str(),&address.sin_addr)!=1)return false;
    const uint32_t ip=ntohl(address.sin_addr.s_addr);
    return (ip>>24)==10||(ip>>20)==0xac1||(ip>>16)==0xc0a8||(ip>>24)==127;
}
inline std::string fetchWeather(const std::string& endpoint) {
    sockaddr_in address;
    if(!weatherAddress(endpoint,address))return {};
    const int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(fd<0)return {};
    struct Close {int fd;~Close(){close(fd);}} closeSocket{fd};
    using Clock=std::chrono::steady_clock;
    const auto deadline=Clock::now()+std::chrono::seconds(4);
    auto wait=[&](short events){
        const auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count();
        if(remaining<=0)return false;
        pollfd p={fd,events,0};
        return poll(&p,1,int(remaining))>0&&(p.revents&(events|POLLHUP));
    };
    if(connect(fd,reinterpret_cast<sockaddr*>(&address),sizeof address)<0){
        if(errno!=EINPROGRESS||!wait(POLLOUT))return {};
        int error=0;socklen_t size=sizeof error;
        if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&size)||error)return {};
    }
    const std::string request="GET /api/weather HTTP/1.0\r\nHost: "+endpoint+"\r\nConnection: close\r\n\r\n";
    size_t sent=0;
    while(sent<request.size()&&wait(POLLOUT)){
        const ssize_t n=send(fd,request.data()+sent,request.size()-sent,MSG_NOSIGNAL);
        if(n>0)sent+=size_t(n);else if(n==0|| (errno!=EAGAIN&&errno!=EINTR))return {};
    }
    if(sent!=request.size())return {};
    std::string reply;char buffer[2048];
    while(wait(POLLIN)){
        const ssize_t n=recv(fd,buffer,sizeof buffer,0);
        if(n==0){
            const size_t split=reply.find("\r\n\r\n");
            if(split==std::string::npos||(reply.compare(0,13,"HTTP/1.0 200 ")&&reply.compare(0,13,"HTTP/1.1 200 ")))return {};
            return reply.substr(split+4);
        }
        if(n<0){if(errno==EAGAIN||errno==EINTR)continue;return {};}
        reply.append(buffer,size_t(n));if(reply.size()>16384)return {};
    }
    return {};
}
// libcurl's stable public option ABI. Load it dynamically because the TV SDK
// does not ship curl headers, and older models may have no libcurl.
inline std::string weatherHttps(const std::string& url,const std::string& caFile) {
    struct Curl {
        void* library=dlopen("libcurl.so.4",RTLD_NOW|RTLD_LOCAL);
        using Init=void*(*)();
        using Setopt=int(*)(void*,int,...);
        using Perform=int(*)(void*);
        using Cleanup=void(*)(void*);
        Init init=library?reinterpret_cast<Init>(dlsym(library,"curl_easy_init")):nullptr;
        Setopt set=library?reinterpret_cast<Setopt>(dlsym(library,"curl_easy_setopt")):nullptr;
        Perform perform=library?reinterpret_cast<Perform>(dlsym(library,"curl_easy_perform")):nullptr;
        Cleanup cleanup=library?reinterpret_cast<Cleanup>(dlsym(library,"curl_easy_cleanup")):nullptr;
        // Keep the library loaded after use: libcurl and its TLS backend can
        // maintain process-wide state shared by the vendor UI libraries.
    };
    static const Curl curl;
    if(!curl.init||!curl.set||!curl.perform||!curl.cleanup)return {};
    enum Option { WriteData=10001,Url=10002,Proxy=10004,WriteFunction=20011,
        UserAgent=10018,FailOnError=45,FollowLocation=52,VerifyPeer=64,
        CaInfo=10065,VerifyHost=81,NoSignal=99,TimeoutMs=155,ConnectTimeoutMs=156 };
    void* handle=curl.init();
    if(!handle)return {};
    struct Cleanup {const Curl& curl;void* handle;~Cleanup(){curl.cleanup(handle);}} cleanup{curl,handle};
    std::string response;
    const auto writeBody=+[](char* data,size_t size,size_t count,void* context)->size_t{
        auto& body=*static_cast<std::string*>(context);
        if(size&&count>65536/size)return 0;
        const size_t bytes=size*count;
        if(bytes>65536-body.size())return 0;
        body.append(data,bytes);
        return bytes;
    };
    if(curl.set(handle,Url,url.c_str())||curl.set(handle,Proxy,"")||
       curl.set(handle,UserAgent,"alvidaa-weather/1.0")||
       curl.set(handle,WriteData,&response)||curl.set(handle,WriteFunction,writeBody)||
       curl.set(handle,FailOnError,1L)||curl.set(handle,FollowLocation,0L)||
       curl.set(handle,VerifyPeer,1L)||curl.set(handle,VerifyHost,2L)||
       curl.set(handle,CaInfo,caFile.c_str())||curl.set(handle,NoSignal,1L)||
       curl.set(handle,TimeoutMs,5000L)||curl.set(handle,ConnectTimeoutMs,3000L)||
       curl.perform(handle))return {};
    return response;
}

}
