// SPDX-License-Identifier: MIT
// Disposable ARM64 guest PID 1. Never include in a boot or RPM payload.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
constexpr char uuid[] = "a15b00d1-0000-4000-a000-000000000001";
constexpr char state[] = "/dev/disk/by-partuuid/a15b00d1-0000-4000-a000-000000000001";
[[noreturn]] void fail(const char *why) {
    std::fprintf(stderr, "MENU_FAIL %s (%d)\n", why, errno);
    reboot(RB_AUTOBOOT);
    _exit(1);
}
void check(bool ok, const char *why) { if (!ok) fail(why); }
void wait_for(const char *path) {
    for (int i = 0; i < 200; ++i) {
        if (access(path, F_OK) == 0) return;
        usleep(50000);
    }
    fail(path);
}
void emit(int fd, unsigned short type, unsigned short code, int value) {
    input_event event{};
    event.type = type; event.code = code; event.value = value;
    check(write(fd, &event, sizeof event) == sizeof event, "evdev frame");
}
void tap(int fd, unsigned short key) {
    emit(fd, EV_KEY, key, 1);
    emit(fd, EV_SYN, SYN_REPORT, 0);
    usleep(70000);
    emit(fd, EV_KEY, key, 0);
    emit(fd, EV_SYN, SYN_REPORT, 0);
}
void visible(volatile unsigned *pixels, bool android) {
    // The left edge of the highlighted row is outside the text.
    for (unsigned i=0; i<100; ++i) {
        const unsigned top = pixels[910*3200 + 1360] & 0xffffff;
        const unsigned bottom = pixels[1050*3200 + 1360] & 0xffffff;
        if ((android ? bottom : top) == 0xeeeeee && !(android ? top : bottom)) return;
        usleep(30000);
    }
    fail(android ? "Android selection hidden" : "Fedora selection hidden");
}
long milliseconds() {
    timespec now{};
    check(!clock_gettime(CLOCK_MONOTONIC, &now),"monotonic clock");
    return now.tv_sec*1000 + now.tv_nsec/1000000;
}
template <typename... Args>
void selector(const char *action, Args... args) {
    const pid_t pid=fork();
    check(pid>=0, "fork command");
    if (!pid) {
        const int sink=open("/dev/null",O_WRONLY);
        if (sink<0 || dup2(sink,STDOUT_FILENO)<0) _exit(126);
        execl("/selector","uke-boot-selector",action,uuid,args...,static_cast<char*>(nullptr));
        _exit(127);
    }
    int status;
    check(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status), action);
}
enum class Mode { menu, once, returned };
void exercise(int keys, volatile unsigned *pixels, bool both, bool move, bool confirm, Mode mode=Mode::menu) {
    int channel[2];
    check(pipe2(channel, O_CLOEXEC) == 0, "pipe");
    const long started=milliseconds();
    pid_t child=fork();
    check(child >= 0, "fork");
    if (!child) {
        if (dup2(channel[1], STDOUT_FILENO) < 0) _exit(126);
        execl("/selector", "uke-boot-selector", "route-registered", uuid,
              "1", both ? "1" : "0", "0", static_cast<char*>(nullptr));
        _exit(127);
    }
    close(channel[1]);
    if (both && mode!=Mode::once) {
        visible(pixels, mode!=Mode::returned);
        if (move) {
            tap(keys, KEY_VOLUMEDOWN);
            visible(pixels, false);
        }
        if (confirm) tap(keys, KEY_POWER);
    }
    int status;
    check(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status)==0, "selector status");
    const long elapsed=milliseconds()-started;
    check(both && !confirm && mode!=Mode::once ? elapsed>=5000 : elapsed<5000, "confirmation vs five-second default");
    std::printf("MENU_ELAPSED %ld\n",elapsed);
    char route[32]{};
    const auto count = read(channel[0], route, sizeof route);
    close(channel[0]);
    const char *expected=both && !move && mode!=Mode::returned ? "android\n" : "fedora\n";
    check(count==static_cast<ssize_t>(strlen(expected)) && !memcmp(route, expected, count), "route");
    if (both) {
        check(!(pixels[910*3200+1360] & 0xffffff) && !(pixels[1050*3200+1360] & 0xffffff), "screen not released");
    }
    std::printf("MENU_PASS %s %s %s %s", mode==Mode::once ? "once" : mode==Mode::returned ? "returned" :
                both ? "both" : "missing-android",
                move ? "volume" : "default", confirm ? "power" : "automatic", route);
}
// Expose only a virtual Type B panel on the disposable guest. uinput has
// no SPI parent, so model the single driver link only in the VM's sysfs.
int create_panel() {
    constexpr char label[] = "POCO Pad X1 Touchscreen";
    int fd = open("/dev/uinput", O_WRONLY | O_CLOEXEC);
    check(fd>=0 && !ioctl(fd,UI_SET_EVBIT,EV_ABS) &&
          !ioctl(fd,UI_SET_PROPBIT,INPUT_PROP_DIRECT),"panel properties");
    auto axis = [fd](unsigned short code, int high) {
        uinput_abs_setup def{};
        def.code=code;
        def.absinfo.maximum=high;
        check(!ioctl(fd,UI_SET_ABSBIT,code) && !ioctl(fd,UI_ABS_SETUP,&def),"panel axis");
    };
    axis(ABS_MT_SLOT,9);
    axis(ABS_MT_TRACKING_ID,65535);
    axis(ABS_MT_POSITION_X,31999);
    axis(ABS_MT_POSITION_Y,21359);
    uinput_setup setup{};
    setup.id.bustype=BUS_SPI;
    strcpy(setup.name,label);
    check(!ioctl(fd,UI_DEV_SETUP,&setup) && !ioctl(fd,UI_DEV_CREATE),"panel create");
    check(!mount("tmpfs","/sys/class/input","tmpfs",0,"size=65536"),"panel fixture");
    for (unsigned i=0; i<64; ++i) {
        char path[96], name[128]{};
        snprintf(path,sizeof path,"/dev/input/event%u",i);
        int dev=open(path,O_RDONLY|O_NONBLOCK);
        if (dev<0) continue;
        const int n=ioctl(dev,EVIOCGNAME(sizeof name),name);
        close(dev);
        if (n<=0 || strcmp(name,label)) continue;
        snprintf(path,sizeof path,"/sys/class/input/event%u",i);
        check(!mkdir(path,0755) && !chdir(path) && !mkdir("device",0755) &&
              !mkdir("device/device",0755) && !mkdir("nt36532-uke-touch",0755) &&
              !symlink("../../nt36532-uke-touch","device/device/driver") && !chdir("/"),"panel parent");
        return fd;
    }
    fail("no panel node");
}
void contact(int fd, int slot, int id, int x, int y) {
    emit(fd,EV_ABS,ABS_MT_SLOT,slot);
    if (id>=-1) emit(fd,EV_ABS,ABS_MT_TRACKING_ID,id);
    if (id!=-1) {
        emit(fd,EV_ABS,ABS_MT_POSITION_X,x);
        emit(fd,EV_ABS,ABS_MT_POSITION_Y,y);
    }
    emit(fd,EV_SYN,SYN_REPORT,0);
}
void touch_route(int panel, int keys, volatile unsigned *pixels, bool retry) {
    int channel[2];
    check(!pipe2(channel,O_CLOEXEC),"touch pipe");
    pid_t child=fork();
    check(child>=0,"touch fork");
    if (!child) {
        if (dup2(channel[1],STDOUT_FILENO)<0) _exit(126);
        execl("/selector","uke-boot-selector","route-registered",uuid,
              "1","1","0",static_cast<char*>(nullptr));
        _exit(127);
    }
    close(channel[1]);
    visible(pixels,true);
    if (retry) {
        // Swipe across the rows. The next tap reuses the last coordinates
        // so Linux may omit both unchanged position events from its frame.
        contact(panel,0,1,16000,10680);
        contact(panel,0,-2,16000,9280);
        contact(panel,0,-1,0,0);
        usleep(150000);
        visible(pixels,true);
        contact(panel,0,2,16000,9280);
    } else {
        tap(keys,KEY_VOLUMEDOWN);
        visible(pixels,false);
        contact(panel,1,3,15980,10690);
    }
    usleep(120000);
    visible(pixels,retry);
    contact(panel,retry?0:1,-1,0,0);
    int status;
    check(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status),"touch exit");
    char route[32]{};
    const auto n=read(channel[0],route,sizeof route);
    close(channel[0]);
    const char *target=retry?"fedora\n":"android\n";
    check(n==static_cast<ssize_t>(strlen(target)) && !memcmp(route,target,n),
          retry?"touch retry after swipe":"touch Android");
    std::printf("MENU_PASS touch %s",route);
}

} // namespace

int main(int argc, char **argv) {
    if (getpid()!=1 && argc==2 && !strcmp(argv[1],"--prepare-menu")) {
        // Simulate a refused driver request. The existing framebuffer and
        // input devices must still work. No text may enter the route pipe.
        std::puts("MENU_DRIVER_REQUEST");
        return 1;
    }
    if (getpid()!=1) return 2;
    setbuf(stdout,nullptr);
    check(!mount("sysfs","/sys","sysfs",MS_RDONLY,nullptr), "sysfs");
    char model[64]{};
    int fd=open("/sys/firmware/devicetree/base/model",O_RDONLY);
    if (fd<0 || read(fd,model,sizeof model)!=sizeof("uke-qemu-menu-only") ||
        memcmp(model,"uke-qemu-menu-only",sizeof("uke-qemu-menu-only"))) return 2;
    close(fd);
    check(!mount("proc","/proc","proc",0,nullptr) && !mount("devtmpfs","/dev","devtmpfs",0,nullptr),"mount");
    wait_for("/dev/sda1");
    check(!mkdir("/dev/disk",0755) && !mkdir("/dev/disk/by-partuuid",0755) &&
          !symlink("/dev/sda1",state), "guest link");
    fd=open("/uinput.ko",O_RDONLY);
    check(fd>=0 && syscall(SYS_finit_module,fd,"",0)==0,"load signed uinput");
    close(fd);
    wait_for("/dev/uinput");
    int keys=open("/dev/uinput",O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    check(keys>=0 && ioctl(keys,UI_SET_EVBIT,EV_KEY)==0 &&
          ioctl(keys,UI_SET_KEYBIT,KEY_VOLUMEDOWN)==0 && ioctl(keys,UI_SET_KEYBIT,KEY_POWER)==0,"input capabilities");
    uinput_setup setup{};
    setup.id.bustype=BUS_VIRTUAL;
    strcpy(setup.name,"gpio-keys");
    check(!ioctl(keys,UI_DEV_SETUP,&setup) && !ioctl(keys,UI_DEV_CREATE),"input create");
    wait_for("/dev/fb0");
    fd=open("/dev/fb0",O_RDWR | O_CLOEXEC);
    fb_fix_screeninfo fix{};
    fb_var_screeninfo var{};
    check(fd>=0 && !ioctl(fd,FBIOGET_FSCREENINFO,&fix) && !ioctl(fd,FBIOGET_VSCREENINFO,&var) &&
          var.xres==3200 && var.yres==2136 && var.bits_per_pixel==32 && fix.line_length==12800 &&
          fix.smem_len>=12800*2136,"guest framebuffer");
    void *buffer=mmap(nullptr,12800*2136,PROT_READ,MAP_SHARED,fd,0);
    check(buffer!=MAP_FAILED,"map guest screen");
    auto *pixels=static_cast<volatile unsigned*>(buffer);
    char phase[2]{};
    int mode=open("/sys/firmware/devicetree/base/chosen/uke-test-phase",O_RDONLY);
    check(mode>=0 && read(mode,phase,sizeof phase)==2 && !phase[1],"guest phase");
    close(mode);
    switch (phase[0]) {
    case '0':
        exercise(keys,pixels,false,false,false);
        exercise(keys,pixels,true,true,true);
        exercise(keys,pixels,true,false,true);
        exercise(keys,pixels,true,false,false);
        {
            int panel=create_panel();
            touch_route(panel,keys,pixels,false);
            touch_route(panel,keys,pixels,true);
            close(panel);
        }
        break;
    case '1':
        // Only synthetic identifiers on the disposable 8 MiB guest disk.
        selector("configure","menu","fedora","5","0","android");
        selector("trial-seed","a","7.3.9-uke-local",
                 "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                 "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
        selector("next","3","android");
        std::puts("MENU_PASS armed once android");
        break;
    case '2':
        selector("probe-confirmed");
        exercise(keys,pixels,true,false,false,Mode::once);
        break;
    case '3':
        selector("probe-confirmed");
        exercise(keys,pixels,true,false,false,Mode::returned);
        break;
    default: fail("guest mode");
    }
    close(keys);
    reboot(RB_AUTOBOOT);
    return 1;
}
