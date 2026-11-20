/* v7.c - the Seventh Edition system-call layer for lifted V7/x86 programs.
 *
 * Each V7 process is one host process (Linux/POSIX). Its 4 MB address space
 * (text at 0, data after it, stack below USTK = 0x400000, as in
 * usr/sys/h/param.h) is a private host mapping, so the host's fork() copies it
 * exactly as V7's newproc did. `int $0x30` in the lifted libc stubs lands in
 * recomp_int, which reads the arguments from the guest stack the way trap.c
 * does (esp + 4 on) and answers in eax/edx with CF for an error.
 *
 * The file system is a host directory (V7ROOT) holding the distribution's
 * root. Directories read as V7 16-byte entries (usr/sys/h/dir.h), stat
 * answers in V7's struct stat. exec runs the host build of the program's lift,
 * found by the a.out's FNV-1a hash in V7BIN.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/times.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#include "recomp_types.h"
#include "v7.h"

/* ---- CPU state the lifted code links against ---------------------------- */
uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
double   g_st[8];
int      g_fp_top;
uint16_t g_fpu_cw = 0x037F;
uint64_t g_mm[8];
xmm_t    g_xmm[8];
uint32_t g_mxcsr = 0x1F80;
uint16_t g_seg_cs, g_seg_ds, g_seg_es, g_seg_fs, g_seg_gs, g_seg_ss;
uint32_t g_fs_base, g_gs_base, g_es_base;
ptrdiff_t g_mem_base;
uint32_t g_cur_func;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE];
uint32_t g_icall_trace_idx, g_icall_count;

extern const uint32_t v7_entry, v7_brk, v7_image_size;
extern const unsigned char v7_image[];
extern const char v7_sha1[];

#define USTK   0x400000u
#define NSIG   17

static const char *root, *bindir;
static size_t rootlen;
static int trace;

/* ---- dispatch ------------------------------------------------------------ */
recomp_func_t recomp_lookup(uint32_t va) {
    uint32_t lo = 0, hi = recomp_dispatch_count;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2, a = recomp_dispatch_table[mid].address;
        if (a == va) return recomp_dispatch_table[mid].func;
        if (a < va) lo = mid + 1; else hi = mid;
    }
    return NULL;
}
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }

/* Lifted code reached an address with no lifted function: record it as a
 * seed for the next lift (tools/lift_aout.py reads work/seeds) and stop. */
void v7_unlifted(uint32_t va) {
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s/../seeds", bindir);
    mkdir(p, 0777);
    snprintf(p, sizeof p, "%s/../seeds/%s.txt", bindir, v7_sha1);
    FILE *f = fopen(p, "a");
    if (f) { fprintf(f, "%x\n", va); fclose(f); }
    fprintf(stderr, "v7: no lifted code at 0x%08X (from 0x%08X) in %s; seed recorded\n", va, g_cur_func, v7_sha1);
    _exit(126);
}
recomp_func_t recomp_lookup_import(uint32_t va) {
    if (va == RECOMP_RETADDR) return NULL;
    v7_unlifted(va);
    return NULL;
}
void recomp_dump_trace(const char *why) { (void)why; }

/* ---- setjmp / longjmp ---------------------------------------------------- */
static struct { uint32_t guest; jmp_buf jb; } jbs[64];
static int njbs;

jmp_buf *v7_jb(uint32_t guest) {
    for (int i = 0; i < njbs; i++) if (jbs[i].guest == guest) return &jbs[i].jb;
    if (njbs == 64) { fprintf(stderr, "v7: too many jmp_bufs\n"); _exit(125); }
    jbs[njbs].guest = guest;
    return &jbs[njbs++].jb;
}

void v7_longjmp(void) {
    /* longjmp(a, v): what usr/src/libc/gen/setjmp.s does, then the `ret`
     * that returns from setjmp a second time. */
    uint32_t a = MEM32(g_esp), v = MEM32(g_esp + 4);
    g_ebx = MEM32(a + 0x14); g_esi = MEM32(a + 0x10); g_edi = MEM32(a + 0xC);
    g_ebp = MEM32(a + 8);    g_esp = MEM32(a + 4) + 4;
    g_eax = v ? v : 1;
    for (int i = 0; i < njbs; i++) if (jbs[i].guest == a) longjmp(jbs[i].jb, 1);
    fprintf(stderr, "v7: longjmp to a buffer setjmp never filled (0x%08X)\n", a);
    _exit(125);
}

/* ---- guest memory helpers ------------------------------------------------ */
static char *gstr(uint32_t va) { return (char *)ADDR(va); }

/* A guest path as a host path under V7ROOT. A path that resolves above the
 * root is the root, as `cd /..` is on V7. The special files the programs use
 * are the host's. */
static const char *hpath(uint32_t va, char *out) {
    const char *p = gstr(va);
    if (!strcmp(p, "/dev/null")) return "/dev/null";
    if (!strncmp(p, "/dev/tty", 8) || !strcmp(p, "/dev/console")) return "/dev/tty";
    if (p[0] == '/') snprintf(out, PATH_MAX, "%s%s", root, p);
    else snprintf(out, PATH_MAX, "%s", p);
    char r[PATH_MAX];
    if (strstr(p, "..") && realpath(out, r) && (strncmp(r, root, rootlen) || (r[rootlen] && r[rootlen] != '/')))
        snprintf(out, PATH_MAX, "%s", root);
    return out;
}

/* V7 errno values are the classic ones (usr/include/errno.h), which Linux
 * kept for 1..34. */
static int v7err(int e) { return e >= 1 && e <= 34 ? e : 22; }

/* V7 signal numbers to the host's and back. Most match; EMT, BUS and SYS
 * moved. */
static const int v7_to_host[NSIG] = { 0, SIGHUP, SIGINT, SIGQUIT, SIGILL, SIGTRAP, SIGABRT, SIGUSR1, SIGFPE,
                                      SIGKILL, SIGBUS, SIGSEGV, SIGSYS, SIGPIPE, SIGALRM, SIGTERM, SIGUSR2 };
static int host_to_v7(int s) {
    for (int i = 1; i < NSIG; i++) if (v7_to_host[i] == s) return i;
    return s & 0177;
}

/* ---- directories as V7 files ---------------------------------------------- */
struct vdir { char *buf; uint32_t len, off; };
static struct vdir *dirs[64];

static uint16_t ino16(ino_t i) { uint16_t v = (uint16_t)(i ^ (i >> 16) ^ (i >> 32)); return v ? v : 1; }

static int is_root(const char *dir) {
    char r[PATH_MAX];
    return realpath(dir, r) && !strcmp(r, root);
}

static void add_ent(struct vdir *v, uint32_t *cap, uint16_t ino, const char *name) {
    if (v->len + 16 > *cap) v->buf = realloc(v->buf, *cap *= 2);
    char *ent = v->buf + v->len;
    memset(ent, 0, 16);
    memcpy(ent, &ino, 2);
    strncpy(ent + 2, name, 14);
    v->len += 16;
}

/* The directory as V7 stores it: "." and ".." first, then 16-byte entries.
 * At the root ".." is the root itself. */
static struct vdir *read_dir(int fd, const char *path) {
    DIR *d = fdopendir(dup(fd));
    if (!d) return NULL;
    struct vdir *v = calloc(1, sizeof *v);
    uint32_t cap = 1024;
    v->buf = malloc(cap);
    struct stat dot, up;
    fstat(fd, &dot);
    add_ent(v, &cap, ino16(dot.st_ino), ".");
    add_ent(v, &cap, is_root(path) || fstatat(fd, "..", &up, 0) ? ino16(dot.st_ino) : ino16(up.st_ino), "..");
    for (struct dirent *e; (e = readdir(d));) {
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) > 14) continue;
        add_ent(v, &cap, fstatat(fd, e->d_name, &st, 0) ? ino16(e->d_ino) : ino16(st.st_ino), e->d_name);
    }
    closedir(d);
    return v;
}

/* ---- struct stat (usr/include/sys/stat.h, i386 alignment) ----------------- */
static void put_stat(uint32_t va, const struct stat *s) {
    uint8_t *p = (uint8_t *)ADDR(va);
    int16_t dev = (int16_t)s->st_dev;
    uint16_t ino = ino16(s->st_ino);
    uint16_t mode = (uint16_t)(s->st_mode & 0177777);
    int16_t nlink = (int16_t)s->st_nlink, zero = 0, rdev = (int16_t)s->st_rdev;
    int32_t size = (int32_t)s->st_size, at = (int32_t)s->st_atime, mt = (int32_t)s->st_mtime, ct = (int32_t)s->st_ctime;
    memcpy(p + 0, &dev, 2);  memcpy(p + 2, &ino, 2);  memcpy(p + 4, &mode, 2);
    memcpy(p + 6, &nlink, 2); memcpy(p + 8, &zero, 2); memcpy(p + 10, &zero, 2);
    memcpy(p + 12, &rdev, 2); memset(p + 14, 0, 2);
    memcpy(p + 16, &size, 4); memcpy(p + 20, &at, 4); memcpy(p + 24, &mt, 4); memcpy(p + 28, &ct, 4);
}

/* ---- signals --------------------------------------------------------------- */
static uint32_t handler[NSIG];
static volatile sig_atomic_t pending[NSIG];

static void on_host_signal(int s) { pending[host_to_v7(s)] = 1; }

static void set_host(int sig) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = handler[sig] == 0 ? SIG_DFL : handler[sig] == 1 ? SIG_IGN : on_host_signal;
    sigaction(v7_to_host[sig], &sa, NULL);      /* no SA_RESTART: V7 returns EINTR */
}

/* psig: run a caught signal's handler the way sendsig does (push the
 * resume address and enter it), then reset it to the default, as V7 does
 * for every signal but SIGILL and SIGTRAP. */
static void deliver(void) {
    for (int s = 1; s < NSIG; s++) {
        if (!pending[s]) continue;
        pending[s] = 0;
        uint32_t h = handler[s];
        if (h <= 1) continue;
        if (s != 4 && s != 5) { handler[s] = 0; set_host(s); }
        uint32_t save[8] = { g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi };
        uint32_t fk = g_flag_k, fa = g_flag_a, fb = g_flag_b, fc = g_flag_cf;
        recomp_func_t fn = recomp_lookup(h);
        if (!fn) v7_unlifted(h);
        g_esp -= 4; MEM32(g_esp) = RECOMP_RETADDR;
        fn();
        g_eax = save[0]; g_ecx = save[1]; g_edx = save[2]; g_ebx = save[3];
        g_esp = save[4]; g_ebp = save[5]; g_esi = save[6]; g_edi = save[7];
        g_flag_k = fk; g_flag_a = fa; g_flag_b = fb; g_flag_cf = fc;
    }
}

/* ---- exec ------------------------------------------------------------------ */
static uint64_t fnv64(const uint8_t *p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ull;
    while (n--) h = (h ^ *p++) * 0x100000001B3ull;
    return h;
}

/* exece(path, argv, envp): run the lift of the a.out at path. The host
 * program gets "@", the guest path, the argument count, the arguments and
 * the environment. Returns an errno on failure. */
static int do_exec(uint32_t path, uint32_t argv, uint32_t envp) {
    char hp[PATH_MAX];
    const char *h = hpath(path, hp);
    int fd = open(h, O_RDONLY);
    if (fd < 0) return errno;
    struct stat st;
    fstat(fd, &st);
    if (S_ISDIR(st.st_mode) || !(st.st_mode & 0111)) { close(fd); return EACCES; }
    uint8_t *data = malloc(st.st_size + 1);
    ssize_t n = read(fd, data, st.st_size);
    close(fd);
    uint32_t mag = n >= 4 ? data[0] | data[1] << 8 : 0;
    if (n < 32 || (mag != 0407 && mag != 0410)) { free(data); return ENOEXEC; }
    char bin[PATH_MAX];
    snprintf(bin, sizeof bin, "%s/%016llx", bindir, (unsigned long long)fnv64(data, n));
    free(data);
    if (access(bin, X_OK)) {
        char m[PATH_MAX];
        snprintf(m, sizeof m, "%s/../missing.txt", bindir);
        FILE *f = fopen(m, "a");
        if (f) { fprintf(f, "%s\n", gstr(path)); fclose(f); }
        fprintf(stderr, "v7: %s has not been lifted\n", gstr(path));
        return EACCES;
    }
    int na = 0, ne = 0;
    while (argv && MEM32(argv + 4 * na)) na++;
    while (envp && MEM32(envp + 4 * ne)) ne++;
    char **av = calloc(na + ne + 5, sizeof *av);
    char cnt[16];
    snprintf(cnt, sizeof cnt, "%d", na);
    av[0] = bin; av[1] = "@"; av[2] = strdup(gstr(path)); av[3] = cnt;
    for (int i = 0; i < na; i++) av[4 + i] = strdup(gstr(MEM32(argv + 4 * i)));
    for (int i = 0; i < ne; i++) av[4 + na + i] = strdup(gstr(MEM32(envp + 4 * i)));
    /* The host's signal state across exec is V7's: caught becomes default,
     * ignored stays ignored. */
    for (int s = 1; s < NSIG; s++) if (handler[s] > 1) { handler[s] = 0; set_host(s); }
    execv(bin, av);
    return errno;
}

/* ---- the system calls (usr/sys/sys/sysent.c) ------------------------------ */
static int tty_fd(int fd) { return isatty(fd); }

void recomp_int(int n) {
    if (n != 0x30) { fprintf(stderr, "v7: int 0x%02X\n", n); _exit(125); }
    uint32_t ap = g_esp + 4;
#define ARG(i) MEM32(ap + 4 * (i))
    uint32_t num = g_eax & 077;
    long r = 0, r2 = g_edx;
    int err = 0;
    char p1[PATH_MAX], p2[PATH_MAX];
    struct stat st;
    if (trace) fprintf(stderr, "[v7 %d] sys %u (%x %x %x)\n", getpid(), num, ARG(0), ARG(1), ARG(2));
    switch (num) {
    case 1:  /* exit */
        fflush(NULL);
        _exit(ARG(0) & 0377);
    case 2: { /* fork: the parent resumes 2 bytes on (sys1.c fork, `out:`) */
        pid_t ppid = getpid(), c = fork();
        if (c == 0) { r = ppid; break; }
        g_int_skip = 1;
        if (c < 0) err = errno; else r = c;
        break; }
    case 3: { /* read */
        int fd = ARG(0);
        if (fd >= 0 && fd < 64 && dirs[fd]) {
            struct vdir *v = dirs[fd];
            uint32_t k = ARG(2), left = v->off < v->len ? v->len - v->off : 0;
            if (k > left) k = left;
            memcpy((void *)ADDR(ARG(1)), v->buf + v->off, k);
            v->off += k; r = k;
            lseek(fd, v->off, SEEK_SET);
        } else if ((r = read(fd, (void *)ADDR(ARG(1)), ARG(2))) < 0) err = errno;
        break; }
    case 4:  /* write */
        if ((r = write(ARG(0), (void *)ADDR(ARG(1)), ARG(2))) < 0) err = errno;
        break;
    case 5:  /* open */
    case 8: { /* creat */
        const char *h = hpath(ARG(0), p1);
        int fd = num == 5 ? open(h, (ARG(1) & 3) | O_NOCTTY) : open(h, O_WRONLY | O_CREAT | O_TRUNC | O_NOCTTY, ARG(1) & 07777);
        if (fd < 0 && errno == EISDIR && num == 5) fd = open(h, O_RDONLY);
        if (fd < 0) { err = errno; break; }
        if (fd >= 20) { close(fd); err = EMFILE; break; }     /* NOFILE */
        if (!fstat(fd, &st) && S_ISDIR(st.st_mode)) dirs[fd] = read_dir(fd, h);
        r = fd;
        break; }
    case 6:  /* close */
        if (ARG(0) < 64) dirs[ARG(0)] = NULL;
        if (close(ARG(0))) err = errno;
        break;
    case 7: { /* wait */
        int s;
        pid_t c = wait(&s);
        if (c < 0) { err = errno; break; }
        r = c;
        r2 = WIFEXITED(s) ? (WEXITSTATUS(s) << 8) : (host_to_v7(WTERMSIG(s)) | (WCOREDUMP(s) ? 0200 : 0));
        break; }
    case 9: { /* link: mkdir(1) links "d/." and "d/..", which the host made */
        const char *a = hpath(ARG(0), p1), *b = hpath(ARG(1), p2);
        const char *base = strrchr(b, '/') ? strrchr(b, '/') + 1 : b;
        if ((!strcmp(base, ".") || !strcmp(base, "..")) && !access(b, F_OK)) break;
        if (link(a, b)) err = errno;
        break; }
    case 10: { /* unlink: rmdir(1) unlinks "d/.", "d/.." and then d */
        const char *a = hpath(ARG(0), p1);
        const char *base = strrchr(a, '/') ? strrchr(a, '/') + 1 : a;
        if (!strcmp(base, ".") || !strcmp(base, "..")) break;
        if (unlink(a) && !(errno == EISDIR && !rmdir(a))) err = errno == ENOTEMPTY ? EEXIST : errno;
        break; }
    case 11: err = do_exec(ARG(0), ARG(1), 0); break;
    case 59: err = do_exec(ARG(0), ARG(1), ARG(2)); break;
    case 12: { /* chdir */
        const char *h = hpath(ARG(0), p1);
        if (chdir(h)) err = errno;
        break; }
    case 13: r = (long)time(NULL); break;
    case 14: { /* mknod: a directory (mkdir(1)) or an ordinary file */
        const char *h = hpath(ARG(0), p1);
        uint32_t m = ARG(1);
        if ((m & 0170000) == 040000) { if (mkdir(h, m & 07777)) err = errno; }
        else if ((m & 0170000) == 0 || (m & 0170000) == 0100000) {
            int fd = open(h, O_CREAT | O_EXCL | O_WRONLY, m & 07777);
            if (fd < 0) err = errno; else close(fd);
        } else err = EPERM;
        break; }
    case 15: if (chmod(hpath(ARG(0), p1), ARG(1) & 07777)) err = errno; break;
    case 16: break;                          /* chown: one user here */
    case 17: if (ARG(0) >= USTK - 0x10000) err = ENOMEM; break;   /* break */
    case 18: { /* stat */
        const char *h = hpath(ARG(0), p1);
        if (stat(h, &st)) { err = errno; break; }
        put_stat(ARG(1), &st);
        break; }
    case 19: { /* seek(fd, off, whence); 3..5 count 512-byte blocks */
        int fd = ARG(0), w = ARG(2);
        off_t off = (int32_t)ARG(1);
        if (w >= 3) { off *= 512; w -= 3; }
        if (fd >= 0 && fd < 64 && dirs[fd]) {
            struct vdir *v = dirs[fd];
            off_t base = w == 0 ? 0 : w == 1 ? v->off : v->len;
            v->off = (uint32_t)(base + off);
            r = v->off;
        } else if ((r = lseek(fd, off, w)) < 0) err = errno;
        break; }
    case 20: r = getpid(); break;
    case 23: case 46: break;                 /* setuid, setgid */
    case 24: case 47: r = 0; r2 = 0; break;  /* getuid, getgid: root */
    case 27: r = alarm(ARG(0)); break;
    case 28: /* fstat */
        if (fstat(ARG(0), &st)) { err = errno; break; }
        put_stat(ARG(1), &st);
        break;
    case 29: pause(); err = EINTR; break;
    case 30: { /* utime(path, {atime, mtime}) */
        struct utimbuf u = { (time_t)(int32_t)MEM32(ARG(1)), (time_t)(int32_t)MEM32(ARG(1) + 4) };
        if (utime(hpath(ARG(0), p1), ARG(1) ? &u : NULL)) err = errno;
        break; }
    case 31: case 32: /* stty, gtty */
    case 54: { /* ioctl(fd, cmd, arg) */
        int fd = ARG(0);
        uint32_t cmd = num == 54 ? ARG(1) : num == 31 ? ('t' << 8 | 9) : ('t' << 8 | 8);
        uint32_t arg = num == 54 ? ARG(2) : ARG(1);
        if (cmd == ('f' << 8 | 1)) { fcntl(fd, F_SETFD, FD_CLOEXEC); break; }   /* FIOCLEX */
        if (cmd == ('f' << 8 | 2)) { fcntl(fd, F_SETFD, 0); break; }            /* FIONCLEX */
        if (!tty_fd(fd)) { err = ENOTTY; break; }
        if (cmd == ('t' << 8 | 8)) {             /* TIOCGETP: struct sgttyb */
            uint8_t *b = (uint8_t *)ADDR(arg);
            struct termios t;
            tcgetattr(fd, &t);
            b[0] = b[1] = 13;                    /* B9600 */
            b[2] = t.c_cc[VERASE]; b[3] = t.c_cc[VKILL];
            uint32_t fl = 010 | 020;             /* ECHO | CRMOD */
            memcpy(b + 4, &fl, 4);
        }
        /* ponytail: TIOCSETP and the rest are accepted and ignored; the
         * host tty stays cooked. Raw-mode programs need a termios mapping. */
        break; }
    case 33: { /* access */
        if (access(hpath(ARG(0), p1), ARG(1) & 7)) err = errno;
        break; }
    case 34: if (nice(ARG(0)) == -1 && errno) err = errno; break;
    case 35: { /* ftime: struct timeb { time_t; u_short millitm; short timezone, dstflag; } */
        struct timeval tv;
        gettimeofday(&tv, NULL);
        uint8_t *b = (uint8_t *)ADDR(ARG(0));
        int32_t t = (int32_t)tv.tv_sec;
        uint16_t ms = (uint16_t)(tv.tv_usec / 1000);
        int16_t tz = 0, dst = 0;
        memcpy(b, &t, 4); memcpy(b + 4, &ms, 2); memcpy(b + 6, &tz, 2); memcpy(b + 8, &dst, 2);
        break; }
    case 36: sync(); break;
    case 37: { /* kill */
        int s = ARG(1);
        if (s < 0 || s >= NSIG) { err = EINVAL; break; }
        if (kill((pid_t)(int32_t)ARG(0), s ? v7_to_host[s] : 0)) err = errno;
        break; }
    case 41: { /* dup; dup2 when the fd has 0100 set */
        int fd = ARG(0), nfd = (fd & 0100) ? dup2(fd & 077, ARG(1)) : dup(fd);
        if (nfd < 0) { err = errno; break; }
        if (nfd < 64) dirs[nfd] = dirs[fd & 077];
        r = nfd;
        break; }
    case 42: { /* pipe: read end in eax, write end in edx */
        int fds[2];
        if (pipe(fds)) { err = errno; break; }
        r = fds[0]; r2 = fds[1];
        break; }
    case 43: { /* times: four longs of 1/60 s (HZ) */
        struct tms t;
        times(&t);
        long hz = sysconf(_SC_CLK_TCK);
        int32_t v[4] = { (int32_t)(t.tms_utime * 60 / hz), (int32_t)(t.tms_stime * 60 / hz),
                         (int32_t)(t.tms_cutime * 60 / hz), (int32_t)(t.tms_cstime * 60 / hz) };
        memcpy((void *)ADDR(ARG(0)), v, sizeof v);
        break; }
    case 44: break;                          /* profil */
    case 48: { /* signal(sig, func): returns the old func */
        uint32_t s = ARG(0);
        if (s == 0 || s >= NSIG || s == 9) { err = EINVAL; break; }
        r = handler[s];
        handler[s] = ARG(1);
        set_host(s);
        break; }
    case 60: r = umask(ARG(0) & 0777); break;
    default:
        fprintf(stderr, "v7: system call %u not provided\n", num);
        err = EINVAL;
    }
    if (err) { g_eax = v7err(err); }
    else { g_eax = (uint32_t)r; g_edx = (uint32_t)r2; }
    g_flag_k = FK_EFLAGS; g_flag_a = 0x202 | (err ? 1 : 0); g_flag_b = 0; g_flag_cf = err ? 1 : 0;
    deliver();
#undef ARG
}

/* The DOS-mode hooks the lifter can emit; a V7 user program has no use for
 * any of them, and the kernel would trap. */
static void gp(const char *w) { fprintf(stderr, "v7: privileged instruction (%s) in user code\n", w); _exit(125); }
uint8_t  recomp_in8(uint32_t p)  { (void)p; gp("in"); return 0; }
uint16_t recomp_in16(uint32_t p) { (void)p; gp("in"); return 0; }
uint32_t recomp_in32(uint32_t p) { (void)p; gp("in"); return 0; }
void recomp_out8(uint32_t p, uint8_t v)   { (void)p; (void)v; gp("out"); }
void recomp_out16(uint32_t p, uint16_t v) { (void)p; (void)v; gp("out"); }
void recomp_out32(uint32_t p, uint32_t v) { (void)p; (void)v; gp("out"); }
void recomp_ins(uint32_t p, uint32_t va, int s, uint32_t c, int d)  { (void)p; (void)va; (void)s; (void)c; (void)d; gp("ins"); }
void recomp_outs(uint32_t p, uint32_t va, int s, uint32_t c, int d) { (void)p; (void)va; (void)s; (void)c; (void)d; gp("outs"); }
void recomp_cli(void) { gp("cli"); }
void recomp_sti(void) { gp("sti"); }
void recomp_hlt(void) { gp("hlt"); }
void recomp_set_seg(int s, uint32_t sel) { (void)s; (void)sel; }

/* ---- start: what exece and setregs leave for crt0 ------------------------- */
int main(int argc, char **argv) {
    root = getenv("V7ROOT");
    bindir = getenv("V7BIN");
    trace = getenv("V7TRACE") != NULL;
    if (!root || !bindir) { fprintf(stderr, "v7: set V7ROOT and V7BIN\n"); return 2; }
    static char rr[PATH_MAX];
    if (!realpath(root, rr)) { perror(root); return 2; }
    root = rr; rootlen = strlen(rr);

    /* "@ path n args... env..." from do_exec, or a first program started
     * from the host: its own arguments and a fresh V7 environment. */
    int na, ne;
    char **args, **env;
    static char *defenv[] = { "HOME=/", "PATH=:/bin:/usr/bin", "TERM=dumb", NULL };
    if (argc >= 4 && !strcmp(argv[1], "@")) {
        na = atoi(argv[3]); args = argv + 4; env = argv + 4 + na; ne = argc - 4 - na;
    } else {
        na = argc - 1; args = argv + 1; env = defenv; ne = 3;
        if (na == 0) { fprintf(stderr, "usage: %s /bin/prog args...\n", argv[0]); return 2; }
        if (getenv("V7CWD") && chdir(getenv("V7CWD"))) { perror("V7CWD"); return 2; }
        else if (!getenv("V7CWD")) {
            char cwd[PATH_MAX];  /* outside the root, start at / */
            if (!getcwd(cwd, sizeof cwd) || strncmp(cwd, root, rootlen)) if (chdir(root)) return 2;
        }
    }

    uint8_t *mem = mmap(NULL, USTK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) { perror("mmap"); return 2; }
    g_mem_base = (ptrdiff_t)mem;
    memcpy(mem, v7_image, v7_image_size);

    /* The argument block (sys1.c exece): strings at the top, below them
     * argc, argv[], 0, envp[], 0. */
    uint32_t nc = 0;
    for (int i = 0; i < na; i++) nc += strlen(args[i]) + 1;
    for (int i = 0; i < ne; i++) nc += strlen(env[i]) + 1;
    nc = (nc + 3) & ~3u;
    uint32_t ucp = USTK - nc - 4, sp = ucp - (na + ne) * 4 - 3 * 4, a = sp;
    MEM32(a) = na;
    for (int i = 0; i < na + ne; i++) {
        if (i == na) { a += 4; MEM32(a) = 0; }
        const char *s = i < na ? args[i] : env[i - na];
        a += 4; MEM32(a) = ucp;
        size_t l = strlen(s) + 1;
        memcpy(mem + ucp, s, l); ucp += l;
    }
    if (na + ne == na) { a += 4; MEM32(a) = 0; }
    a += 4; MEM32(a) = 0;
    g_esp = sp;
    g_flag_k = FK_EFLAGS; g_flag_a = 0x202;

    /* Signals ignored by the parent stay ignored (exec keeps them). */
    for (int s = 1; s < NSIG; s++) {
        struct sigaction sa;
        sigaction(v7_to_host[s], NULL, &sa);
        if (sa.sa_handler == SIG_IGN) handler[s] = 1;
    }
    recomp_func_t start = recomp_lookup(v7_entry);
    if (!start) v7_unlifted(v7_entry);
    start();
    fprintf(stderr, "v7: start returned\n");
    return 1;
}
