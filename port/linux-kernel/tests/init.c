/* /init for speakup_clarus tests: runs /script, a line at a time:
     load PATH [PARAMS]   finit_module (compressed modules too)
     write PATH TEXT      writes TEXT (the rest of the line; \n a newline, \xHH a byte) to PATH
     cat PATH             prints PATH
     sleep MS             waits
     mark LABEL           prints LABEL with the time since boot, to place it in the recording
     repeat N             runs the lines up to `end` N times
     parallel N           runs the lines up to `end` in N processes at once, and waits for them
     end
     unload NAME          delete_module
     random PATH N        writes N bytes from a fixed pseudo-random sequence to PATH (one write)
     fail-thread NAME     makes the kernel thread NAME fail its allocations (fault injection:
                          /proc/PID/make-it-fail), so that failslab and fail_page_alloc pick it
   and powers off at the end. Everything it does is printed on the console. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/wait.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static void unescape(char *s)
{
    char *o = s;
    for (; *s; s++) {
        if (s[0] == '\\' && s[1] == 'n') { *o++ = '\n'; s++; }
        else if (s[0] == '\\' && s[1] == 'x' && s[2] && s[3]) {
            char hex[3] = { s[2], s[3], 0 };
            *o++ = (char)strtol(hex, NULL, 16);
            s += 3;
        } else *o++ = *s;
    }
    *o = 0;
}

static char lines[4096][512];
static int nlines;

static void run(int from, int to);

static void one(int i, int *next)
{
    char line[512], *cmd, *arg, *rest;
    strcpy(line, lines[i]);
    cmd = strtok_r(line, " ", &rest);
    *next = i + 1;
    if (!cmd || cmd[0] == '#') return;
    if (!strcmp(cmd, "repeat")) {
        int n = atoi(rest), depth = 0, j;
        for (j = i + 1; j < nlines; j++) {
            if (!strncmp(lines[j], "repeat", 6) || !strncmp(lines[j], "parallel", 8)) depth++;
            else if (!strncmp(lines[j], "end", 3) && depth-- == 0) break;
        }
        for (int k = 0; k < n; k++) run(i + 1, j);
        *next = j + 1;
        return;
    }
    if (!strcmp(cmd, "parallel")) {
        int n = atoi(rest), depth = 0, j;
        for (j = i + 1; j < nlines; j++) {
            if (!strncmp(lines[j], "repeat", 6) || !strncmp(lines[j], "parallel", 8)) depth++;
            else if (!strncmp(lines[j], "end", 3) && depth-- == 0) break;
        }
        for (int k = 0; k < n; k++)
            if (fork() == 0) { srand(k + 1); run(i + 1, j); _exit(0); }
        while (wait(NULL) > 0)
            ;
        *next = j + 1;
        return;
    }
    if (!strcmp(cmd, "end")) return;
    if (!strcmp(cmd, "sleep")) {
        /* On i386 musl's usleep can get ENOSYS without COMPAT_32BIT_TIME.
           poll takes milliseconds directly and needs no time32 syscall. */
        char *end;
        errno = 0;
        long ms = strtol(rest, &end, 10);
        if (errno || end == rest || *end || ms < 0 || ms > INT_MAX) {
            dprintf(1, "init: sleep failed: invalid delay %s\n", rest);
            return;
        }
        int rc;
        do {
            rc = poll(NULL, 0, (int)ms);
        } while (rc < 0 && errno == EINTR);
        if (rc < 0) dprintf(1, "init: sleep failed: %s\n", strerror(errno));
        return;
    }
    if (!strcmp(cmd, "mark")) { dprintf(1, "init: mark %s at %.3f\n", rest, now()); return; }
    arg = strtok_r(NULL, " ", &rest);
    if (!arg) return;
    if (!strcmp(cmd, "load")) {
        int fd = open(arg, O_RDONLY);
        int flags = strstr(arg, ".zst") || strstr(arg, ".xz") ? 4 : 0;
        long rc = syscall(SYS_finit_module, fd, rest ? rest : "", flags);
        dprintf(1, "init: load %s: %s\n", arg, rc == 0 ? "ok" : strerror(errno));
        close(fd);
    } else if (!strcmp(cmd, "unload")) {
        long rc = syscall(SYS_delete_module, arg, O_NONBLOCK);
        dprintf(1, "init: unload %s: %s\n", arg, rc == 0 ? "ok" : strerror(errno));
    } else if (!strcmp(cmd, "random")) {
        static unsigned int seed = 12345;
        int n = rest ? atoi(rest) : 0;
        char *b = malloc(n > 0 ? n : 1);
        for (int k = 0; k < n; k++) { seed = seed * 1103515245u + 12345u; b[k] = (char)(seed >> 16); }
        int fd = open(arg, O_WRONLY);
        ssize_t w = fd >= 0 ? write(fd, b, n) : -1;
        dprintf(1, "init: random %s %d: %s\n", arg, n, w >= 0 ? "ok" : strerror(errno));
        if (fd >= 0) close(fd);
        free(b);
    } else if (!strcmp(cmd, "fail-thread")) {
        DIR *d = opendir("/proc");
        struct dirent *e;
        int found = 0;
        while (d && (e = readdir(d)) != NULL) {
            char path[300], name[64] = "";
            snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
            int fd = open(path, O_RDONLY);
            if (fd < 0) continue;
            ssize_t n = read(fd, name, sizeof name - 1);
            close(fd);
            if (n > 0) name[n - (name[n - 1] == '\n')] = 0;
            if (strcmp(name, arg)) continue;
            snprintf(path, sizeof path, "/proc/%s/make-it-fail", e->d_name);
            fd = open(path, O_WRONLY);
            if (fd >= 0 && write(fd, "1", 1) == 1) found++;
            if (fd >= 0) close(fd);
        }
        if (d) closedir(d);
        dprintf(1, "init: fail-thread %s: %d\n", arg, found);
    } else if (!strcmp(cmd, "write")) {
        char text[512] = "";
        if (rest) { strcpy(text, rest); unescape(text); }
        int fd = open(arg, O_WRONLY);
        ssize_t n = fd >= 0 ? write(fd, text, strlen(text)) : -1;
        dprintf(1, "init: write %s: %s\n", arg, n >= 0 ? "ok" : strerror(errno));
        if (fd >= 0) close(fd);
    } else if (!strcmp(cmd, "cat")) {
        char b[4096];
        int fd = open(arg, O_RDONLY);
        ssize_t n = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
        b[n > 0 ? n : 0] = 0;
        dprintf(1, "init: cat %s:\n%s%s", arg, n >= 0 ? b : strerror(errno), n >= 0 ? "" : "\n");
        if (fd >= 0) close(fd);
    }
}

static void run(int from, int to)
{
    for (int i = from; i < to;) { int next; one(i, &next); i = next; }
}

int main(void)
{
    FILE *f;
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("debugfs", "/sys/kernel/debug", "debugfs", 0, NULL);
    if ((f = fopen("/script", "r")) != NULL) {
        while (nlines < 4096 && fgets(lines[nlines], sizeof lines[0], f)) {
            lines[nlines][strcspn(lines[nlines], "\n")] = 0;
            nlines++;
        }
        fclose(f);
    }
    run(0, nlines);
    dprintf(1, "init: done at %.3f\n", now());
    sync();
    reboot(RB_POWER_OFF);
    return 0;
}
