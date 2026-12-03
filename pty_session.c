#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "pty_session.h"
#include <pty.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <stdlib.h>
#include <string.h>
extern char **environ;
static void terminate(PtySession*p){if(p->fd>=0){pid_t fg=tcgetpgrp(p->fd);if(fg>0&&fg!=getpgrp())kill(-fg,SIGHUP);close(p->fd);p->fd=-1;}if(p->pid>0){kill(-p->pid,SIGHUP);kill(p->pid,SIGKILL);while(waitpid(p->pid,NULL,0)<0&&errno==EINTR){}p->pid=0;}}
int pty_start(PtySession*p,const char*cwd,const char*shell,int rows,int cols){if(!p||p->pid||!cwd||!shell||shell[0]!='/'||rows<1||rows>300||cols<1||cols>500)return -1;size_t n=0;while(environ[n])n++;char**env=calloc(n+3,sizeof *env);if(!env)return -1;size_t k=0;for(size_t i=0;i<n;i++)if(strncmp(environ[i],"TERM=",5)&&strncmp(environ[i],"COLORTERM=",10))env[k++]=environ[i];env[k++]="TERM=xterm-256color";env[k++]="COLORTERM=truecolor";struct winsize w={.ws_row=(unsigned short)rows,.ws_col=(unsigned short)cols};int fd=-1;pid_t pid=forkpty(&fd,NULL,NULL,&w);if(pid==0){if(chdir(cwd))_exit(126);char *const argv[]={(char*)shell,NULL};execve(shell,argv,env);_exit(127);}free(env);if(pid<0)return -1;memset(p,0,sizeof *p);p->fd=fd;p->pid=pid;p->rows=rows;p->cols=cols;p->exit_code=-1;int flags=fcntl(fd,F_GETFL);if(flags<0||fcntl(fd,F_SETFL,flags|O_NONBLOCK)<0||fcntl(fd,F_SETFD,FD_CLOEXEC)<0){terminate(p);return -1;}return 0;}
int pty_queue(PtySession*p,const char*b,size_t n){if(!p->pid||!b||n>PTY_PENDING-(p->pending-p->offset))return -1;size_t left=p->pending-p->offset;if(left&&p->offset)memmove(p->output,p->output+p->offset,left);memcpy(p->output+left,b,n);p->offset=0;p->pending=left+n;return 0;}
int pty_resize(PtySession*p,int rows,int cols){if(!p->pid||rows<1||rows>300||cols<1||cols>500)return -1;if(p->rows==rows&&p->cols==cols)return 0;struct winsize w={.ws_row=(unsigned short)rows,.ws_col=(unsigned short)cols};if(ioctl(p->fd,TIOCSWINSZ,&w)<0)return -1;p->rows=rows;p->cols=cols;return 0;}
void pty_poll(PtySession*p,PtyRead cb,void*u){if(p->pid<=0)return;for(int i=0;i<8&&p->offset<p->pending;i++){ssize_t n=write(p->fd,p->output+p->offset,p->pending-p->offset);if(n>0)p->offset+=(size_t)n;else if(n<0&&errno==EINTR)continue;else break;}if(p->offset==p->pending)p->offset=p->pending=0;char b[8192];for(int i=0;i<16;i++){ssize_t n=read(p->fd,b,sizeof b);if(n>0){if(cb)cb(b,(size_t)n,u);}else if(n<0&&errno==EINTR)continue;else break;}int status;pid_t r=waitpid(p->pid,&status,WNOHANG);if(r==p->pid){/* drain final output without blocking */for(int i=0;i<16;i++){ssize_t n=read(p->fd,b,sizeof b);if(n<=0)break;if(cb)cb(b,(size_t)n,u);}p->exit_code=WIFEXITED(status)?WEXITSTATUS(status):WIFSIGNALED(status)?128+WTERMSIG(status):-1;close(p->fd);p->fd=-1;p->pid=0;}}
void pty_close(PtySession*p){if(p->pid>0)terminate(p);memset(p,0,sizeof *p);p->fd=-1;}
