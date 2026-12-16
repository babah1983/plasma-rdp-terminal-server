// SPDX-License-Identifier: MIT
// Compile against the patched KRdp header. Root required for the UID boundary.
#include "BrokerPeerCredentials.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <grp.h>
#include <sys/wait.h>
#include <unistd.h>

static int listener(sockaddr_in &address) {
    int fd=socket(AF_INET,SOCK_STREAM,0); assert(fd>=0);
    address={}; address.sin_family=AF_INET; address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    assert(bind(fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0);
    socklen_t size=sizeof(address); assert(getsockname(fd,reinterpret_cast<sockaddr*>(&address),&size)==0);
    assert(listen(fd,4)==0); return fd;
}
int main() {
    if(geteuid()!=0) { std::fprintf(stderr,"Run this isolated UID-boundary check as root.\n");return 77; }
    sockaddr_in address{}; int server=listener(address);
    int root=socket(AF_INET,SOCK_STREAM,0); assert(root>=0);
    assert(connect(root,reinterpret_cast<sockaddr*>(&address),sizeof(address))==0);
    int accepted=accept(server,nullptr,nullptr);assert(accepted>=0);
    assert(brokerPeerIsRoot(accepted));close(accepted);close(root);
    pid_t child=fork();assert(child>=0);
    if(child==0) {
        close(server);
        if(setgroups(0,nullptr)||setgid(65534)||setuid(65534)) _exit(2);
        int fd=socket(AF_INET,SOCK_STREAM,0);
        if(fd<0 || connect(fd,reinterpret_cast<sockaddr*>(&address),sizeof(address))) _exit(3);
        char byte=0;if(read(fd,&byte,1)!=1) _exit(4);close(fd);_exit(0);
    }
    accepted=accept(server,nullptr,nullptr);assert(accepted>=0);
    assert(!brokerPeerIsRoot(accepted));assert(write(accepted,"x",1)==1);
    close(accepted);close(server);int status=0;waitpid(child,&status,0);assert(WIFEXITED(status)&&WEXITSTATUS(status)==0);
    int pair[2];assert(socketpair(AF_UNIX,SOCK_STREAM,0,pair)==0);
    assert(!brokerPeerIsRoot(pair[0]));close(pair[0]);close(pair[1]);
    std::puts("broker_backend_peer: root loopback accepted; unprivileged peer and Unix socket denied");
}
