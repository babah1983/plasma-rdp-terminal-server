// SPDX-License-Identifier: MIT
// Codex/OpenAI for the Plasma RDP laboratory. Authentication/redirect only.
#define _GNU_SOURCE
#include <freerdp/freerdp.h>
#include <freerdp/peer.h>
#include <freerdp/error.h>
#include <freerdp/redirection.h>
#include <freerdp/crypto/certificate.h>
#include <freerdp/crypto/privatekey.h>
#include <winpr/synch.h>
#include <winpr/ssl.h>
#include <security/pam_appl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

typedef struct { rdpContext base; char route[128]; char credential[65]; BOOL redirected; } Context;
typedef struct { const char *user; const char *password; } Credentials;
static const char *control_path;
static int conversation(int n, const struct pam_message **m, struct pam_response **out, void *data) {
    Credentials *c=data;
    if(n<=0 || n>32) return PAM_CONV_ERR;
    struct pam_response *r=calloc((size_t)n,sizeof(*r));
    if(!r) return PAM_BUF_ERR;
    for(int i=0;i<n;i++) {
        switch(m[i]->msg_style) {
        case PAM_PROMPT_ECHO_ON: r[i].resp=strdup(c->user); break;
        case PAM_PROMPT_ECHO_OFF: r[i].resp=strdup(c->password); break;
        case PAM_TEXT_INFO: case PAM_ERROR_MSG: continue;
        default: goto fail;
        }
        if(!r[i].resp) goto fail;
    }
    *out=r; return PAM_SUCCESS;
fail:
    for(int i=0;i<n;i++) if(r[i].resp) { explicit_bzero(r[i].resp,strlen(r[i].resp)); free(r[i].resp); }
    free(r); return PAM_CONV_ERR;
}
static BOOL valid_name(const char *s) {
    if(!s || !*s || strlen(s)>32) return FALSE;
    for(;*s;s++) if(!((*s>='a'&&*s<='z')||(*s>='0'&&*s<='9')||*s=='_'||*s=='-')) return FALSE;
    return TRUE;
}
static BOOL deny(freerdp_peer *peer) {
    freerdp_set_error_info(peer->context->rdp,ERRINFO_SERVER_DENIED_CONNECTION);
    if(!freerdp_send_error_info(peer->context->rdp)) fprintf(stderr,"Could not send RDP denial\n");
    return FALSE;
}
static BOOL post_connect(freerdp_peer *peer) {
    rdpSettings *s=peer->context->settings;
    const char *user=freerdp_settings_get_string(s,FreeRDP_Username);
    const char *password=freerdp_settings_get_string(s,FreeRDP_Password);
    if(!valid_name(user)||!password||!*password) return deny(peer);
    Credentials creds={user,password}; struct pam_conv conv={conversation,&creds}; pam_handle_t *pam=NULL;
    int status=pam_start("plasma-rdp",user,&conv,&pam);
    if(status==PAM_SUCCESS) {
        status=pam_authenticate(pam,0);
        if(status==PAM_SUCCESS) status=pam_acct_mgmt(pam,0);
        const void *canonical=NULL;
        if(status==PAM_SUCCESS && (pam_get_item(pam,PAM_USER,&canonical)!=PAM_SUCCESS || !canonical || strcmp(user,canonical))) status=PAM_USER_UNKNOWN;
        pam_end(pam,status);
    }
    // FreeRDP owns these settings. Clear the password as soon as PAM is done.
    explicit_bzero((char*)password,strlen(password));
    freerdp_settings_set_string(s,FreeRDP_Password,NULL);
    if(status!=PAM_SUCCESS) { fprintf(stderr,"PAM rejected user=%s status=%d\n",user,status); return deny(peer); }
    int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
    if(fd<0) return deny(peer);
    struct timeval tv={45,0}; setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv));
    struct sockaddr_un a={.sun_family=AF_UNIX};
    if(strlen(control_path)>=sizeof(a.sun_path)) {close(fd);return deny(peer);}
    strcpy(a.sun_path,control_path);
    char request[40]; int length=snprintf(request,sizeof(request),"%s\n",user);
    Context *ctx=(Context*)peer->context;
    BOOL ok=FALSE;
    if(!connect(fd,(struct sockaddr*)&a,sizeof(a)) && send(fd,request,(size_t)length,MSG_NOSIGNAL)==length) {
        size_t used=0;
        while(used<sizeof(ctx->route)-1) {
            ssize_t got=recv(fd,ctx->route+used,1,0);
            if(got!=1) break;
            if(ctx->route[used++]=='\n') break;
        }
        ctx->route[used]=0;
        ok=used==47 && !strncmp(ctx->route,"Cookie: msts=",13) && ctx->route[45]=='\r' && ctx->route[46]=='\n';
        if(ok) {
            size_t count=0;
            while(count<64 && recv(fd,ctx->credential+count,1,0)==1) count++;
            char newline=0;
            ok=count==64 && recv(fd,&newline,1,0)==1 && newline=='\n';
            ctx->credential[64]=0;
            for(size_t i=0;i<64 && ok;i++)
                ok=(ctx->credential[i]>='0'&&ctx->credential[i]<='9') || (ctx->credential[i]>='a'&&ctx->credential[i]<='f');
        }
    }
    close(fd);
    fprintf(stderr,"PAM accepted user=%s session_ready=%d\n",user,ok);
    return ok ? TRUE : deny(peer);
}
static BOOL activate(freerdp_peer *peer) {
    Context *ctx=(Context*)peer->context;
    if(ctx->redirected) return TRUE;
    rdpRedirection *r=redirection_new(); if(!r) return FALSE;
    BYTE password[130]={0};
    for(size_t i=0;i<64;i++) password[2*i]=(BYTE)ctx->credential[i];
    // FreeRDP adds "Cookie: msts=" and CRLF itself. Supply only the opaque
    // 32-byte route validated in post_connect(), not a second cookie wrapper.
    BOOL ok=redirection_set_flags(r,LB_LOAD_BALANCE_INFO|LB_PASSWORD|LB_USERNAME)
        && redirection_set_string_option(r,LB_USERNAME,freerdp_settings_get_string(peer->context->settings,FreeRDP_Username))
        && redirection_set_byte_option(r,LB_PASSWORD,password,sizeof(password))
        && redirection_set_byte_option(r,LB_LOAD_BALANCE_INFO,(const BYTE*)ctx->route+13,32)
        && peer->SendServerRedirection(peer,r);
    redirection_free(r); explicit_bzero(password,sizeof(password));
    explicit_bzero(ctx->credential,sizeof(ctx->credential)); ctx->redirected=ok;
    fprintf(stderr,"Authenticated RDP redirection sent=%d\n",ok);
    return ok;
}
static BOOL context_new(freerdp_peer *peer, rdpContext *context) { (void)peer; (void)context; return TRUE; }
static int connection(int fd,const char *cert_path,const char *key_path) {
    alarm(90);
    winpr_InitializeSSL(WINPR_SSL_INIT_DEFAULT);
    freerdp_peer *p=freerdp_peer_new(fd); if(!p) return 1;
    p->ContextSize=sizeof(Context);
    p->ContextNew=context_new;
    if(!freerdp_peer_context_new(p)) return 1;
    rdpSettings *s=p->context->settings;
    rdpCertificate *cert=freerdp_certificate_new_from_file(cert_path);
    rdpPrivateKey *key=freerdp_key_new_from_file(key_path);
    if(!cert||!key) return 1;
    freerdp_settings_set_pointer_len(s,FreeRDP_RdpServerCertificate,cert,1);
    freerdp_settings_set_pointer_len(s,FreeRDP_RdpServerRsaKey,key,1);
    freerdp_settings_set_bool(s,FreeRDP_RdpSecurity,FALSE);
    freerdp_settings_set_bool(s,FreeRDP_TlsSecurity,TRUE);
    freerdp_settings_set_bool(s,FreeRDP_NlaSecurity,FALSE);
    freerdp_settings_set_bool(s,FreeRDP_ExtSecurity,FALSE);
    freerdp_settings_set_bool(s,FreeRDP_AudioPlayback,FALSE);
    freerdp_settings_set_uint32(s,FreeRDP_OsMajorType,OSMAJORTYPE_UNIX);
    freerdp_settings_set_uint32(s,FreeRDP_OsMinorType,OSMINORTYPE_PSEUDO_XSERVER);
    freerdp_settings_set_uint32(s,FreeRDP_DesktopWidth,1280);
    freerdp_settings_set_uint32(s,FreeRDP_DesktopHeight,800);
    freerdp_settings_set_uint32(s,FreeRDP_ColorDepth,32);
    p->PostConnect=post_connect; p->Activate=activate;
    if(p->Initialize(p)) {
        HANDLE events[64];
        while(1) {
            DWORD n=p->GetEventHandles(p,events,64);
            if(!n||WaitForMultipleObjects(n,events,FALSE,1000)==WAIT_FAILED||!p->CheckFileDescriptor(p)) break;
        }
    }
    p->Close(p); p->Disconnect(p); freerdp_peer_context_free(p); freerdp_peer_free(p);
    return 0;
}
int main(int argc,char **argv) {
    if(argc!=4 || geteuid()!=0) { fprintf(stderr,"Usage (root): auth-front CERT KEY CONTROL_SOCKET\n"); return 2; }
    control_path=argv[3]; signal(SIGPIPE,SIG_IGN);
    int server=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0); int yes=1;
    setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(3390),.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    if(bind(server,(struct sockaddr*)&addr,sizeof(addr))||listen(server,16)) {perror("auth listen");return 1;}
    int children=0;
    while(1) {
        while(waitpid(-1,NULL,WNOHANG)>0) children--;
        struct pollfd p={.fd=server,.events=POLLIN}; if(poll(&p,1,500)<=0) continue;
        int fd=accept4(server,NULL,NULL,SOCK_CLOEXEC); if(fd<0) continue;
        if(children>=8) { close(fd); continue; }
        pid_t child=fork();
        if(child==0) {close(server);_exit(connection(fd,argv[1],argv[2]));}
        if(child>0) children++;
        close(fd);
    }
}
