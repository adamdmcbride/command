// SPDX-License-Identifier: MIT
#pragma once
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace relay_io {
struct Socket {
    int fd=-1;
    Socket()=default;
    Socket(const Socket&)=delete;
    ~Socket(){closeNow();}
    void closeNow(){if(fd>=0)close(fd);fd=-1;}
    void openPath(const char *path,bool serving) {
        sockaddr_un a{};
        a.sun_family=AF_UNIX;
        if(!path||!*path||std::strlen(path)>=sizeof(a.sun_path))throw std::runtime_error("relay socket path");
        std::strcpy(a.sun_path,path);
        fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
        if(fd<0)throw std::runtime_error("relay socket");
        int rc=serving?bind(fd,(sockaddr*)&a,sizeof(a)):connect(fd,(sockaddr*)&a,sizeof(a));
        if(rc<0)throw std::runtime_error("relay connection");
        if(!serving)limit();
    }
    void limit(){
        timeval t{25,0};
        if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t))||setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t)))
            throw std::runtime_error("relay timeout");
    }
    void sendAll(const void *ptr,size_t size) {
        auto p=static_cast<const char*>(ptr);
        while(size){
            auto n=send(fd,p,size,MSG_NOSIGNAL);
            if(n<0&&errno==EINTR)continue;
            if(n<=0)throw std::runtime_error("relay send");
            size-=n;p+=n;
        }
    }
    bool receive(void *ptr,size_t size,bool allowEnd=false) {
        auto p=static_cast<char*>(ptr);
        while(size){
            auto n=recv(fd,p,size,0);
            if(n<0&&errno==EINTR)continue;
            if(!n&&allowEnd&&ptr==p)return false;
            if(n<=0)throw std::runtime_error("relay read");
            size-=n;p+=n;
        }
        return true;
    }
};
}
