#define _GNU_SOURCE
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#define NODE "/dev/dri/renderD128"
static _Noreturn void end(const char *error,int code){
    if(error)printf("GPUVM6_FAIL %s code=%d\n",error,code);
    else puts("GPUVM6_PASS");
    puts("GPUVM6_POWEROFF");
    sync();reboot(RB_POWER_OFF);
    printf("GPUVM6_FAIL poweroff code=%d\n",errno);
    for(;;)pause();
}
int main(int argc, char **argv){
    if(getpid()!=1)return 125;
    setbuf(stdout,NULL);
    struct utsname u;
    if(uname(&u))end("uname",errno);
    printf("GPUVM6_BOOT release=%s arch=%s page=%ld\n",u.release,u.machine,sysconf(_SC_PAGESIZE));
    if(mount("devtmpfs","/dev","devtmpfs",0,NULL))end("devtmpfs",errno);
    if(mount("sysfs","/sys","sysfs",0,NULL))end("sysfs",errno);
    if(mount("proc","/proc","proc",0,NULL))end("proc",errno);
    if(argc!=2 || (strcmp(argv[1],"main") && strcmp(argv[1],"off") && strcmp(argv[1],"on") &&
                   strcmp(argv[1],"regfail")))end("bad_mode",EINVAL);
    printf("GPUVM6_MODE %s\n",argv[1]);
    struct stat st;
    for(int i=0;lstat(NODE,&st);i++){
        if(errno!=ENOENT)end("stat",errno);
        if(i==50){
            if(!lstat("/sys/devices/v3d-gpuvm-test",&st) || errno!=ENOENT)
                end("unexpected_root",0);
            end("missing_node",ENOENT);
        }
        usleep(100000);
    }
    if(strcmp(argv[1],"on"))end("unexpected_node",0);
    if(!S_ISCHR(st.st_mode)||major(st.st_rdev)!=226||minor(st.st_rdev)!=128)end("bad_node",0);
    struct stat parent,root;
    if(stat("/sys/class/drm/renderD128/device",&parent) || stat("/sys/devices/v3d-gpuvm-test",&root))end("sysfs_parent",errno);
    if(parent.st_dev!=root.st_dev || parent.st_ino!=root.st_ino)end("unexpected_parent",0);
    puts("GPUVM6_PARENT v3d-gpuvm-test");
    puts("GPUVM6_EXEC " NODE " 226:128");
    pid_t pid=fork();
    if(pid<0)end("fork",errno);
    if(pid==0){execl("/tester","/tester",NODE,(char*)NULL);perror("exec tester");_exit(127);}
    int status;
    while(waitpid(pid,&status,0)<0)if(errno!=EINTR)end("wait",errno);
    if(!WIFEXITED(status))end("signal",WTERMSIG(status));
    printf("GPUVM6_EXIT code=%d\n",WEXITSTATUS(status));
    if(WEXITSTATUS(status))end("tester",WEXITSTATUS(status));
    end(NULL,0);
}
