// Bounded HOME/SOURCE keymap prototype. No EVIOCGRAB or firmware edits.
// A separate watchdog restores both mappings on parent exit or lease expiry.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { HOME_SCAN=0xc0223, SOURCE_SCAN=0xc01fd, HOME_CODE=102, SOURCE_CODE=79,
       ROUTED_HOME=0x2fe, ROUTED_SOURCE=0x2ff };
// The TV's armhf evdev ABI uses 16-byte records, independently of libc time_t.
struct remote_event { uint32_t sec,usec; uint16_t type,code; int32_t value; };
_Static_assert(sizeof(struct remote_event)==16,"Unexpected input-event ABI");
static volatile sig_atomic_t stopping=0;
static void stop_signal(int sig) { (void)sig; stopping=1; }
static int64_t now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static struct input_keymap_entry entry(uint32_t scan,uint32_t code) {
    struct input_keymap_entry e; memset(&e,0,sizeof(e)); e.len=4; e.keycode=code;
    memcpy(e.scancode,&scan,4); return e;
}
static int get_code(int fd,uint32_t scan,uint32_t *code) {
    struct input_keymap_entry e=entry(scan,0);
    if(ioctl(fd,EVIOCGKEYCODE_V2,&e)<0)return -1;
    *code=e.keycode;return 0;
}
static int set_code(int fd,uint32_t scan,uint32_t code) {
    struct input_keymap_entry e=entry(scan,code);
    return ioctl(fd,EVIOCSKEYCODE_V2,&e);
}
static int restore_one(int fd,uint32_t scan,uint32_t original,uint32_t routed) {
    uint32_t current;
    if(get_code(fd,scan,&current)<0)return -1;
    if(current==original)return 0;
    if(current!=routed){errno=EBUSY;return -1;}
    return set_code(fd,scan,original);
}
static int restore(int fd) {
    int source=restore_one(fd,SOURCE_SCAN,SOURCE_CODE,ROUTED_SOURCE);
    int home=restore_one(fd,HOME_SCAN,HOME_CODE,ROUTED_HOME);
    return source||home?-1:0;
}
static int open_remote(const char *path,int readonly) {
    int fd=open(path,(readonly?O_RDONLY:O_RDWR)|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return -1;
    char name[128]={0};
    if(ioctl(fd,EVIOCGNAME(sizeof(name)),name)<0 || strcmp(name,"Hisense Consumer Control")) {
        close(fd);errno=ENODEV;return -1;
    }
    return fd;
}
static int describe(int fd) {
    uint32_t home,source;
    if(get_code(fd,HOME_SCAN,&home)<0||get_code(fd,SOURCE_SCAN,&source)<0)return -1;
    printf("{\"event\":\"mapping\",\"homeScan\":%u,\"homeCode\":%u,\"sourceScan\":%u,\"sourceCode\":%u,\"navigation\":[",
           HOME_SCAN,home,SOURCE_SCAN,source);
    const uint32_t scans[]={0xc0044,0xc0045,0xc0042,0xc0043,0xc0041,0xc0224};
    const char *names[]={"left","right","up","down","ok","back"};
    for(size_t i=0;i<6;i++){
        uint32_t code;if(get_code(fd,scans[i],&code)<0)return -1;
        printf("%s{\"key\":\"%s\",\"code\":%u}",i?",":"",names[i],code);
    }
    puts("]}");
    return 0;
}
static int restore_for_trial(int fd,int home_only) {
    return home_only == 2 ? restore_one(fd, SOURCE_SCAN, SOURCE_CODE, ROUTED_SOURCE) :
           home_only == 1 ? restore_one(fd, HOME_SCAN, HOME_CODE, ROUTED_HOME) : restore(fd);
}
// The descriptor accepts HOME and, during a YouTube visit, an unmodified
// BACK. YouTube still receives every BACK through the factory mapping.
static int home_event_mask(int fd,unsigned code,int observe_back) {
    uint8_t keys[(KEY_MAX + 8) / 8] = {0};
    uint8_t types[(EV_MAX + 8) / 8] = {0};
    keys[code / 8] |= (uint8_t)(1u << (code % 8));
    if(observe_back)keys[KEY_BACK / 8] |= (uint8_t)(1u << (KEY_BACK % 8));
    types[EV_KEY / 8] |= (uint8_t)(1u << (EV_KEY % 8));
    struct input_mask m = {.type=EV_KEY,.codes_size=sizeof keys,.codes_ptr=(uintptr_t)keys};
    if (ioctl(fd,EVIOCSMASK,&m)<0) return -1;
    m.type=EV_SYN;m.codes_size=sizeof types;m.codes_ptr=(uintptr_t)types;
    return ioctl(fd,EVIOCSMASK,&m);
}
// Observe the factory key with a read-only descriptor. No map or grab is taken.
static int observe_stock_home(int fd) {
    int clock_id=CLOCK_MONOTONIC;
    if(home_event_mask(fd,HOME_CODE,0)<0 || ioctl(fd,EVIOCSCLOCKID,&clock_id)<0)return 1;
    puts("{\"event\":\"ready\"}");
    int64_t deadline=now_ms()+65000;
    for(;;){
        int64_t remaining=deadline-now_ms();
        if(remaining<=0)return 2;
        struct pollfd source={.fd=fd,.events=POLLIN};
        int n=poll(&source,1,(int)remaining);
        if(n<0 && errno==EINTR)continue;
        if(n<=0 || !(source.revents&POLLIN))return 2;
        struct remote_event events[16];
        ssize_t bytes=read(fd,events,sizeof(events));
        if(bytes<0&&(errno==EAGAIN||errno==EINTR))continue;
        if(bytes<=0||bytes%sizeof(events[0]))return 1;
        for(size_t i=0;i<(size_t)bytes/sizeof(events[0]);i++){
            struct remote_event *e=&events[i];
            if(e->type!=EV_KEY||e->code!=HOME_CODE||e->value!=1)continue;
            int64_t stamp=(int64_t)e->sec*1000000+e->usec,seen=now_ms();
            if(e->usec>=1000000||stamp/1000>seen)return 1;
            printf("{\"event\":\"stock-home\",\"monoMs\":%lld,\"kernelUs\":%lld}\n",(long long)seen,(long long)stamp);
            return 0;
        }
    }
}
static void restore_watchdog(int fd,int pipe_fd,int seconds,int home_only) {
    // Different session: survives SSH/session or parent process termination.
    setsid();prctl(PR_SET_NAME,"arc-key-restore",0,0,0);
    signal(SIGHUP,SIG_IGN);signal(SIGTERM,SIG_IGN);signal(SIGINT,SIG_IGN);
    struct pollfd p={.fd=pipe_fd,.events=POLLIN|POLLHUP};
    int64_t deadline=now_ms()+(seconds?(int64_t)(seconds+2)*1000:5000);
    while(now_ms()<deadline) {
        int n=poll(&p,1,(int)(deadline-now_ms()));
        if(n>0){
            char data[32];ssize_t bytes=read(pipe_fd,data,sizeof(data));
            if(bytes<=0||seconds)break;
            deadline=now_ms()+5000;
        }
        if(n<0&&errno!=EINTR)break;
    }
    int result=restore_for_trial(fd,home_only);
    fprintf(stderr,"Independent key restorer: %s\n",result==0?"original mappings restored":strerror(errno));
    close(pipe_fd);close(fd);_exit(result==0?0:1);
}
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IONBF,0);signal(SIGPIPE,SIG_IGN);
    if(argc<2){fprintf(stderr,"Usage: %s --describe|--restore|--lease SECONDS|--run [DEVICE]\n",argv[0]);return 2;}
    int lease=!strcmp(argv[1],"--lease"),run=!strcmp(argv[1],"--run"),seconds=0;
    int observe=!strcmp(argv[1],"--observe-stock-home");
    int observe_back=!strcmp(argv[1],"--youtube-home-back-watch");
    int source_watch=!strcmp(argv[1],"--arcglass-source-watch");
    int watch=source_watch||observe_back||!strcmp(argv[1],"--app-home-watch")||!strcmp(argv[1],"--youtube-home-watch");
    int once=watch||!strcmp(argv[1],"--youtube-home-once");
    if(watch)run=1;
    if((once||observe) && argc!=3)return 2;
    if(lease) {
        char *end=NULL;
        if(argc<3)return 2;
        long parsed=strtol(argv[2],&end,10);
        if(!end||*end||parsed<1||parsed>120){fprintf(stderr,"Lease must be 1..120 seconds\n");return 2;}
        seconds=(int)parsed;
    } else if(once&&!watch)seconds=20;
    else if(!run&&!observe&&strcmp(argv[1],"--describe")&&strcmp(argv[1],"--restore"))return 2;
    const char *path=argc>(lease?3:2)?argv[lease?3:2]:"/dev/input/event1";
    int fd=open_remote(path,observe);
    if(fd<0){perror("open/identify remote");return 1;}
    if(observe){int n=observe_stock_home(fd);close(fd);return n;}
    if(!strcmp(argv[1],"--describe")) {int n=describe(fd);if(n<0)perror("query mapping");close(fd);return n<0;}
    if(!strcmp(argv[1],"--restore")) {int n=restore(fd);if(n<0)perror("restore mapping");else n=describe(fd);close(fd);return n<0;}
    if(once && home_event_mask(fd,source_watch?ROUTED_SOURCE:ROUTED_HOME,observe_back)<0){perror("remote key filter unavailable");close(fd);return 1;}
    int clock_id=CLOCK_MONOTONIC;
    int input_clock_known=once && ioctl(fd,EVIOCSCLOCKID,&clock_id)==0;
    int64_t controller_heartbeat=now_ms();
    if(run){
        struct pollfd control={.fd=STDIN_FILENO,.events=POLLIN};char beat[32];
        if(poll(&control,1,1500)<=0||read(STDIN_FILENO,beat,sizeof(beat))<=0){fprintf(stderr,"Missing controller heartbeat; not remapping\n");close(fd);return 1;}
        controller_heartbeat=now_ms();
    }
    int lock_fd=open("/tmp/arcglass-key-router.lock",O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    struct stat lock_stat;
    if(lock_fd<0 || fstat(lock_fd,&lock_stat)<0 || !S_ISREG(lock_stat.st_mode) ||
       lock_stat.st_uid!=geteuid() || lock_stat.st_nlink!=1 || (lock_stat.st_mode&0777)!=0600 ||
       flock(lock_fd,LOCK_EX|LOCK_NB)<0){perror("router already active/lock");close(fd);return 1;}
    uint32_t home,source;
    if(get_code(fd,HOME_SCAN,&home)<0||get_code(fd,SOURCE_SCAN,&source)<0){perror("query mapping");return 1;}
    if(home!=HOME_CODE||source!=SOURCE_CODE){fprintf(stderr,"Mappings differ from captured defaults; refusing remap\n");return 1;}
    int pipe_fds[2];if(pipe(pipe_fds)<0){perror("watchdog pipe");return 1;}
    pid_t watchdog=fork();
    if(watchdog<0){perror("watchdog fork");return 1;}
    if(watchdog==0){close(pipe_fds[1]);restore_watchdog(fd,pipe_fds[0],seconds,source_watch?2:once);}
    close(pipe_fds[0]);
    signal(SIGTERM,stop_signal);signal(SIGINT,stop_signal);signal(SIGHUP,stop_signal);
    int result=1;
    if((!source_watch&&set_code(fd,HOME_SCAN,ROUTED_HOME)<0)||((source_watch||!once)&&set_code(fd,SOURCE_SCAN,ROUTED_SOURCE)<0)) {
        perror("temporary remap");goto cleanup;
    }
    printf("{\"event\":\"ready\",\"pid\":%ld,\"restorePid\":%ld,\"leaseSeconds\":%d}\n",(long)getpid(),(long)watchdog,seconds);
    int64_t deadline=now_ms()+(int64_t)seconds*1000,watchdog_heartbeat=0;
    int pressed=0;
    struct pollfd inputs[2]={{.fd=fd,.events=POLLIN},{.fd=STDIN_FILENO,.events=POLLIN|POLLHUP}};
    while(!stopping&&(run||now_ms()<deadline)) {
        if(run&&now_ms()-controller_heartbeat>=5000){fprintf(stderr,"Controller heartbeat expired\n");break;}
        if(run&&now_ms()-watchdog_heartbeat>=1000){
            if(write(pipe_fds[1],"H",1)!=1){perror("watchdog heartbeat");goto cleanup;}
            watchdog_heartbeat=now_ms();
        }
        int n=poll(inputs,run||once?2:1,100);
        if(n<0){if(errno==EINTR)continue;perror("poll");goto cleanup;}
        if(inputs[0].revents&(POLLERR|POLLHUP|POLLNVAL)){fprintf(stderr,"Remote disconnected\n");goto cleanup;}
        if(once && (inputs[1].revents&(POLLHUP|POLLERR|POLLNVAL)))break;
        if(run&&(inputs[1].revents&(POLLIN|POLLHUP|POLLERR))){
            char beats[32];ssize_t got=read(STDIN_FILENO,beats,sizeof(beats));
            if(got<=0){fprintf(stderr,"Controller disconnected\n");break;}
            controller_heartbeat=now_ms();
        }
        if(n==0)continue;
        if(!(inputs[0].revents&POLLIN))continue;
        struct remote_event events[64];
        ssize_t bytes=read(fd,events,sizeof(events));
        if(bytes<0){if(errno==EAGAIN||errno==EINTR)continue;perror("read");goto cleanup;}
        if(bytes%sizeof(events[0])){fprintf(stderr,"Misaligned input record\n");goto cleanup;}
        for(size_t i=0;i<(size_t)bytes/sizeof(events[0]);i++){
            struct remote_event *e=&events[i];
            if(once) {
                if(observe_back && e->type==EV_KEY && e->code==KEY_BACK && e->value==1) {
                    printf("{\"event\":\"action\",\"action\":\"back\",\"monoMs\":%lld}\n",(long long)now_ms());
                    continue;
                }
                if(e->type!=EV_KEY || e->code!=(source_watch?ROUTED_SOURCE:ROUTED_HOME))continue;
                if(e->value==1 && !pressed) {
                    pressed=1;
                    int64_t seen=now_ms();
                    int64_t event_us=(int64_t)e->sec*1000000+e->usec;
                    if(input_clock_known && e->usec<1000000 && event_us/1000<=seen)
                        printf("{\"event\":\"action\",\"action\":\"%s\",\"monoMs\":%lld,\"kernelUs\":%lld}\n",source_watch?"sources":"home",(long long)seen,(long long)event_us);
                    else
                        printf("{\"event\":\"action\",\"action\":\"%s\",\"monoMs\":%lld}\n",source_watch?"sources":"home",(long long)seen);
                } else if(e->value==0 && pressed){if(source_watch)pressed=0;else stopping=1;}
                continue;
            }
            if(e->type==EV_KEY&&e->value==1&&(e->code==ROUTED_HOME||e->code==ROUTED_SOURCE))
                printf("{\"event\":\"action\",\"action\":\"%s\"}\n",e->code==ROUTED_HOME?"home":"sources");
        }
    }
    result=0;
cleanup:
    if(restore_for_trial(fd,source_watch?2:once)<0){perror("restore original mappings");result=1;}
    close(pipe_fds[1]); // Watchdog restores idempotently, including partial failures.
    int status=0;pid_t waited;
    do{waited=waitpid(watchdog,&status,0);}while(waited<0&&errno==EINTR);
    if(waited<0||!WIFEXITED(status)||WEXITSTATUS(status))result=1;
    describe(fd);close(fd);close(lock_fd);return result;
}
