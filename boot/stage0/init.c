/* Stage-0 /init for the Echo Link's tethered boot (RAM only; nothing on flash changes).
 *
 * lk is patched in RAM (tether/patch_preloader.py) to leave skip_initramfs off the kernel command line, so the
 * kernel runs this ramdisk's /init instead of mounting the system partition itself.  We mount that system
 * partition (the slot lk boots, by its PARTNAME) read-only, lay a few files from RAM over it with bind mounts, and
 * hand over to the stock /init on it: the stock OS, with root adb.
 *
 * The overlay, as upstream's scripts/mkbootroot.py makes it for the Echo Shows:
 *   /default.prop      ro.secure=0, ro.adb.secure=0, ro.debuggable=1, persist.sys.usb.config=mtp,adb
 *   /init.fosflags.sh  adb on, without authentication; Ethernet up at a fixed address; diagnostics
 *   /sbin/adbd         a userdebug adbd (Google's Android 7.1.1 emulator image's, as on the Shows)
 *   /sepolicy          the stock policy with every domain permissive (tether/sepolicy-dev.rules)
 * and for sendspin-link (the Link as a Sendspin player and line-in source; this repository):
 *   /oem               a tmpfs (an empty, unused mount point on this system) with the daemon and its start script
 *   /system/etc/init/fosflags.rc   the stock service plus "sendspin-link" (class late_start)
 *   /init.zygote32.rc  zygote disabled: none of Amazon's framework (Alexa) starts, nothing else wants the audio
 * Progress goes to the kernel log ("stage0:").  This kernel has no devtmpfs (ueventd makes the nodes later): /dev is
 * a tmpfs here with the few nodes we need made by hand from sysfs.  Built static with the NDK. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <time.h>
#include <signal.h>
#include <sys/syscall.h>
#include <linux/reboot.h>
#include <sys/prctl.h>

/* Diagnostics (no console on this device): every line is also kept here and written to the unused tail of the swdl
 * partition (beyond our boot image), where a BROM session can read it back:
 *   SWDL + 0x1F00000 (31 MB): "STAGE0LOG\n" + stage0's own lines (on failure, and just before the hand-over)
 *   SWDL + 0x1E00000 (30 MB): "KMSGLOG\n" + the kernel log, stock init included, copied by a child for ~4 min
 * A failure reboots into lk's fastboot ("bootloader"), which shows on USB at once. */
#define LOG_OFF  0x1F00000LL
#define KMSG_OFF 0x1E00000LL
#define KMSG_MAX 0x100000
static char logbuf[32768] = "STAGE0LOG\n";
static size_t logn = 10;
static int swdl_fd = -1;

static void klog(const char *fmt, ...)
{
    char buf[256];
    int n = snprintf(buf, sizeof buf, "<6>stage0: ");
    va_list ap; va_start(ap, fmt); n += vsnprintf(buf + n, sizeof buf - n, fmt, ap); va_end(ap);
    if (n >= (int)sizeof buf - 1) n = sizeof buf - 2;
    buf[n++] = '\n';
    int fd = open("/dev/kmsg", O_WRONLY);
    if (fd >= 0) { (void)!write(fd, buf, n); close(fd); }
    if (logn + n - 3 < sizeof logbuf) { memcpy(logbuf + logn, buf + 3, n - 3); logn += n - 3; }
}

static void dump_log(void)
{
    if (swdl_fd < 0) return;
    char pad[512] = { 0 };
    (void)!pwrite(swdl_fd, logbuf, logn, LOG_OFF);
    (void)!pwrite(swdl_fd, pad, sizeof pad, LOG_OFF + logn);
    fsync(swdl_fd);
}

static void fail(const char *what)
{
    klog("FAILED: %s (errno %d %s): rebooting to fastboot", what, errno, strerror(errno));
    dump_log(); sync(); sleep(1);
#ifndef TEST_NO_REBOOT          /* host tests under qemu build with -DTEST_NO_REBOOT */
    syscall(__NR_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_RESTART2, "bootloader");
#endif
    for (;;) pause();
}

/* the kernel log, record by record, into swdl's tail: for as long as the hand-over and stock init take */
static void kmsg_copier(int kfd)
{
    static char rec[2048];
    long long off = KMSG_OFF;
    (void)!pwrite(swdl_fd, "KMSGLOG\n", 8, off); off += 8;
    time_t until = time(NULL) + 240;
    while (time(NULL) < until && off < KMSG_OFF + KMSG_MAX - (long long)sizeof rec) {
        ssize_t n = read(kfd, rec, sizeof rec);
        if (n < 0) { if (errno == EPIPE || errno == EINTR) continue; break; }
        (void)!pwrite(swdl_fd, rec, n, off); off += n;
        if ((off & 0x3fff) < (long long)n) fsync(swdl_fd);
    }
    char pad[512] = { 0 }; (void)!pwrite(swdl_fd, pad, sizeof pad, off);
    fsync(swdl_fd); _exit(0);
}

static int read_file(const char *path, char *buf, size_t sz)
{
    int fd = open(path, O_RDONLY); if (fd < 0) return -1;
    ssize_t n, t = 0;
    while (t < (ssize_t)sz - 1 && (n = read(fd, buf + t, sz - 1 - t)) > 0) t += n;
    close(fd); buf[t] = 0; return (int)t;
}

static int write_file(const char *path, const char *data, size_t len, mode_t mode)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode); if (fd < 0) return -1;
    int ok = write(fd, data, len) == (ssize_t)len; fchmod(fd, mode); close(fd); return ok ? 0 : -1;
}

/* /sys/class/block/<dev>/uevent with PARTNAME=<name>: its DEVNAME */
static int find_part(const char *name, char *dev, size_t sz)
{
    DIR *d = opendir("/sys/class/block"); struct dirent *e; char path[256], buf[512], want[64];
    if (!d) return -1;
    snprintf(want, sizeof want, "PARTNAME=%s\n", name);
    while ((e = readdir(d))) {
        snprintf(path, sizeof path, "/sys/class/block/%s/uevent", e->d_name);
        if (read_file(path, buf, sizeof buf) <= 0 || !strstr(buf, want)) continue;
        char *dn = strstr(buf, "DEVNAME=");
        if (!dn) continue;
        dn += 8; dn[strcspn(dn, "\n")] = 0;
        snprintf(dev, sz, "/dev/%s", dn);
        unsigned maj, min; char devfile[256], mm[32];
        snprintf(devfile, sizeof devfile, "/sys/class/block/%s/dev", e->d_name);
        if (read_file(devfile, mm, sizeof mm) > 0 && sscanf(mm, "%u:%u", &maj, &min) == 2)
            mknod(dev, S_IFBLK | 0600, makedev(maj, min));
        closedir(d); return 0;
    }
    closedir(d); return -1;
}

/* default.prop: the stock one with these lines changed (each must be there) */
static int make_props(const char *src, const char *dst)
{
    static const char *const from[] = { "ro.adb.secure=1", "ro.secure=1", "ro.debuggable=0", "persist.sys.usb.config=none" };
    static const char *const to[]   = { "ro.adb.secure=0", "ro.secure=0", "ro.debuggable=1", "persist.sys.usb.config=mtp,adb" };
    static char in[16384], out[17000];
    if (read_file(src, in, sizeof in) <= 0) return -1;
    size_t o = 0; int done = 0;
    for (char *line = in, *nl; *line; line = nl) {
        nl = strchr(line, '\n'); size_t len = nl ? (size_t)(nl - line) : strlen(line); nl = nl ? nl + 1 : line + len;
        const char *put = NULL;
        for (unsigned i = 0; i < 4; i++) if (len == strlen(from[i]) && !strncmp(line, from[i], len)) { put = to[i]; done++; }
        if (put) o += snprintf(out + o, sizeof out - o, "%s\n", put);
        else { memcpy(out + o, line, len); o += len; out[o++] = '\n'; }
    }
    if (done != 4) klog("default.prop: %d of 4 lines found", done);
    return write_file(dst, out, o, 0644);
}

static int copy_file(const char *src, const char *dst, mode_t mode)
{
    int in = open(src, O_RDONLY), out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, mode); char buf[65536]; ssize_t n;
    if (in < 0 || out < 0) { if (in >= 0) close(in); if (out >= 0) close(out); return -1; }
    while ((n = read(in, buf, sizeof buf)) > 0) if (write(out, buf, n) != n) { n = -1; break; }
    fchmod(out, mode); close(in); close(out); return n < 0 ? -1 : 0;
}

static void bind(const char *src, const char *dst)
{
    if (mount(src, dst, NULL, MS_BIND, NULL)) klog("bind %s -> %s: %s", src, dst, strerror(errno));
    else klog("bind %s -> %s", src, dst);
}

static const char FOSFLAGS[] =
    "#!/system/bin/sh\n"
    "# sendspin-link tethered boot, Fire OS (rescue) mode: adb on, without authentication; Ethernet up\n"
    "PATH=/sbin:/system/sbin:/system/bin:/system/xbin\n"
    "echo 'fosflags: overlay script started' > /dev/kmsg\n"
    "setprop persist.sys.usb.config mtp,adb\n"
    "setprop amazon.fos_flags.noadbauth 1\n"
    "setprop sys.usb.config mtp,adb\n"          /* USB adb now, whatever was stored */
    "setprop service.adb.tcp.port 5555\n"       /* and over the network */
    "setprop device.ethernet.enabled 1\n"       /* ethernet.rc: eth0 up (stock keeps it down) */
    "setprop ctl.start adbd\n"
    /* Without Amazon's framework nothing runs DHCP on eth0 (seen: link up, nothing sent); the firmware's own dhcpcd,
     * a few tries while the link comes up.  USB adb works either way */
    "for i in 1 2 3 4 5 6; do\n"
    "  ifconfig eth0 up\n"
    "  dhcpcd -q -t 10 eth0 > /dev/kmsg 2>&1 && break\n"
    "  sleep 5\n"
    "done\n"
    /* diagnostics: a dump into swdl + 28 MiB (below the kernel log at 30 MiB), readable from the partition later.
     * Inline, not in the background: init kills a service's process group when it exits */
    "D=/dev/fosdiag.txt\n"
    "{ echo DIAGLOG; date; id; getenforce\n"
    "  echo '== getprop'; getprop\n"
    "  echo '== ifconfig'; ifconfig -a; ip addr; ip route\n"
    "  echo '== ps'; ps -A 2>/dev/null || ps\n"
    "  echo '== netstat'; netstat -ln 2>/dev/null\n"
    "  echo '== usb'; ls /config/usb_gadget/g1 /sys/class/android_usb/android0 2>&1; cat /sys/class/android_usb/android0/functions /sys/class/android_usb/android0/state 2>&1; ls -la /dev/usb-ffs/adb 2>&1\n"
    "  echo '== avc'; dmesg 2>/dev/null | grep -i avc | tail -n 100\n"
    "  echo '== logcat'; logcat -d -v time -b all 2>&1 | tail -n 4000\n"
    "  echo DIAGEND; } > $D 2>&1\n"
    "dd if=$D of=/dev/block/mmcblk0p12 bs=4096 seek=7168 count=512 conv=notrunc > /dev/kmsg 2>&1\n"
    "echo \"fosflags: diag written rc=$?\" > /dev/kmsg\n";

/* the daemon's start script (init service sendspin-link, restarted by init when it ends) */
static const char SSL_SH[] =
    "#!/system/bin/sh\n"
    "# sendspin-link, tethered boot (stage0): Sendspin player + line-in source; state in /data/local/sendspin-link\n"
    "PATH=/sbin:/system/sbin:/system/bin:/system/xbin\n"
    "S=/data/local/sendspin-link\n"
    "mkdir -p $S && chmod 700 $S\n"
    "B=/oem/sendspin-link\n"
    "[ -x $S/sendspin-link ] && B=$S/sendspin-link       # a build pushed over adb wins over the image's\n"
    "setprop ctl.stop ledcontroller                       # its boot animation never ends without the framework\n"
    "pkill link-leds                                      # our boot animation (stage0's child); the daemon plays ready\n"
    "setprop ctl.start mdnsd                              # _sendspin._tcp (no avahi in this firmware)\n"
    "L=$S/log\n"
    "[ -f $L ] && [ $(stat -c %s $L) -gt 1048576 ] && mv $L $L.1\n"
    "echo \"=== start $(date)\" >> $L\n"
    "exec $B -n \"Echo Link\" -d $S >> $L 2>&1\n";

/* the stock fosflags service, and ours beside it */
static const char FOSFLAGS_RC[] =
    "service fosflags /init.fosflags.sh\n"
    "    class core\n"
    "    oneshot\n"
    "    seclabel u:r:fosflags:s0\n"
    "\n"
    "service sendspin-link /system/bin/sh /oem/sendspin-link.sh\n"
    "    class late_start\n"
    "    user root\n"
    "    seclabel u:r:su:s0\n"

    "\n"
    "on property:init.svc.ledcontroller=running\n"
    "    stop ledcontroller\n";

/* a copy of an rc file with "    disabled" after its service line (zygote: started by nothing then) */
static int rc_disabled(const char *src, const char *dst)
{
    static char in[8192], out[8300];
    int n = read_file(src, in, sizeof in);
    if (n <= 0) return -1;
    char *nl = strchr(in, '\n');
    if (!nl || strncmp(in, "service ", 8)) return -1;
    size_t head = (size_t)(nl - in) + 1, o = 0;
    memcpy(out, in, head); o = head;
    o += snprintf(out + o, sizeof out - o, "    disabled\n");
    memcpy(out + o, in + head, n - head); o += n - head;
    return write_file(dst, out, o, 0644);
}

/* --- the boot animation: a child stage0 forks just before it hands over to init (an "on init" service never ran:
 * this firmware's init parses /system/etc/init only at ~6 s, after "on init"), named "link-leds", the LED file open
 * before /sys goes.  A comet of light chases round the ten white LEDs
 * around the knob with a fading tail while the action button breathes; shows that the tethered image is the one
 * booting (stock's animation is ledcontroller's, stopped as it starts: fosflags.rc).  sendspin-link's start script
 * ends it ("pkill link-leds") and the daemon plays its own "ready".  Still running after 3 min (no daemon): a slow amber
 * pulse on the button alone. */
static volatile sig_atomic_t leds_quit;
static void leds_term(int s) { (void)s; leds_quit = 1; }

static int leds_fd = -1;

static void leds_frame(const unsigned char *b)
{
    char buf[64]; int n = snprintf(buf, sizeof buf, "solid ");
    for (int i = 0; i < 13; i++) n += snprintf(buf + n, sizeof buf - n, "%02x", b[i]);
    if (leds_fd >= 0) (void)!pwrite(leds_fd, buf, n, 0);     /* sysfs: each write at offset 0 is one command */
}

static int leds_main(void)
{
    /* the white LEDs are scaled by the AW9120's global brightness, 0 until Amazon's LED HAL sets it (ledcontroller,
     * ~9 s into the boot: libled_hal.so PksLedDevice::setBrightness); the button's colours are not */
    int bfd = open("/sys/class/leds/aw9120_led/brightness", O_WRONLY | O_CLOEXEC);
    if (bfd >= 0) { (void)!write(bfd, "100", 3); close(bfd); }
    signal(SIGTERM, leds_term); signal(SIGINT, leds_term);
    prctl(PR_SET_NAME, "link-leds", 0, 0, 0);
    static const unsigned char tail[5] = { 0xff, 0x70, 0x30, 0x10, 0x04 };
    struct timespec t0, now; clock_gettime(CLOCK_MONOTONIC, &t0);
    while (!leds_quit) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        long ms = (now.tv_sec - t0.tv_sec) * 1000 + (now.tv_nsec - t0.tv_nsec) / 1000000;
        unsigned char b[13] = { 0 };
        if (ms < 180000) {
            /* clockwise round the ring: the driver's LEDs 0..9 sit at 5, 3, 2, 1, 11, 10, 9, 8, 7, 4 o'clock */
            static const int ring[10] = { 8, 7, 6, 5, 4, 3, 2, 1, 9, 0 };    /* 7, 8, 9, 10, 11, 1, 2, 3, 4, 5 */
            int head = (int)(ms % 900) / 90;                     /* one turn in 0.9 s */
            for (int k = 0; k < 5; k++) b[3 + ring[(head - k + 10) % 10]] = tail[k];
            /* the button breathes, 2 s a breath: bytes 0..2 (the driver's B, R, G) as a teal */
            long ph = ms % 2000; int lvl = (int)(ph < 1000 ? ph : 2000 - ph) * 0x50 / 1000;
            b[0] = (unsigned char)lvl; b[2] = (unsigned char)lvl;
        } else {                                                 /* no daemon after 3 min: amber, slowly */
            long ph = ms % 4000; int lvl = (int)(ph < 2000 ? ph : 4000 - ph) * 0x40 / 2000;
            b[1] = (unsigned char)lvl; b[2] = (unsigned char)(lvl / 3);
        }
        leds_frame(b);
        usleep(33000);
    }
    return 0;
}

/* the kernel log copier and the boot animation (children that outlive the hand-over), then the switch to <root> and
 * <init> on it */
static void hand_over(const char *root, const char *init, const char *what)
{
    char path[128]; struct stat st;
    snprintf(path, sizeof path, "%s%s", root, init);
    if (lstat(path, &st)) fail(path);
    klog("%s: mode %o size %lld", path, st.st_mode, (long long)st.st_size);
    int kfd = open("/dev/kmsg", O_RDONLY | O_CLOEXEC);
    if (kfd >= 0 && swdl_fd >= 0) {
        pid_t c = fork();
        if (c == 0) kmsg_copier(kfd);
        klog("kmsg copier pid %d", c);
    }
    if (kfd >= 0) close(kfd);       /* the child's; nothing of ours goes on into init (zygote aborts on stray fds) */
    leds_fd = open("/sys/class/leds/aw9120_led/echoux", O_WRONLY | O_CLOEXEC);
    if (leds_fd >= 0) {
        pid_t c = fork();
        if (c == 0) _exit(leds_main());
        klog("boot animation pid %d", c);
        close(leds_fd); leds_fd = -1;
    }
    umount2("/proc", MNT_DETACH); umount2("/sys", MNT_DETACH);
    klog("handing over to %s", what);
    dump_log();
    umount2("/dev", MNT_DETACH);
    if (chdir(root) || mount(".", "/", NULL, MS_MOVE, NULL) || chroot(".") || chdir("/")) fail("switch root");
    char *const init_argv[] = { (char *)init, NULL };
    execv(init, init_argv);
    fail("exec init");
}

/* Linux (sendspin-link's Alpine, ../../linux) from userdata, when it is there, not switched off
 * (/data/sendspin-linux/android) and not three failed boots in a row (/data/sendspin-linux/boots, raised here, set
 * back to 0 by the Linux boot once the network and the daemon are up): then the rooted Fire OS boots instead, with
 * adb, to look at what went wrong.  1: Linux, with userdata mounted at /data; 0: Fire OS, nothing left mounted. */
#define LX "/data/sendspin-linux"
static int linux_wanted(void)
{
    char ud[64] = "", buf[32] = "";
    for (int i = 0; i < 100 && find_part("userdata", ud, sizeof ud); i++) usleep(100000);
    if (!*ud) { klog("no userdata partition: Fire OS"); return 0; }
    mkdir("/data", 0755);
    if (mount(ud, "/data", "ext4", MS_NOATIME, "")) { klog("mount userdata %s: %s: Fire OS", ud, strerror(errno)); return 0; }
    struct stat st;
    int ok = 1;
    if (stat(LX "/root/bin/busybox", &st)) { klog("no Linux in " LX "/root: Fire OS"); ok = 0; }
    else if (!stat(LX "/android", &st)) { klog(LX "/android: Fire OS"); ok = 0; }
    else {
        int boots = read_file(LX "/boots", buf, sizeof buf) > 0 ? atoi(buf) : 0;
        if (boots >= 3) { klog("Linux did not come up %d times: Fire OS (rm " LX "/boots to try again)", boots); ok = 0; }
        else {
            snprintf(buf, sizeof buf, "%d\n", boots + 1);
            int fd = open(LX "/boots", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
            if (fd >= 0) { (void)!write(fd, buf, strlen(buf)); fsync(fd); close(fd); }
            klog("Linux: boot %d of 3 before Fire OS takes over", boots + 1);
        }
    }
    if (!ok) umount2("/data", 0);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "leds")) {    /* by hand, for a look: link-leds leds */
        leds_fd = open("/sys/class/leds/aw9120_led/echoux", O_WRONLY | O_CLOEXEC);
        return leds_main();
    }
    char cmd[2048] = "", slot[8] = "", part[32], dev[64] = "";
    mkdir("/dev", 0755); mkdir("/proc", 0755); mkdir("/sys", 0755);
    mount("tmpfs", "/dev", "tmpfs", 0, "mode=0755");
    mknod("/dev/kmsg", S_IFCHR | 0600, makedev(1, 11));
    mknod("/dev/null", S_IFCHR | 0666, makedev(1, 3));
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    klog("started");
    {   char sd[64] = "";
        for (int i = 0; i < 50 && find_part("swdl", sd, sizeof sd); i++) usleep(100000);
        if (*sd) swdl_fd = open(sd, O_RDWR | O_SYNC | O_CLOEXEC);   /* never into init: zygote aborts on an inherited block device (2026-12-09) */
        klog("diagnostics: swdl %s fd %d", *sd ? sd : "(none)", swdl_fd);
    }

    if (linux_wanted()) {
        mkdir("/newroot", 0755);
        if (mount(LX "/root", "/newroot", NULL, MS_BIND, NULL)) {
            klog("bind the Linux root: %s: Fire OS", strerror(errno));
            umount2("/data", 0);
        } else if (mount("/data", "/newroot/data", NULL, MS_MOVE, NULL)) {
            klog("move /data into the Linux root: %s: Fire OS", strerror(errno));
            umount2("/newroot", 0); umount2("/data", 0);
        } else hand_over("/newroot", "/sbin/init", "Linux (busybox init)");
    }

    read_file("/proc/cmdline", cmd, sizeof cmd);
    char *s = strstr(cmd, "androidboot.slot_suffix=");
    if (s) { s += 24; snprintf(slot, sizeof slot, "%.*s", (int)strcspn(s, " \n"), s); }
    if (!*slot) snprintf(slot, sizeof slot, "_b");    /* this unit's active slot; lk passes it in any case */
    snprintf(part, sizeof part, "system%s", slot);

    for (int i = 0; i < 100 && find_part(part, dev, sizeof dev); i++) usleep(100000);   /* the eMMC can be late */
    if (!*dev) { errno = ENOENT; fail(part); }
    klog("system: %s (%s)", part, dev);

    mkdir("/sysroot", 0755);
    if (mount(dev, "/sysroot", "ext4", MS_RDONLY, NULL)) fail("mount system");
    klog("mounted %s on /sysroot", dev);

    mkdir("/ovl", 0755);
    mount("tmpfs", "/ovl", "tmpfs", 0, "mode=0755");
    if (make_props("/sysroot/default.prop", "/ovl/default.prop") == 0) bind("/ovl/default.prop", "/sysroot/default.prop");
    if (write_file("/ovl/init.fosflags.sh", FOSFLAGS, sizeof FOSFLAGS - 1, 0750) == 0) bind("/ovl/init.fosflags.sh", "/sysroot/init.fosflags.sh");
    if (copy_file("/adbd", "/ovl/adbd", 0750) == 0) bind("/ovl/adbd", "/sysroot/sbin/adbd");
    /* this user build's init enforces SELinux whatever the command line says: the stock policy plus
     * tether/sepolicy-dev.rules (root adb into su; adbd, su, fosflags permissive), loaded by init from /sepolicy */
    if (copy_file("/sepolicy.dev", "/ovl/sepolicy", 0644) == 0) bind("/ovl/sepolicy", "/sysroot/sepolicy");

    /* sendspin-link */
    if (mount("tmpfs", "/sysroot/oem", "tmpfs", 0, "mode=0755")) klog("tmpfs on /oem: %s", strerror(errno));
    else {
        if (copy_file("/sendspin-link", "/sysroot/oem/sendspin-link", 0755)) klog("copy sendspin-link: %s", strerror(errno));
        write_file("/sysroot/oem/sendspin-link.sh", SSL_SH, sizeof SSL_SH - 1, 0755);
        klog("/oem: sendspin-link and its start script");
    }
    if (write_file("/ovl/fosflags.rc", FOSFLAGS_RC, sizeof FOSFLAGS_RC - 1, 0644) == 0)
        bind("/ovl/fosflags.rc", "/sysroot/system/etc/init/fosflags.rc");
    if (rc_disabled("/sysroot/init.zygote32.rc", "/ovl/init.zygote32.rc") == 0)
        bind("/ovl/init.zygote32.rc", "/sysroot/init.zygote32.rc");
    else klog("init.zygote32.rc not as expected: zygote stays");

    hand_over("/sysroot", "/init", "the stock /init");
}
