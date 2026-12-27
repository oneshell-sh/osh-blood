/* POSIX syscall shim for `osh.sys` (Linux and macOS).
 * Isolated inside the sole FFI package in osh-blood.
 * All functions return 0 on success or a positive POSIX errno on failure,
 * except predicates (fd_valid, isatty), getpid/getppid, exit_raw, and
 * take_pending. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#if defined(__linux__)
#include <iconv.h>
#endif
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <netdb.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

#ifdef __APPLE__
#include <crt_externs.h>
static char **osh_environ(void) { return *_NSGetEnviron(); }
#else
extern char **environ;
static char **osh_environ(void) { return environ; }
#endif

/* Portable open flag bits (must match `osh/sys/ffi.blood`). */
#define OSH_O_RDONLY   0
#define OSH_O_WRONLY   1
#define OSH_O_RDWR     2
#define OSH_O_CREAT    8
#define OSH_O_TRUNC    16
#define OSH_O_APPEND   32
#define OSH_O_EXCL     64
#define OSH_O_CLOEXEC  128

/* Portable access mode bits. */
#define OSH_F_OK 0
#define OSH_X_OK 1
#define OSH_W_OK 2
#define OSH_R_OK 4

/* Signal state: async-signal-safe bitmask for signals 1..63. */
static _Atomic uint64_t g_pending_signals = 0;
static _Atomic uint64_t g_sigchld_count = 0;

static void osh_signal_handler(int sig) {
    if (sig >= 1 && sig <= 63) {
        int saved = errno;
        atomic_fetch_or_explicit(&g_pending_signals, (uint64_t)1 << (sig - 1), memory_order_release);
#ifdef SIGCHLD
        if (sig == SIGCHLD) {
            atomic_fetch_add_explicit(&g_sigchld_count, 1u, memory_order_release);
        }
#endif
        errno = saved;
    }
}

static int osh_has_non_chld_pending(void) {
    uint64_t mask = atomic_load_explicit(&g_pending_signals, memory_order_acquire);
#ifdef SIGCHLD
    if (SIGCHLD >= 1 && SIGCHLD <= 63) {
        mask &= ~((uint64_t)1 << (SIGCHLD - 1));
    }
#endif
    return mask != 0;
}

static char *dup_cstr(const uint8_t *buf, uint64_t len) {
    for (uint64_t i = 0; i < len; ++i) {
        if (buf[i] == 0) return NULL;
    }
    char *s = (char *)malloc((size_t)len + 1);
    if (s == NULL) return NULL;
    if (len > 0) memcpy(s, buf, (size_t)len);
    s[len] = '\0';
    return s;
}

static int parse_nul_list(const uint8_t *buf, uint64_t len, char ***out_vec) {
    *out_vec = NULL;
    if (len == 0) {
        char **vec = (char **)calloc(1, sizeof(char *));
        if (vec == NULL) return ENOMEM;
        *out_vec = vec;
        return 0;
    }
    if (buf == NULL || buf[len - 1] != 0) return EINVAL;
    size_t n = 0;
    for (uint64_t i = 0; i < len; ++i) {
        if (buf[i] == 0) {
            if (n == SIZE_MAX - 1) return ENOMEM;
            ++n;
        }
    }
    char **vec = (char **)calloc(n + 1, sizeof(char *));
    if (vec == NULL) return ENOMEM;
    size_t idx = 0;
    uint64_t start = 0;
    for (uint64_t i = 0; i < len; ++i) {
        if (buf[i] == 0) {
            vec[idx++] = (char *)(uintptr_t)(buf + start);
            start = i + 1;
        }
    }
    *out_vec = vec;
    return 0;
}

static int translate_open_flags(int32_t mask) {
    int acc = mask & 3;
    int flags = O_RDONLY;
    if (acc == OSH_O_WRONLY) flags = O_WRONLY;
    else if (acc == OSH_O_RDWR) flags = O_RDWR;
    if (mask & OSH_O_CREAT) flags |= O_CREAT;
    if (mask & OSH_O_TRUNC) flags |= O_TRUNC;
    if (mask & OSH_O_APPEND) flags |= O_APPEND;
    if (mask & OSH_O_EXCL) flags |= O_EXCL;
#ifdef O_CLOEXEC
    if (mask & OSH_O_CLOEXEC) flags |= O_CLOEXEC;
#endif
    return flags;
}

int32_t osh_sys_open(const uint8_t *path, uint64_t path_len, int32_t oflags_mask, uint32_t mode, int32_t *out_fd) {
    if (out_fd == NULL) return EINVAL;
    *out_fd = -1;
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return path_len > 0 ? EINVAL : ENOENT;
    int flags = translate_open_flags(oflags_mask);
    int fd;
    do {
        fd = open(cpath, flags, (mode_t)mode);
    } while (fd < 0 && errno == EINTR);
    int err = (fd < 0) ? errno : 0;
    free(cpath);
    if (fd < 0) return err;
#ifndef O_CLOEXEC
    if (oflags_mask & OSH_O_CLOEXEC) {
        int cur = fcntl(fd, F_GETFD);
        if (cur >= 0) fcntl(fd, F_SETFD, cur | FD_CLOEXEC);
    }
#endif
    *out_fd = (int32_t)fd;
    return 0;
}

static uint64_t g_cwd_epoch = 0u;

uint64_t osh_sys_cwd_epoch(void) {
    return g_cwd_epoch;
}

#define OSH_AGENT_CAP_MAX_INLINE (256u * 1024u)
#define OSH_AGENT_CAP_KEEP_CAP   (256u * 1024u)

typedef struct {
    int active;
    int spilled;
    int stdio_dirty;
    int lazy_own_caps;
    int cap_out;
    int cap_err;
    int saved_out;
    int saved_err;
    uint8_t *out_buf;
    uint64_t out_len;
    uint64_t out_cap;
    uint8_t *err_buf;
    uint64_t err_len;
    uint64_t err_cap;
} OshAgentCap;

static _Thread_local OshAgentCap g_agent_cap = {0};

static int osh_dup_cloexec_above10(int fd) {
    if (fd < 0) return -1;
#ifdef F_DUPFD_CLOEXEC
    int nfd = fcntl(fd, F_DUPFD_CLOEXEC, 10);
#else
    int nfd = fcntl(fd, F_DUPFD, 10);
    if (nfd >= 0) {
        int cur = fcntl(nfd, F_GETFD);
        if (cur >= 0) (void)fcntl(nfd, F_SETFD, cur | FD_CLOEXEC);
    }
#endif
    return nfd;
}

static void osh_raw_write_all(int fd, const uint8_t *buf, uint64_t len) {
    if (fd < 0 || buf == NULL || len == 0) return;
    uint64_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, buf + off, (size_t)(len - off));
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        off += (uint64_t)n;
    }
}

int32_t osh_sys_memfd_create(const uint8_t *name, uint64_t name_len, int32_t cloexec, int32_t *out_fd);

static int osh_create_memfd_above10(const char *name) {
    int32_t mfd = -1;
    if (osh_sys_memfd_create((const uint8_t *)name, (uint64_t)strlen(name), 1, &mfd) != 0 || mfd < 0) {
        return -1;
    }
    if (mfd < 10) {
        int lifted = osh_dup_cloexec_above10(mfd);
        (void)close(mfd);
        return lifted;
    }
    return (int)mfd;
}

static void osh_agent_cap_spill(void) {
    if (!g_agent_cap.active || g_agent_cap.spilled) return;
    if (g_agent_cap.lazy_own_caps) {
        int s_out = osh_dup_cloexec_above10(1);
        int s_err = osh_dup_cloexec_above10(2);
        int c_out = osh_create_memfd_above10("osh_out");
        int c_err = osh_create_memfd_above10("osh_err");
        if (c_out < 0 || c_err < 0) {
            if (c_out >= 0) (void)close(c_out);
            if (c_err >= 0) (void)close(c_err);
            if (s_out >= 0) (void)close(s_out);
            if (s_err >= 0) (void)close(s_err);
            g_agent_cap.spilled = 1;
            return;
        }
        g_agent_cap.saved_out = s_out;
        g_agent_cap.saved_err = s_err;
        g_agent_cap.cap_out = c_out;
        g_agent_cap.cap_err = c_err;
        while (dup2(c_out, 1) < 0 && errno == EINTR) {}
        while (dup2(c_err, 2) < 0 && errno == EINTR) {}
    }
    osh_raw_write_all(g_agent_cap.cap_out, g_agent_cap.out_buf, g_agent_cap.out_len);
    osh_raw_write_all(g_agent_cap.cap_err, g_agent_cap.err_buf, g_agent_cap.err_len);
    g_agent_cap.out_len = 0;
    g_agent_cap.err_len = 0;
    g_agent_cap.spilled = 1;
}

static int osh_agent_cap_append(uint8_t **buf, uint64_t *len, uint64_t *cap, const uint8_t *src, uint64_t n) {
    if (n == 0) return 1;
    if (src == NULL || n > UINT64_MAX - *len) return 0;
    uint64_t need = *len + n;
    if (need > OSH_AGENT_CAP_MAX_INLINE) return 0;
    if (need > *cap) {
        uint64_t next_cap = (*cap > 0) ? *cap : 4096u;
        while (next_cap < need) {
            if (next_cap > OSH_AGENT_CAP_MAX_INLINE / 2u) {
                next_cap = OSH_AGENT_CAP_MAX_INLINE;
                break;
            }
            next_cap *= 2u;
        }
        uint8_t *nb = (uint8_t *)realloc(*buf, (size_t)next_cap);
        if (nb == NULL) return 0;
        *buf = nb;
        *cap = next_cap;
    }
    memcpy(*buf + *len, src, (size_t)n);
    *len = need;
    return 1;
}

static void osh_agent_cap_clear_child(void) {
    g_agent_cap.active = 0;
    g_agent_cap.spilled = 0;
    g_agent_cap.stdio_dirty = 0;
    g_agent_cap.lazy_own_caps = 0;
    g_agent_cap.saved_out = -1;
    g_agent_cap.saved_err = -1;
    g_agent_cap.out_len = 0;
    g_agent_cap.err_len = 0;
}

void osh_sys_agent_cap_begin(int32_t out_fd, int32_t err_fd) {
    g_agent_cap.active = 1;
    g_agent_cap.spilled = 0;
    g_agent_cap.stdio_dirty = 0;
    g_agent_cap.lazy_own_caps = (out_fd < 0 || err_fd < 0) ? 1 : 0;
    g_agent_cap.cap_out = out_fd;
    g_agent_cap.cap_err = err_fd;
    g_agent_cap.saved_out = -1;
    g_agent_cap.saved_err = -1;
    g_agent_cap.out_len = 0;
    g_agent_cap.err_len = 0;
}

void osh_sys_agent_cap_finish(
    int32_t *out_spilled,
    int32_t *out_stdio_dirty,
    uint64_t *out_out_len,
    uint64_t *out_err_len,
    int32_t *out_cap_out,
    int32_t *out_cap_err
) {
    int spilled = g_agent_cap.spilled;
    int dirty = g_agent_cap.stdio_dirty;
    int cap_out = g_agent_cap.cap_out;
    int cap_err = g_agent_cap.cap_err;
    uint64_t out_len = g_agent_cap.out_len;
    uint64_t err_len = g_agent_cap.err_len;
    if (g_agent_cap.lazy_own_caps && spilled) {
        if (g_agent_cap.saved_out >= 0) {
            while (dup2(g_agent_cap.saved_out, 1) < 0 && errno == EINTR) {}
            (void)close(g_agent_cap.saved_out);
        } else {
            (void)close(1);
        }
        if (g_agent_cap.saved_err >= 0) {
            while (dup2(g_agent_cap.saved_err, 2) < 0 && errno == EINTR) {}
            (void)close(g_agent_cap.saved_err);
        } else {
            (void)close(2);
        }
    }
    g_agent_cap.active = 0;
    g_agent_cap.spilled = 0;
    g_agent_cap.stdio_dirty = 0;
    g_agent_cap.lazy_own_caps = 0;
    g_agent_cap.saved_out = -1;
    g_agent_cap.saved_err = -1;
    if (out_len == 0 && g_agent_cap.out_cap > OSH_AGENT_CAP_KEEP_CAP) {
        uint8_t *nb = (uint8_t *)realloc(g_agent_cap.out_buf, OSH_AGENT_CAP_KEEP_CAP);
        if (nb != NULL) {
            g_agent_cap.out_buf = nb;
            g_agent_cap.out_cap = OSH_AGENT_CAP_KEEP_CAP;
        }
    }
    if (err_len == 0 && g_agent_cap.err_cap > OSH_AGENT_CAP_KEEP_CAP) {
        uint8_t *nb = (uint8_t *)realloc(g_agent_cap.err_buf, OSH_AGENT_CAP_KEEP_CAP);
        if (nb != NULL) {
            g_agent_cap.err_buf = nb;
            g_agent_cap.err_cap = OSH_AGENT_CAP_KEEP_CAP;
        }
    }
    if (out_spilled != NULL) *out_spilled = spilled;
    if (out_stdio_dirty != NULL) *out_stdio_dirty = dirty;
    if (out_out_len != NULL) *out_out_len = out_len;
    if (out_err_len != NULL) *out_err_len = err_len;
    if (out_cap_out != NULL) *out_cap_out = cap_out;
    if (out_cap_err != NULL) *out_cap_err = cap_err;
}

uint64_t osh_sys_agent_cap_copy_out(uint8_t *dst, uint64_t cap) {
    uint64_t n = g_agent_cap.out_len;
    if (n > cap) n = cap;
    if (n > 0 && dst != NULL && g_agent_cap.out_buf != NULL) {
        memcpy(dst, g_agent_cap.out_buf, (size_t)n);
    }
    g_agent_cap.out_len = 0;
    if (g_agent_cap.out_cap > OSH_AGENT_CAP_KEEP_CAP) {
        uint8_t *nb = (uint8_t *)realloc(g_agent_cap.out_buf, OSH_AGENT_CAP_KEEP_CAP);
        if (nb != NULL) {
            g_agent_cap.out_buf = nb;
            g_agent_cap.out_cap = OSH_AGENT_CAP_KEEP_CAP;
        }
    }
    return n;
}

uint64_t osh_sys_agent_cap_copy_err(uint8_t *dst, uint64_t cap) {
    uint64_t n = g_agent_cap.err_len;
    if (n > cap) n = cap;
    if (n > 0 && dst != NULL && g_agent_cap.err_buf != NULL) {
        memcpy(dst, g_agent_cap.err_buf, (size_t)n);
    }
    g_agent_cap.err_len = 0;
    if (g_agent_cap.err_cap > OSH_AGENT_CAP_KEEP_CAP) {
        uint8_t *nb = (uint8_t *)realloc(g_agent_cap.err_buf, OSH_AGENT_CAP_KEEP_CAP);
        if (nb != NULL) {
            g_agent_cap.err_buf = nb;
            g_agent_cap.err_cap = OSH_AGENT_CAP_KEEP_CAP;
        }
    }
    return n;
}

int32_t osh_sys_close(int32_t fd) {
    if (g_agent_cap.active && fd >= 0 && fd <= 2) {
        osh_agent_cap_spill();
        g_agent_cap.stdio_dirty = 1;
    }
    int rc = close(fd);
    return (rc < 0) ? errno : 0;
}

int32_t osh_sys_read(int32_t fd, uint8_t *buf, uint64_t len, int64_t *out_n) {
    if (out_n == NULL) return EINVAL;
    if (g_agent_cap.active && fd >= 0 && fd <= 2) {
        osh_agent_cap_spill();
    }
    *out_n = 0;
    if (len == 0) return 0;
    ssize_t n;
    for (;;) {
        n = read(fd, buf, (size_t)len);
        if (n < 0 && errno == EINTR) {
            if (osh_has_non_chld_pending()) {
                return EINTR;
            }
            continue;
        }
        break;
    }
    if (n < 0) return errno;
    *out_n = (int64_t)n;
    return 0;
}

#define OSH_MAX_MEM_CAP_DEPTH 16

typedef struct {
    uint8_t *buf;
    uint64_t len;
    uint64_t cap;
    int bypassed;
} OshMemCapFrame;

static _Thread_local OshMemCapFrame g_mem_cap_stack[OSH_MAX_MEM_CAP_DEPTH];
static _Thread_local int g_mem_cap_depth = 0;

int32_t osh_sys_mem_cap_push(void) {
    if (g_mem_cap_depth < 0 || g_mem_cap_depth >= OSH_MAX_MEM_CAP_DEPTH) {
        return 0;
    }
    OshMemCapFrame *f = &g_mem_cap_stack[g_mem_cap_depth];
    f->buf = NULL;
    f->len = 0;
    f->cap = 0;
    f->bypassed = 0;
    g_mem_cap_depth++;
    return 1;
}

uint64_t osh_sys_mem_cap_pop_len(void) {
    if (g_mem_cap_depth <= 0) return 0;
    return g_mem_cap_stack[g_mem_cap_depth - 1].len;
}

void osh_sys_mem_cap_pop_copy(uint8_t *dst, uint64_t cap) {
    if (g_mem_cap_depth <= 0) return;
    OshMemCapFrame *f = &g_mem_cap_stack[g_mem_cap_depth - 1];
    if (f->buf != NULL && f->len > 0 && dst != NULL && cap > 0) {
        uint64_t n = f->len < cap ? f->len : cap;
        memcpy(dst, f->buf, (size_t)n);
    }
    free(f->buf);
    f->buf = NULL;
    f->len = 0;
    f->cap = 0;
    f->bypassed = 0;
    g_mem_cap_depth--;
}

int32_t osh_sys_write(int32_t fd, const uint8_t *buf, uint64_t len, int64_t *out_n) {
    if (out_n == NULL) return EINVAL;
    *out_n = 0;
    if (fd == 1 && g_mem_cap_depth > 0 && !g_mem_cap_stack[g_mem_cap_depth - 1].bypassed) {
        OshMemCapFrame *f = &g_mem_cap_stack[g_mem_cap_depth - 1];
        if (len > 0) {
            if (buf == NULL) return EINVAL;
            if (len > UINT64_MAX - f->len) return ENOMEM;
            uint64_t need = f->len + len;
            if (need > f->cap) {
                uint64_t next_cap = (f->cap > 0) ? f->cap : 256u;
                while (next_cap < need) {
                    if (next_cap > UINT64_MAX / 2u) {
                        next_cap = need;
                        break;
                    }
                    next_cap *= 2u;
                }
                uint8_t *nb = (uint8_t *)realloc(f->buf, (size_t)next_cap);
                if (nb == NULL) return ENOMEM;
                f->buf = nb;
                f->cap = next_cap;
            }
            memcpy(f->buf + f->len, buf, (size_t)len);
            f->len = need;
        }
        *out_n = (int64_t)len;
        return 0;
    }
    if (g_agent_cap.active && !g_agent_cap.spilled && (fd == 1 || fd == 2)) {
        if (len == 0) return 0;
        int ok = (fd == 1)
            ? osh_agent_cap_append(&g_agent_cap.out_buf, &g_agent_cap.out_len, &g_agent_cap.out_cap, buf, len)
            : osh_agent_cap_append(&g_agent_cap.err_buf, &g_agent_cap.err_len, &g_agent_cap.err_cap, buf, len);
        if (ok) {
            *out_n = (int64_t)len;
            return 0;
        }
        osh_agent_cap_spill();
    }
    if (len == 0) return 0;
    ssize_t n;
    do {
        n = write(fd, buf, (size_t)len);
    } while (n < 0 && errno == EINTR);
    if (n < 0) return errno;
    *out_n = (int64_t)n;
    return 0;
}

int32_t osh_sys_dup(int32_t fd, int32_t min_fd, int32_t cloexec, int32_t *out_fd) {
    if (out_fd == NULL) return EINVAL;
    if (g_agent_cap.active && fd >= 0 && fd <= 2) {
        osh_agent_cap_spill();
    }
    *out_fd = -1;
#ifdef F_DUPFD_CLOEXEC
    int cmd = cloexec ? F_DUPFD_CLOEXEC : F_DUPFD;
#else
    int cmd = F_DUPFD;
#endif
    int nfd = fcntl(fd, cmd, min_fd);
    if (nfd < 0) return errno;
#ifndef F_DUPFD_CLOEXEC
    if (cloexec) {
        int cur = fcntl(nfd, F_GETFD);
        if (cur >= 0) fcntl(nfd, F_SETFD, cur | FD_CLOEXEC);
    }
#endif
    *out_fd = (int32_t)nfd;
    return 0;
}

int32_t osh_sys_dup2(int32_t oldfd, int32_t newfd) {
    if (newfd == 1 && g_mem_cap_depth > 0) {
        g_mem_cap_stack[g_mem_cap_depth - 1].bypassed = 1;
    }
    if (g_agent_cap.active && ((oldfd >= 0 && oldfd <= 2) || (newfd >= 0 && newfd <= 2))) {
        osh_agent_cap_spill();
        if (newfd >= 0 && newfd <= 2) g_agent_cap.stdio_dirty = 1;
    }
    int rc;
    do {
        rc = dup2(oldfd, newfd);
    } while (rc < 0 && errno == EINTR);
    return (rc < 0) ? errno : 0;
}

int32_t osh_sys_get_cloexec(int32_t fd, int32_t *out_cloexec) {
    if (out_cloexec == NULL) return EINVAL;
    int fl = fcntl(fd, F_GETFD);
    if (fl < 0) return errno;
    *out_cloexec = (fl & FD_CLOEXEC) ? 1 : 0;
    return 0;
}

int32_t osh_sys_set_cloexec(int32_t fd, int32_t cloexec) {
    int fl = fcntl(fd, F_GETFD);
    if (fl < 0) return errno;
    int want = cloexec ? (fl | FD_CLOEXEC) : (fl & ~FD_CLOEXEC);
    if (want != fl && fcntl(fd, F_SETFD, want) < 0) return errno;
    return 0;
}

int32_t osh_sys_fd_get_nonblock(int32_t fd, int32_t *out_nonblock) {
    if (out_nonblock == NULL) return EINVAL;
    int fl = fcntl(fd, F_GETFL);
    if (fl < 0) return errno;
    *out_nonblock = (fl & O_NONBLOCK) ? 1 : 0;
    return 0;
}

int32_t osh_sys_fd_set_nonblock(int32_t fd, int32_t nonblock, int32_t *out_prev) {
    int fl = fcntl(fd, F_GETFL);
    if (fl < 0) return errno;
    if (out_prev != NULL) *out_prev = (fl & O_NONBLOCK) ? 1 : 0;
    int want = nonblock ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK);
    if (want != fl && fcntl(fd, F_SETFL, want) < 0) return errno;
    return 0;
}

int32_t osh_sys_fd_valid(int32_t fd) {
    return (fd >= 0 && fcntl(fd, F_GETFD) >= 0) ? 1 : 0;
}

int32_t osh_sys_pipe(int32_t cloexec, int32_t *out_r, int32_t *out_w) {
    if (out_r == NULL || out_w == NULL) return EINVAL;
    *out_r = -1;
    *out_w = -1;
    int fds[2];
#if defined(__linux__) && defined(O_CLOEXEC)
    if (cloexec) {
        if (pipe2(fds, O_CLOEXEC) < 0) return errno;
        *out_r = fds[0];
        *out_w = fds[1];
        return 0;
    }
#endif
    if (pipe(fds) < 0) return errno;
    if (cloexec) {
        int rfl = fcntl(fds[0], F_GETFD);
        if (rfl >= 0) fcntl(fds[0], F_SETFD, rfl | FD_CLOEXEC);
        int wfl = fcntl(fds[1], F_GETFD);
        if (wfl >= 0) fcntl(fds[1], F_SETFD, wfl | FD_CLOEXEC);
    }
    *out_r = fds[0];
    *out_w = fds[1];
    return 0;
}

int32_t osh_sys_isatty(int32_t fd) {
    return isatty(fd) ? 1 : 0;
}

int32_t osh_sys_poll_readable(int32_t fd, int32_t timeout_ms, int32_t *out_ready) {
    if (out_ready == NULL) return EINVAL;
    *out_ready = 0;
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN | POLLHUP | POLLERR;
    pfd.revents = 0;
    int rc;
    for (;;) {
        rc = poll(&pfd, 1, timeout_ms);
        if (rc < 0 && errno == EINTR) {
            if (osh_has_non_chld_pending()) {
                return EINTR;
            }
            continue;
        }
        break;
    }
    if (rc < 0) return errno;
    *out_ready = (rc > 0) ? 1 : 0;
    return 0;
}

static int translate_rlimit_resource(int32_t res_code, int *out_res) {
    switch (res_code) {
        case 0:
#ifdef RLIMIT_CORE
            *out_res = RLIMIT_CORE; return 0;
#else
            return ENOTSUP;
#endif
        case 1:
#ifdef RLIMIT_DATA
            *out_res = RLIMIT_DATA; return 0;
#else
            return ENOTSUP;
#endif
        case 2:
#ifdef RLIMIT_FSIZE
            *out_res = RLIMIT_FSIZE; return 0;
#else
            return ENOTSUP;
#endif
        case 3:
#ifdef RLIMIT_NOFILE
            *out_res = RLIMIT_NOFILE; return 0;
#else
            return ENOTSUP;
#endif
        case 4:
#ifdef RLIMIT_STACK
            *out_res = RLIMIT_STACK; return 0;
#else
            return ENOTSUP;
#endif
        case 5:
#ifdef RLIMIT_CPU
            *out_res = RLIMIT_CPU; return 0;
#else
            return ENOTSUP;
#endif
        case 6:
#ifdef RLIMIT_NPROC
            *out_res = RLIMIT_NPROC; return 0;
#else
            return ENOTSUP;
#endif
        case 7:
#ifdef RLIMIT_AS
            *out_res = RLIMIT_AS; return 0;
#else
            return ENOTSUP;
#endif
        default:
            return EINVAL;
    }
}

int32_t osh_sys_getrlimit(int32_t res_code, uint64_t *out_soft, uint64_t *out_hard) {
    if (out_soft == NULL || out_hard == NULL) return EINVAL;
    *out_soft = 0;
    *out_hard = 0;
    int res = 0;
    int err = translate_rlimit_resource(res_code, &res);
    if (err != 0) return err;
    struct rlimit rl;
    if (getrlimit(res, &rl) < 0) return errno;
    *out_soft = (rl.rlim_cur == RLIM_INFINITY) ? UINT64_MAX : (uint64_t)rl.rlim_cur;
    *out_hard = (rl.rlim_max == RLIM_INFINITY) ? UINT64_MAX : (uint64_t)rl.rlim_max;
    return 0;
}

int32_t osh_sys_setrlimit(int32_t res_code, uint64_t soft, uint64_t hard) {
    int res = 0;
    int err = translate_rlimit_resource(res_code, &res);
    if (err != 0) return err;
    struct rlimit rl;
    rl.rlim_cur = (soft == UINT64_MAX) ? RLIM_INFINITY : (rlim_t)soft;
    rl.rlim_max = (hard == UINT64_MAX) ? RLIM_INFINITY : (rlim_t)hard;
    if (setrlimit(res, &rl) < 0) return errno;
    return 0;
}

int32_t osh_sys_fork(int32_t *out_pid) {
    if (out_pid == NULL) return EINVAL;
    if (g_agent_cap.active) {
        osh_agent_cap_spill();
    }
    *out_pid = -1;
    pid_t pid = fork();
    if (pid < 0) return errno;
    if (pid == 0) {
        g_mem_cap_depth = 0;
        osh_agent_cap_clear_child();
    }
    *out_pid = (int32_t)pid;
    return 0;
}

int32_t osh_sys_execve(
    const uint8_t *path, uint64_t path_len,
    const uint8_t *argv_nul, uint64_t argv_len,
    const uint8_t *envp_nul, uint64_t envp_len
) {
    if (g_agent_cap.active) {
        osh_agent_cap_spill();
    }
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
    char **argv = NULL;
    char **envp = NULL;
    int err = parse_nul_list(argv_nul, argv_len, &argv);
    if (err != 0) {
        free(cpath);
        return err;
    }
    err = parse_nul_list(envp_nul, envp_len, &envp);
    if (err != 0) {
        free(argv);
        free(cpath);
        return err;
    }
    execve(cpath, argv, envp);
    err = errno;
    free(envp);
    free(argv);
    free(cpath);
    return err;
}

void osh_sys_exit_raw(int32_t code) {
    _exit(code);
}

int32_t osh_sys_waitpid(int32_t pid, int32_t nohang, int32_t *out_pid, int32_t *out_kind, int32_t *out_val) {
    if (out_pid == NULL || out_kind == NULL || out_val == NULL) return EINVAL;
    *out_pid = 0;
    *out_kind = 0;
    *out_val = 0;
    int status = 0;
    int opts = nohang ? (WNOHANG | WUNTRACED) : 0;
#ifdef WCONTINUED
    if (nohang) opts |= WCONTINUED;
#endif
    pid_t rc;
    do {
        rc = waitpid((pid_t)pid, &status, opts);
    } while (rc < 0 && errno == EINTR && !osh_has_non_chld_pending());
    if (rc < 0) return errno;
    *out_pid = (int32_t)rc;
    if (rc == 0) {
        *out_kind = 0; /* running */
        return 0;
    }
    if (WIFEXITED(status)) {
        *out_kind = 1; /* exited */
        *out_val = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        *out_kind = 2; /* signaled */
        *out_val = WTERMSIG(status);
    } else if (WIFSTOPPED(status)) {
        *out_kind = 3; /* stopped */
        *out_val = WSTOPSIG(status);
#ifdef WCONTINUED
    } else if (WIFCONTINUED(status)) {
        *out_kind = 0; /* resumed / running */
#endif
    } else {
        *out_kind = 4; /* unknown */
        *out_val = status;
    }
    return 0;
}

/* Flags for osh_sys_waitpid_ex: bit 0 = WNOHANG, bit 1 = WUNTRACED, bit 2 = WCONTINUED.
 * out_kind: 0 = running, 1 = exited, 2 = signaled, 3 = stopped, 4 = unknown, 5 = continued. */
int32_t osh_sys_waitpid_ex(
    int32_t pid,
    int32_t flags,
    int32_t *out_pid,
    int32_t *out_kind,
    int32_t *out_val
) {
    if (out_pid == NULL || out_kind == NULL || out_val == NULL) return EINVAL;
    *out_pid = 0;
    *out_kind = 0;
    *out_val = 0;
    int status = 0;
    int opts = 0;
    if (flags & 1) opts |= WNOHANG;
    if (flags & 2) opts |= WUNTRACED;
#ifdef WCONTINUED
    if (flags & 4) opts |= WCONTINUED;
#endif
    pid_t rc;
    do {
        rc = waitpid((pid_t)pid, &status, opts);
    } while (rc < 0 && errno == EINTR && !osh_has_non_chld_pending());
    if (rc < 0) return errno;
    *out_pid = (int32_t)rc;
    if (rc == 0) {
        *out_kind = 0; /* running */
        return 0;
    }
    if (WIFEXITED(status)) {
        *out_kind = 1;
        *out_val = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        *out_kind = 2;
        *out_val = WTERMSIG(status);
    } else if (WIFSTOPPED(status)) {
        *out_kind = 3;
        *out_val = WSTOPSIG(status);
#ifdef WCONTINUED
    } else if (WIFCONTINUED(status)) {
        *out_kind = 5;
        *out_val = 0;
#endif
    } else {
        *out_kind = 4;
        *out_val = status;
    }
    return 0;
}

int32_t osh_sys_kill(int32_t pid, int32_t sig) {
    return (kill((pid_t)pid, sig) < 0) ? errno : 0;
}

int32_t osh_sys_getpid(void) {
    return (int32_t)getpid();
}

int32_t osh_sys_getppid(void) {
    return (int32_t)getppid();
}

int32_t osh_sys_clock_realtime_us(int64_t *out_sec, int64_t *out_usec) {
    if (out_sec == NULL || out_usec == NULL) return EINVAL;
    *out_sec = 0;
    *out_usec = 0;
    struct timeval tv;
    if (gettimeofday(&tv, NULL) < 0) return errno;
    *out_sec = (int64_t)tv.tv_sec;
    *out_usec = (int64_t)tv.tv_usec;
    return 0;
}

uint32_t osh_sys_getuid(void) {
    return (uint32_t)getuid();
}

uint32_t osh_sys_geteuid(void) {
    return (uint32_t)geteuid();
}

int32_t osh_sys_umask(uint32_t mask, int32_t set_new, uint32_t *out_old) {
    if (out_old == NULL) return EINVAL;
    mode_t old = umask((mode_t)mask);
    if (!set_new) {
        umask(old);
    }
    *out_old = (uint32_t)old;
    return 0;
}

int32_t osh_sys_chdir(const uint8_t *path, uint64_t len) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    int rc = chdir(cpath);
    int err = (rc < 0) ? errno : 0;
    if (err == 0) {
        g_cwd_epoch++;
    }
    free(cpath);
    return err;
}

int32_t osh_sys_getcwd(uint8_t *buf, uint64_t cap, uint64_t *out_len) {
    if (out_len == NULL) return EINVAL;
    *out_len = 0;
    if (cap == 0) return ERANGE;
    if (getcwd((char *)buf, (size_t)cap) == NULL) return errno;
    *out_len = (uint64_t)strlen((const char *)buf);
    return 0;
}

int32_t osh_sys_stat(
    const uint8_t *path, uint64_t len, int32_t follow_links,
    uint32_t *out_mode, int64_t *out_size, uint32_t *out_uid, uint32_t *out_gid, int64_t *out_mtime_sec,
    uint64_t *out_dev, uint64_t *out_ino, int64_t *out_atime_sec,
    int64_t *out_mtime_nsec, int64_t *out_atime_nsec
) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    struct stat st;
    int rc = follow_links ? stat(cpath, &st) : lstat(cpath, &st);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    if (rc < 0) return err;
    if (out_mode) *out_mode = (uint32_t)st.st_mode;
    if (out_size) *out_size = (int64_t)st.st_size;
    if (out_uid) *out_uid = (uint32_t)st.st_uid;
    if (out_gid) *out_gid = (uint32_t)st.st_gid;
    if (out_mtime_sec) *out_mtime_sec = (int64_t)st.st_mtime;
    if (out_dev) *out_dev = (uint64_t)st.st_dev;
    if (out_ino) *out_ino = (uint64_t)st.st_ino;
    if (out_atime_sec) *out_atime_sec = (int64_t)st.st_atime;
#ifdef __APPLE__
    if (out_mtime_nsec) *out_mtime_nsec = (int64_t)st.st_mtimespec.tv_nsec;
    if (out_atime_nsec) *out_atime_nsec = (int64_t)st.st_atimespec.tv_nsec;
#else
    if (out_mtime_nsec) *out_mtime_nsec = (int64_t)st.st_mtim.tv_nsec;
    if (out_atime_nsec) *out_atime_nsec = (int64_t)st.st_atim.tv_nsec;
#endif
    return 0;
}

int32_t osh_sys_stat_meta(
    const uint8_t *path, uint64_t len, int32_t follow_links,
    uint32_t *out_mode, uint32_t *out_uid, uint32_t *out_gid,
    uint64_t *out_nlink, int64_t *out_size,
    uint64_t *out_dev, uint64_t *out_ino,
    int64_t *out_atime_sec, int64_t *out_mtime_sec, int64_t *out_ctime_sec,
    int64_t *out_atime_nsec, int64_t *out_mtime_nsec, int64_t *out_ctime_nsec
) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    struct stat st;
    int rc = follow_links ? stat(cpath, &st) : lstat(cpath, &st);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    if (rc < 0) return err;
    if (out_mode) *out_mode = (uint32_t)st.st_mode;
    if (out_uid) *out_uid = (uint32_t)st.st_uid;
    if (out_gid) *out_gid = (uint32_t)st.st_gid;
    if (out_nlink) *out_nlink = (uint64_t)st.st_nlink;
    if (out_size) *out_size = (int64_t)st.st_size;
    if (out_dev) *out_dev = (uint64_t)st.st_dev;
    if (out_ino) *out_ino = (uint64_t)st.st_ino;
    if (out_atime_sec) *out_atime_sec = (int64_t)st.st_atime;
    if (out_mtime_sec) *out_mtime_sec = (int64_t)st.st_mtime;
    if (out_ctime_sec) *out_ctime_sec = (int64_t)st.st_ctime;
#ifdef __APPLE__
    if (out_atime_nsec) *out_atime_nsec = (int64_t)st.st_atimespec.tv_nsec;
    if (out_mtime_nsec) *out_mtime_nsec = (int64_t)st.st_mtimespec.tv_nsec;
    if (out_ctime_nsec) *out_ctime_nsec = (int64_t)st.st_ctimespec.tv_nsec;
#else
    if (out_atime_nsec) *out_atime_nsec = (int64_t)st.st_atim.tv_nsec;
    if (out_mtime_nsec) *out_mtime_nsec = (int64_t)st.st_mtim.tv_nsec;
    if (out_ctime_nsec) *out_ctime_nsec = (int64_t)st.st_ctim.tv_nsec;
#endif
    return 0;
}

int32_t osh_sys_access(const uint8_t *path, uint64_t len, int32_t mode_mask) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    int mode = F_OK;
    if (mode_mask & OSH_R_OK) mode |= R_OK;
    if (mode_mask & OSH_W_OK) mode |= W_OK;
    if (mode_mask & OSH_X_OK) mode |= X_OK;
    int rc = access(cpath, mode);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    return err;
}

int32_t osh_sys_readdir(
    const uint8_t *path, uint64_t len,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_written, uint64_t *out_needed
) {
    if (out_written == NULL || out_needed == NULL) return EINVAL;
    *out_written = 0;
    *out_needed = 0;
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    DIR *dir = opendir(cpath);
    int err = (dir == NULL) ? errno : 0;
    free(cpath);
    if (dir == NULL) return err;

    uint64_t needed = 0;
    uint64_t written = 0;
    errno = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        size_t n = strlen(ent->d_name);
        uint64_t rec = (uint64_t)n + 1;
        needed += rec;
        if (written + rec <= out_cap) {
            memcpy(out_buf + written, ent->d_name, n);
            out_buf[written + n] = 0;
            written += rec;
        }
        errno = 0;
    }
    err = errno;
    closedir(dir);
    if (err != 0) return err;
    *out_written = written;
    *out_needed = needed;
    return 0;
}

int32_t osh_sys_signal_install(int32_t sig, int32_t action) {
    if (sig < 1 || sig > 63) return EINVAL;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    if (action == 0) {
        sa.sa_handler = SIG_DFL;
    } else if (action == 1) {
        sa.sa_handler = SIG_IGN;
    } else {
        sa.sa_handler = osh_signal_handler;
    }
    if (sigaction(sig, &sa, NULL) < 0) return errno;
    return 0;
}

int32_t osh_sys_sig_disposition(int32_t sig, int32_t *out_disp) {
    if (out_disp == NULL) return EINVAL;
    *out_disp = 0;
    if (sig < 1 || sig > 63) return EINVAL;
    struct sigaction old;
    memset(&old, 0, sizeof(old));
    if (sigaction(sig, NULL, &old) < 0) return errno;
    if ((old.sa_flags & SA_SIGINFO) != 0) {
        *out_disp = 2;
    } else if (old.sa_handler == SIG_DFL) {
        *out_disp = 0;
    } else if (old.sa_handler == SIG_IGN) {
        *out_disp = 1;
    } else {
        *out_disp = 2;
    }
    return 0;
}

uint64_t osh_sys_signal_take_pending(void) {
    return atomic_exchange_explicit(&g_pending_signals, 0, memory_order_acq_rel);
}

void osh_sys_signal_clear_pending(void) {
    atomic_store_explicit(&g_pending_signals, 0, memory_order_release);
    atomic_store_explicit(&g_sigchld_count, 0, memory_order_release);
}

uint64_t osh_sys_signal_peek_pending(void) {
    return atomic_load_explicit(&g_pending_signals, memory_order_acquire);
}

void osh_sys_signal_clear_sig(int32_t sig) {
    if (sig < 1 || sig > 63) return;
    atomic_fetch_and_explicit(&g_pending_signals, ~((uint64_t)1 << (sig - 1)), memory_order_acq_rel);
}

uint64_t osh_sys_take_sigchld_count(void) {
    return atomic_exchange_explicit(&g_sigchld_count, 0, memory_order_acq_rel);
}

void osh_sys_clear_sigchld_count(void) {
    atomic_store_explicit(&g_sigchld_count, 0, memory_order_release);
}

uint64_t osh_sys_signal_pending_addr(void) {
    return (uint64_t)(uintptr_t)&g_pending_signals;
}

int32_t osh_sys_signal_num_by_name(const uint8_t *name, uint64_t len, int32_t *out_sig) {
    if (out_sig == NULL) return EINVAL;
    *out_sig = 0;
    if (len == 0) return EINVAL;
    /* Strip optional SIG prefix */
    if (len > 3 &&
        (name[0] == 'S' || name[0] == 's') &&
        (name[1] == 'I' || name[1] == 'i') &&
        (name[2] == 'G' || name[2] == 'g')) {
        name += 3;
        len -= 3;
    }
    char buf[32];
    if (len == 0 || len >= sizeof(buf)) return EINVAL;
    for (uint64_t i = 0; i < len; ++i) {
        uint8_t c = name[i];
        buf[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;
    }
    buf[len] = '\0';
    if (strcmp(buf, "EXIT") == 0) { *out_sig = 0; return 0; }
    if (strcmp(buf, "HUP") == 0) { *out_sig = SIGHUP; return 0; }
    if (strcmp(buf, "INT") == 0) { *out_sig = SIGINT; return 0; }
    if (strcmp(buf, "QUIT") == 0) { *out_sig = SIGQUIT; return 0; }
    if (strcmp(buf, "ILL") == 0) { *out_sig = SIGILL; return 0; }
    if (strcmp(buf, "ABRT") == 0) { *out_sig = SIGABRT; return 0; }
    if (strcmp(buf, "FPE") == 0) { *out_sig = SIGFPE; return 0; }
    if (strcmp(buf, "KILL") == 0) { *out_sig = SIGKILL; return 0; }
    if (strcmp(buf, "SEGV") == 0) { *out_sig = SIGSEGV; return 0; }
    if (strcmp(buf, "PIPE") == 0) { *out_sig = SIGPIPE; return 0; }
    if (strcmp(buf, "ALRM") == 0) { *out_sig = SIGALRM; return 0; }
    if (strcmp(buf, "TERM") == 0) { *out_sig = SIGTERM; return 0; }
    if (strcmp(buf, "USR1") == 0) { *out_sig = SIGUSR1; return 0; }
    if (strcmp(buf, "USR2") == 0) { *out_sig = SIGUSR2; return 0; }
    if (strcmp(buf, "CHLD") == 0) { *out_sig = SIGCHLD; return 0; }
    if (strcmp(buf, "CONT") == 0) { *out_sig = SIGCONT; return 0; }
    if (strcmp(buf, "STOP") == 0) { *out_sig = SIGSTOP; return 0; }
    if (strcmp(buf, "TSTP") == 0) { *out_sig = SIGTSTP; return 0; }
    if (strcmp(buf, "TTIN") == 0) { *out_sig = SIGTTIN; return 0; }
    if (strcmp(buf, "TTOU") == 0) { *out_sig = SIGTTOU; return 0; }
#ifdef SIGTRAP
    if (strcmp(buf, "TRAP") == 0) { *out_sig = SIGTRAP; return 0; }
#endif
#ifdef SIGIOT
    if (strcmp(buf, "IOT") == 0) { *out_sig = SIGIOT; return 0; }
#endif
#ifdef SIGBUS
    if (strcmp(buf, "BUS") == 0) { *out_sig = SIGBUS; return 0; }
#endif
#ifdef SIGSTKFLT
    if (strcmp(buf, "STKFLT") == 0) { *out_sig = SIGSTKFLT; return 0; }
#endif
#ifdef SIGCLD
    if (strcmp(buf, "CLD") == 0) { *out_sig = SIGCLD; return 0; }
#endif
#ifdef SIGURG
    if (strcmp(buf, "URG") == 0) { *out_sig = SIGURG; return 0; }
#endif
#ifdef SIGXCPU
    if (strcmp(buf, "XCPU") == 0) { *out_sig = SIGXCPU; return 0; }
#endif
#ifdef SIGXFSZ
    if (strcmp(buf, "XFSZ") == 0) { *out_sig = SIGXFSZ; return 0; }
#endif
#ifdef SIGVTALRM
    if (strcmp(buf, "VTALRM") == 0) { *out_sig = SIGVTALRM; return 0; }
#endif
#ifdef SIGPROF
    if (strcmp(buf, "PROF") == 0) { *out_sig = SIGPROF; return 0; }
#endif
#ifdef SIGWINCH
    if (strcmp(buf, "WINCH") == 0) { *out_sig = SIGWINCH; return 0; }
#endif
#ifdef SIGIO
    if (strcmp(buf, "IO") == 0) { *out_sig = SIGIO; return 0; }
#endif
#ifdef SIGPOLL
    if (strcmp(buf, "POLL") == 0) { *out_sig = SIGPOLL; return 0; }
#endif
#ifdef SIGPWR
    if (strcmp(buf, "PWR") == 0) { *out_sig = SIGPWR; return 0; }
#endif
#ifdef SIGSYS
    if (strcmp(buf, "SYS") == 0) { *out_sig = SIGSYS; return 0; }
#endif
#ifdef SIGEMT
    if (strcmp(buf, "EMT") == 0) { *out_sig = SIGEMT; return 0; }
#endif
#ifdef SIGINFO
    if (strcmp(buf, "INFO") == 0) { *out_sig = SIGINFO; return 0; }
#endif
#if defined(SIGRTMIN) && defined(SIGRTMAX)
    if (strcmp(buf, "RTMIN") == 0) { *out_sig = SIGRTMIN; return 0; }
    if (strncmp(buf, "RTMIN+", 6) == 0 && len > 6) {
        int off = 0;
        for (uint64_t i = 6; i < len; ++i) {
            if (buf[i] < '0' || buf[i] > '9' || off > 1000) return EINVAL;
            off = off * 10 + (buf[i] - '0');
        }
        int s = SIGRTMIN + off;
        if (s >= SIGRTMIN && s <= SIGRTMAX) { *out_sig = s; return 0; }
        return EINVAL;
    }
    if (strcmp(buf, "RTMAX") == 0) { *out_sig = SIGRTMAX; return 0; }
    if (strncmp(buf, "RTMAX-", 6) == 0 && len > 6) {
        int off = 0;
        for (uint64_t i = 6; i < len; ++i) {
            if (buf[i] < '0' || buf[i] > '9' || off > 1000) return EINVAL;
            off = off * 10 + (buf[i] - '0');
        }
        int s = SIGRTMAX - off;
        if (s >= SIGRTMIN && s <= SIGRTMAX) { *out_sig = s; return 0; }
        return EINVAL;
    }
#endif
    return EINVAL;
}

int32_t osh_sys_environ_pack(
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_written, uint64_t *out_needed
) {
    if (out_written == NULL || out_needed == NULL) return EINVAL;
    *out_written = 0;
    *out_needed = 0;
    char **env = osh_environ();
    if (env == NULL) return 0;
    uint64_t needed = 0;
    uint64_t written = 0;
    for (size_t i = 0; env[i] != NULL; ++i) {
        size_t n = strlen(env[i]);
        uint64_t rec = (uint64_t)n + 1;
        needed += rec;
        if (written + rec <= out_cap) {
            memcpy(out_buf + written, env[i], n);
            out_buf[written + n] = 0;
            written += rec;
        }
    }
    *out_written = written;
    *out_needed = needed;
    return 0;
}

int32_t osh_sys_errno_kind(int32_t code) {
    if (code == EINTR) return 1;
    if (code == ENOENT) return 2;
    if (code == EACCES || code == EPERM) return 3;
    if (code == ENOEXEC) return 4;
    if (code == ECHILD) return 5;
    if (code == EBADF) return 6;
    if (code == EPIPE) return 7;
    if (code == EEXIST) return 8;
    if (code == EISDIR) return 9;
    if (code == ENOTDIR) return 10;
    if (code == EMFILE || code == ENFILE) return 11;
    if (code == EINVAL) return 12;
    if (code == EAGAIN) return 13;
    return 0;
}

static int set_sig_disposition(int sig, void (*handler)(int)) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sa.sa_handler = handler;
    return (sigaction(sig, &sa, NULL) < 0) ? errno : 0;
}

static int set_jobctl_sigs(void (*handler)(int)) {
    static const int k_sigs[] = { SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU };
    for (size_t i = 0; i < sizeof(k_sigs) / sizeof(k_sigs[0]); ++i) {
        int err = set_sig_disposition(k_sigs[i], handler);
        if (err != 0) return err;
    }
    return 0;
}

int32_t osh_sys_setpgid(int32_t pid, int32_t pgid) {
    return (setpgid((pid_t)pid, (pid_t)pgid) < 0) ? errno : 0;
}

int32_t osh_sys_getpgrp(void) {
    return (int32_t)getpgrp();
}

int32_t osh_sys_tcsetpgrp(int32_t fd, int32_t pgrp) {
    int rc;
    do {
        rc = tcsetpgrp(fd, (pid_t)pgrp);
    } while (rc < 0 && errno == EINTR);
    return (rc < 0) ? errno : 0;
}

int32_t osh_sys_tcgetpgrp(int32_t fd, int32_t *out_pgrp) {
    if (out_pgrp == NULL) return EINVAL;
    *out_pgrp = -1;
    pid_t pgrp = tcgetpgrp(fd);
    if (pgrp < 0) return errno;
    *out_pgrp = (int32_t)pgrp;
    return 0;
}

int32_t osh_sys_sig_ignore_jobctl(void) {
    return set_jobctl_sigs(SIG_IGN);
}

int32_t osh_sys_sig_reset_child(void) {
    return set_jobctl_sigs(SIG_DFL);
}

/* Replaces the current process image via execve while temporarily resetting
 * signals in `reset_mask` (bit `sig - 1` for signals 1..63, matching
 * `osh_sys_signal_take_pending`) to SIG_DFL. On failure, restores every saved
 * sigaction before returning errno so interactive callers keep dispositions. */
int32_t osh_sys_execve_restore_sigs(
    const uint8_t *path, uint64_t path_len,
    const uint8_t *argv_nul, uint64_t argv_len,
    const uint8_t *envp_nul, uint64_t envp_len,
    uint64_t reset_mask
) {
    if (g_agent_cap.active) {
        osh_agent_cap_spill();
    }
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
    char **argv = NULL;
    char **envp = NULL;
    int err = parse_nul_list(argv_nul, argv_len, &argv);
    if (err != 0) {
        free(cpath);
        return err;
    }
    err = parse_nul_list(envp_nul, envp_len, &envp);
    if (err != 0) {
        free(argv);
        free(cpath);
        return err;
    }

    int saved_sigs[63];
    struct sigaction saved_actions[63];
    size_t saved_len = 0;

    for (int sig = 1; sig <= 63 && reset_mask != 0; ++sig) {
        uint64_t bit = (uint64_t)1 << (sig - 1);
        if ((reset_mask & bit) == 0) continue;
        reset_mask &= ~bit;
        struct sigaction dfl;
        memset(&dfl, 0, sizeof(dfl));
        sigemptyset(&dfl.sa_mask);
        dfl.sa_flags = 0;
        dfl.sa_handler = SIG_DFL;
        struct sigaction prev;
        if (sigaction(sig, &dfl, &prev) == 0) {
            saved_sigs[saved_len] = sig;
            saved_actions[saved_len] = prev;
            ++saved_len;
        }
    }

    execve(cpath, argv, envp);
    err = errno;

    for (size_t i = 0; i < saved_len; ++i) {
        (void)sigaction(saved_sigs[i], &saved_actions[i], NULL);
    }

    free(envp);
    free(argv);
    free(cpath);
    return err;
}

#define OSH_TERMIOS_MAX_RETRIES 8

static int tcgetattr_retry(int fd, struct termios *out) {
    for (int attempt = 0; attempt <= OSH_TERMIOS_MAX_RETRIES; ++attempt) {
        if (tcgetattr(fd, out) == 0) return 0;
        if (errno != EINTR || attempt == OSH_TERMIOS_MAX_RETRIES) return errno;
    }
    return EINTR;
}

static int tcsetattr_retry(int fd, const struct termios *tio) {
    for (int attempt = 0; attempt <= OSH_TERMIOS_MAX_RETRIES; ++attempt) {
        if (tcsetattr(fd, TCSANOW, tio) == 0) return 0;
        if (errno != EINTR || attempt == OSH_TERMIOS_MAX_RETRIES) return errno;
    }
    return EINTR;
}

int32_t osh_sys_tty_get_termios(
    int32_t fd,
    uint8_t *out_saved, uint64_t saved_cap,
    uint64_t *out_saved_len
) {
    if (out_saved_len == NULL) return EINVAL;
    *out_saved_len = (uint64_t)sizeof(struct termios);
    if (out_saved == NULL || saved_cap < (uint64_t)sizeof(struct termios)) {
        return ERANGE;
    }
    struct termios orig;
    int err = tcgetattr_retry(fd, &orig);
    if (err != 0) return err;
    memcpy(out_saved, &orig, sizeof(orig));
    return 0;
}

int32_t osh_sys_tty_raw_enter(
    int32_t fd,
    uint8_t *out_saved, uint64_t saved_cap,
    uint64_t *out_saved_len
) {
    if (out_saved_len == NULL) return EINVAL;
    *out_saved_len = (uint64_t)sizeof(struct termios);
    if (out_saved == NULL || saved_cap < (uint64_t)sizeof(struct termios)) {
        return ERANGE;
    }
    struct termios orig;
    int err = tcgetattr_retry(fd, &orig);
    if (err != 0) return err;

    struct termios raw = orig;
    cfmakeraw(&raw);
    /* Preserve output post-processing (OPOST/ONLCR) so \n translates to \r\n. */
    raw.c_oflag = orig.c_oflag;
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;

    err = tcsetattr_retry(fd, &raw);
    if (err != 0) return err;

    memcpy(out_saved, &orig, sizeof(orig));
    return 0;
}

int32_t osh_sys_tty_raw_restore(int32_t fd, const uint8_t *saved, uint64_t saved_len) {
    if (saved == NULL || saved_len != (uint64_t)sizeof(struct termios)) {
        return EINVAL;
    }
    struct termios orig;
    memcpy(&orig, saved, sizeof(orig));
    return tcsetattr_retry(fd, &orig);
}

int32_t osh_sys_tty_has_onlcr(int32_t fd) {
    struct termios tio;
    if (tcgetattr_retry(fd, &tio) != 0) return 1;
#ifdef ONLCR
    return (tio.c_oflag & ONLCR) != 0 ? 1 : 0;
#else
    return 1;
#endif
}

int32_t osh_sys_clone_tty(const uint8_t *path, uint64_t path_len, int32_t *out_pid) {
    if (out_pid == NULL || path == NULL || path_len == 0) return EINVAL;
    *out_pid = -1;
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
    int fd = -1;
    for (int attempt = 0; attempt <= OSH_TERMIOS_MAX_RETRIES; ++attempt) {
        fd = open(cpath, O_RDWR | O_NOCTTY);
        if (fd >= 0) break;
        if (errno != EINTR || attempt == OSH_TERMIOS_MAX_RETRIES) {
            int err = errno;
            free(cpath);
            return err;
        }
    }
    free(cpath);
    pid_t pid = fork();
    if (pid < 0) {
        int err = errno;
        close(fd);
        return err;
    }
    if (pid > 0) {
        close(fd);
        *out_pid = (int32_t)pid;
        return 0;
    }
    g_mem_cap_depth = 0;
    osh_agent_cap_clear_child();
    (void)setsid();
    (void)ioctl(fd, TIOCSCTTY, 0);
    (void)dup2(fd, STDIN_FILENO);
    (void)dup2(fd, STDOUT_FILENO);
    (void)dup2(fd, STDERR_FILENO);
    if (fd > STDERR_FILENO) {
        close(fd);
    }
    *out_pid = 0;
    return 0;
}

int32_t osh_sys_tty_set_echo(int32_t fd, int32_t echo_on, int32_t *out_prev) {
    struct termios tio;
    int err = tcgetattr_retry(fd, &tio);
    if (err != 0) return err;
    if (out_prev != NULL) *out_prev = (tio.c_lflag & ECHO) ? 1 : 0;
    tcflag_t want = echo_on ? (tio.c_lflag | ECHO) : (tio.c_lflag & (tcflag_t)~ECHO);
    if (want != tio.c_lflag) {
        tio.c_lflag = want;
        return tcsetattr_retry(fd, &tio);
    }
    return 0;
}

int32_t osh_sys_tty_winsize(int32_t fd, uint32_t *out_cols, uint32_t *out_rows) {
    if (out_cols == NULL || out_rows == NULL) return EINVAL;
    *out_cols = 0;
    *out_rows = 0;
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    if (ioctl(fd, TIOCGWINSZ, &ws) < 0) return errno;
    *out_cols = (uint32_t)ws.ws_col;
    *out_rows = (uint32_t)ws.ws_row;
    return 0;
}

int32_t osh_sys_tty_set_winsize(int32_t fd, uint32_t cols, uint32_t rows) {
    if (cols > 65535u || rows > 65535u) return EINVAL;
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    ws.ws_col = (unsigned short)cols;
    ws.ws_row = (unsigned short)rows;
    if (ioctl(fd, TIOCSWINSZ, &ws) < 0) return errno;
    return 0;
}

int32_t osh_sys_pty_open(int32_t *out_master, int32_t *out_slave) {
    if (out_master == NULL || out_slave == NULL) return EINVAL;
    *out_master = -1;
    *out_slave = -1;

    int flags = O_RDWR | O_NOCTTY;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    int master = posix_openpt(flags);
    if (master < 0) return errno;
#ifndef O_CLOEXEC
    {
        int fl = fcntl(master, F_GETFD);
        if (fl >= 0) fcntl(master, F_SETFD, fl | FD_CLOEXEC);
    }
#endif
    if (grantpt(master) != 0 || unlockpt(master) != 0) {
        int err = errno;
        close(master);
        return err;
    }

    char slave_name[256];
#if defined(__linux__)
    int prc = ptsname_r(master, slave_name, sizeof(slave_name));
    if (prc != 0) {
        close(master);
        return prc;
    }
#else
    char *pn = ptsname(master);
    if (pn == NULL) {
        int err = errno;
        close(master);
        return err;
    }
    size_t plen = strlen(pn);
    if (plen >= sizeof(slave_name)) {
        close(master);
        return ERANGE;
    }
    memcpy(slave_name, pn, plen + 1);
#endif

    int slave = -1;
    for (int attempt = 0; attempt <= OSH_TERMIOS_MAX_RETRIES; ++attempt) {
        slave = open(slave_name, flags);
        if (slave >= 0) break;
        if (errno != EINTR || attempt == OSH_TERMIOS_MAX_RETRIES) {
            int err = errno;
            close(master);
            return err;
        }
    }
#ifndef O_CLOEXEC
    {
        int fl = fcntl(slave, F_GETFD);
        if (fl >= 0) fcntl(slave, F_SETFD, fl | FD_CLOEXEC);
    }
#endif
    *out_master = (int32_t)master;
    *out_slave = (int32_t)slave;
    return 0;
}

int32_t osh_sys_pty_setup_ctty(int32_t slave_fd) {
    if (setsid() < 0) return errno;
    for (int attempt = 0; attempt <= OSH_TERMIOS_MAX_RETRIES; ++attempt) {
        if (ioctl(slave_fd, TIOCSCTTY, 0) == 0) return 0;
        if (errno != EINTR || attempt == OSH_TERMIOS_MAX_RETRIES) return errno;
    }
    return EINTR;
}

int32_t osh_sys_zpty_spawn_env(
    const uint8_t *argv_nul, uint64_t argv_len,
    const uint8_t *envp_nul, uint64_t envp_len,
    int32_t *out_master, int32_t *out_pid
) {
    if (out_master == NULL || out_pid == NULL) return EINVAL;
    *out_master = -1;
    *out_pid = -1;
    char **argv = NULL;
    int err = parse_nul_list(argv_nul, argv_len, &argv);
    if (err != 0) return err;
    if (argv[0] == NULL || argv[0][0] == '\0') {
        free(argv);
        return EINVAL;
    }
    char **envp = NULL;
    if (envp_len > 0) {
        err = parse_nul_list(envp_nul, envp_len, &envp);
        if (err != 0) {
            free(argv);
            return err;
        }
    }

    int32_t master = -1;
    int32_t slave = -1;
    err = osh_sys_pty_open(&master, &slave);
    if (err != 0) {
        free(envp);
        free(argv);
        return err;
    }

    int32_t erp_r = -1;
    int32_t erp_w = -1;
    err = osh_sys_pipe(1, &erp_r, &erp_w);
    if (err != 0) {
        close(slave);
        close(master);
        free(envp);
        free(argv);
        return err;
    }

    if (g_agent_cap.active) {
        osh_agent_cap_spill();
    }
    pid_t pid = fork();
    if (pid < 0) {
        err = errno;
        close(erp_r);
        close(erp_w);
        close(slave);
        close(master);
        free(envp);
        free(argv);
        return err;
    }
    if (pid == 0) {
        osh_agent_cap_clear_child();
        close(erp_r);
        close(master);
        int32_t c_err = osh_sys_pty_setup_ctty(slave);
        if (c_err == 0) {
            if (dup2(slave, STDIN_FILENO) < 0 ||
                dup2(slave, STDOUT_FILENO) < 0 ||
                dup2(slave, STDERR_FILENO) < 0) {
                c_err = errno;
            }
        }
        if (slave > STDERR_FILENO) {
            close(slave);
        } else {
            (void)fcntl(slave, F_SETFD, 0);
        }
        if (c_err == 0) {
            /* PTY setup succeeded: close erp_w so parent returns success without waiting
             * on child execve/execvp failures (matching Zsh zpty child semantics). */
            close(erp_w);
            char **use_env = (envp != NULL) ? envp : osh_environ();
            (void)osh_sys_sig_reset_child();
            if (argv[1] == NULL && strpbrk(argv[0], " \t\n;|&<>()$`\"'\\") != NULL && access(argv[0], X_OK) != 0) {
                char *sh_argv[4];
                sh_argv[0] = (char *)"/bin/sh";
                sh_argv[1] = (char *)"-c";
                sh_argv[2] = argv[0];
                sh_argv[3] = NULL;
                execve("/bin/sh", sh_argv, use_env);
            } else if (envp != NULL) {
                if (strchr(argv[0], '/') != NULL) {
                    execve(argv[0], argv, envp);
                } else {
                    const char *path_val = NULL;
                    for (char **ep = envp; *ep != NULL; ++ep) {
                        if (strncmp(*ep, "PATH=", 5) == 0) {
                            path_val = *ep + 5;
                            break;
                        }
                    }
                    if (path_val == NULL) path_val = getenv("PATH");
                    if (path_val == NULL || path_val[0] == '\0') path_val = "/bin:/usr/bin";
                    size_t cmd_len = strlen(argv[0]);
                    int saved_err = ENOENT;
                    const char *p = path_val;
                    for (;;) {
                        const char *colon = strchr(p, ':');
                        size_t dlen = colon ? (size_t)(colon - p) : strlen(p);
                        char cand[PATH_MAX];
                        const char *dir = (dlen == 0) ? "." : p;
                        size_t use_dlen = (dlen == 0) ? 1 : dlen;
                        if (use_dlen + 1 + cmd_len + 1 <= sizeof(cand)) {
                            memcpy(cand, dir, use_dlen);
                            cand[use_dlen] = '/';
                            memcpy(cand + use_dlen + 1, argv[0], cmd_len + 1);
                            execve(cand, argv, envp);
                            if (errno != ENOENT && errno != ENOTDIR) {
                                saved_err = errno;
                            }
                        }
                        if (!colon) break;
                        p = colon + 1;
                    }
                    errno = saved_err;
                }
            } else {
                execvp(argv[0], argv);
            }
            _exit(127);
        }
        ssize_t wr = write(erp_w, &c_err, sizeof(c_err));
        (void)wr;
        close(erp_w);
        _exit(127);
    }

    free(envp);
    free(argv);
    close(slave);
    close(erp_w);

    int32_t child_err = 0;
    uint8_t *dst = (uint8_t *)&child_err;
    size_t got = 0;
    while (got < sizeof(child_err)) {
        ssize_t n = read(erp_r, dst + got, sizeof(child_err) - got);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        got += (size_t)n;
    }
    close(erp_r);

    if (got == sizeof(child_err) && child_err != 0) {
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        close(master);
        return child_err;
    }

    *out_master = master;
    *out_pid = (int32_t)pid;
    return 0;
}

int32_t osh_sys_zpty_spawn(
    const uint8_t *argv_nul, uint64_t argv_len,
    int32_t *out_master, int32_t *out_pid
) {
    return osh_sys_zpty_spawn_env(argv_nul, argv_len, NULL, 0, out_master, out_pid);
}

/* Polls multiple descriptors encoded as packed 32-bit little-endian integers in
 * `fds_le` (length = fd_count * 4). Writes per-fd readiness bitmask into
 * `out_ready` (1 = POLLIN, 2 = POLLHUP, 4 = POLLERR/POLLNVAL). */
int32_t osh_sys_poll_multi(
    const uint8_t *fds_le, uint64_t fds_len,
    int32_t timeout_ms,
    uint8_t *out_ready, uint64_t out_cap,
    uint64_t *out_ready_count
) {
    if (out_ready_count == NULL) return EINVAL;
    *out_ready_count = 0;
    if ((fds_len % 4) != 0) return EINVAL;
    uint64_t count = fds_len / 4;
    if (count == 0) {
        if (timeout_ms > 0) {
            int rc;
            for (;;) {
                rc = poll(NULL, 0, timeout_ms);
                if (rc < 0 && errno == EINTR) {
                    if (osh_has_non_chld_pending()) {
                        return EINTR;
                    }
                    continue;
                }
                break;
            }
            if (rc < 0) return errno;
        }
        return 0;
    }
    if (fds_le == NULL || out_ready == NULL || out_cap < count) return EINVAL;
    memset(out_ready, 0, (size_t)count);

    struct pollfd stack_pfds[64];
    struct pollfd *pfds = stack_pfds;
    int heap_alloc = 0;
    if (count > 64) {
        pfds = (struct pollfd *)calloc((size_t)count, sizeof(struct pollfd));
        if (pfds == NULL) return ENOMEM;
        heap_alloc = 1;
    }

    for (uint64_t i = 0; i < count; ++i) {
        uint32_t raw = (uint32_t)fds_le[i * 4]
            | ((uint32_t)fds_le[i * 4 + 1] << 8)
            | ((uint32_t)fds_le[i * 4 + 2] << 16)
            | ((uint32_t)fds_le[i * 4 + 3] << 24);
        int32_t fd = 0;
        memcpy(&fd, &raw, sizeof(fd));
        pfds[i].fd = (int)fd;
        pfds[i].events = POLLIN | POLLHUP | POLLERR;
        pfds[i].revents = 0;
    }

    int rc;
    for (;;) {
        rc = poll(pfds, (nfds_t)count, timeout_ms);
        if (rc < 0 && errno == EINTR) {
            if (osh_has_non_chld_pending()) {
                if (heap_alloc) free(pfds);
                return EINTR;
            }
            continue;
        }
        break;
    }
    if (rc < 0) {
        int err = errno;
        if (heap_alloc) free(pfds);
        return err;
    }

    uint64_t ready_count = 0;
    for (uint64_t i = 0; i < count; ++i) {
        short rev = pfds[i].revents;
        uint8_t flags = 0;
        if (rev & POLLIN) flags |= 1;
        if (rev & POLLHUP) flags |= 2;
        if (rev & (POLLERR | POLLNVAL)) flags |= 4;
        out_ready[i] = flags;
        if (flags != 0) ++ready_count;
    }
    *out_ready_count = ready_count;
    if (heap_alloc) free(pfds);
    return 0;
}

int32_t osh_sys_clock_realtime_ns(int64_t *out_sec, int64_t *out_nsec) {
    if (out_sec == NULL || out_nsec == NULL) return EINVAL;
    *out_sec = 0;
    *out_nsec = 0;
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) < 0) return errno;
    *out_sec = (int64_t)ts.tv_sec;
    *out_nsec = (int64_t)ts.tv_nsec;
    return 0;
}

int32_t osh_sys_clock_monotonic_ns(int64_t *out_sec, int64_t *out_nsec) {
    if (out_sec == NULL || out_nsec == NULL) return EINVAL;
    *out_sec = 0;
    *out_nsec = 0;
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return errno;
    *out_sec = (int64_t)ts.tv_sec;
    *out_nsec = (int64_t)ts.tv_nsec;
    return 0;
}

uint32_t osh_sys_getgid(void) {
    return (uint32_t)getgid();
}

uint32_t osh_sys_getegid(void) {
    return (uint32_t)getegid();
}

int32_t osh_sys_lstat_ext(
    const uint8_t *path, uint64_t len,
    uint32_t *out_mode, int64_t *out_size,
    uint32_t *out_uid, uint32_t *out_gid,
    uint64_t *out_nlink, uint64_t *out_dev, uint64_t *out_ino,
    int64_t *out_mtime_sec, int64_t *out_mtime_nsec,
    int64_t *out_atime_sec, int64_t *out_atime_nsec,
    int64_t *out_ctime_sec, int64_t *out_ctime_nsec
) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    struct stat st;
    int rc = lstat(cpath, &st);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    if (rc < 0) return err;
    if (out_mode) *out_mode = (uint32_t)st.st_mode;
    if (out_size) *out_size = (int64_t)st.st_size;
    if (out_uid) *out_uid = (uint32_t)st.st_uid;
    if (out_gid) *out_gid = (uint32_t)st.st_gid;
    if (out_nlink) *out_nlink = (uint64_t)st.st_nlink;
    if (out_dev) *out_dev = (uint64_t)st.st_dev;
    if (out_ino) *out_ino = (uint64_t)st.st_ino;
    if (out_mtime_sec) *out_mtime_sec = (int64_t)st.st_mtime;
    if (out_atime_sec) *out_atime_sec = (int64_t)st.st_atime;
    if (out_ctime_sec) *out_ctime_sec = (int64_t)st.st_ctime;
#ifdef __APPLE__
    if (out_mtime_nsec) *out_mtime_nsec = (int64_t)st.st_mtimespec.tv_nsec;
    if (out_atime_nsec) *out_atime_nsec = (int64_t)st.st_atimespec.tv_nsec;
    if (out_ctime_nsec) *out_ctime_nsec = (int64_t)st.st_ctimespec.tv_nsec;
#else
    if (out_mtime_nsec) *out_mtime_nsec = (int64_t)st.st_mtim.tv_nsec;
    if (out_atime_nsec) *out_atime_nsec = (int64_t)st.st_atim.tv_nsec;
    if (out_ctime_nsec) *out_ctime_nsec = (int64_t)st.st_ctim.tv_nsec;
#endif
    return 0;
}

/* Multi-fd read/write/except poll backing `zsh/zselect`.
 * Bitmask values: 1 = read (POLLIN), 2 = write (POLLOUT),
 * 4 = except/error/hup (POLLPRI | POLLERR | POLLHUP | POLLNVAL). */
int32_t osh_sys_poll_rwe(
    const uint8_t *fds_le, uint64_t fds_len,
    const uint8_t *events_mask, uint64_t events_len,
    int32_t timeout_ms,
    uint8_t *out_revents, uint64_t out_cap,
    uint64_t *out_ready_count
) {
    if (out_ready_count == NULL) return EINVAL;
    *out_ready_count = 0;
    if ((fds_len % 4) != 0) return EINVAL;
    uint64_t count = fds_len / 4;
    if (events_len < count) return EINVAL;
    if (count == 0) {
        if (timeout_ms > 0) {
            int rc;
            for (;;) {
                rc = poll(NULL, 0, timeout_ms);
                if (rc < 0 && errno == EINTR) {
                    if (osh_has_non_chld_pending()) {
                        return EINTR;
                    }
                    continue;
                }
                break;
            }
            if (rc < 0) return errno;
        }
        return 0;
    }
    if (fds_le == NULL || events_mask == NULL || out_revents == NULL || out_cap < count) {
        return EINVAL;
    }
    memset(out_revents, 0, (size_t)count);

    struct pollfd stack_pfds[64];
    struct pollfd *pfds = stack_pfds;
    int heap_alloc = 0;
    if (count > 64) {
        pfds = (struct pollfd *)calloc((size_t)count, sizeof(struct pollfd));
        if (pfds == NULL) return ENOMEM;
        heap_alloc = 1;
    }

    for (uint64_t i = 0; i < count; ++i) {
        uint32_t raw = (uint32_t)fds_le[i * 4]
            | ((uint32_t)fds_le[i * 4 + 1] << 8)
            | ((uint32_t)fds_le[i * 4 + 2] << 16)
            | ((uint32_t)fds_le[i * 4 + 3] << 24);
        int32_t fd = 0;
        memcpy(&fd, &raw, sizeof(fd));
        short ev = 0;
        if (events_mask[i] & 1) ev |= POLLIN;
        if (events_mask[i] & 2) ev |= POLLOUT;
        if (events_mask[i] & 4) ev |= POLLPRI;
        pfds[i].fd = (int)fd;
        pfds[i].events = ev;
        pfds[i].revents = 0;
    }

    int rc;
    for (;;) {
        rc = poll(pfds, (nfds_t)count, timeout_ms);
        if (rc < 0 && errno == EINTR) {
            if (osh_has_non_chld_pending()) {
                if (heap_alloc) free(pfds);
                return EINTR;
            }
            continue;
        }
        break;
    }
    if (rc < 0) {
        int err = errno;
        if (heap_alloc) free(pfds);
        return err;
    }

    uint64_t ready_count = 0;
    for (uint64_t i = 0; i < count; ++i) {
        short rev = pfds[i].revents;
        uint8_t flags = 0;
        if (rev & (POLLIN | POLLHUP)) flags |= (events_mask[i] & 1) ? 1 : 0;
        if (rev & POLLOUT) flags |= (events_mask[i] & 2) ? 2 : 0;
        if (rev & (POLLPRI | POLLERR | POLLNVAL)) flags |= 4;
        if ((rev & POLLHUP) && !(events_mask[i] & 1)) flags |= 4;
        out_revents[i] = flags;
        if (flags != 0) ++ready_count;
    }
    *out_ready_count = ready_count;
    if (heap_alloc) free(pfds);
    return 0;
}

/* Portable flock op bits (must match `osh/sys/zsh_extra_ops.blood`). */
#define OSH_FLOCK_SH 1
#define OSH_FLOCK_EX 2
#define OSH_FLOCK_UN 4
#define OSH_FLOCK_NB 8

int32_t osh_sys_flock(int32_t fd, int32_t op_mask) {
    int op = 0;
    if (op_mask & OSH_FLOCK_SH) op |= LOCK_SH;
    else if (op_mask & OSH_FLOCK_EX) op |= LOCK_EX;
    else if (op_mask & OSH_FLOCK_UN) op |= LOCK_UN;
    else return EINVAL;
    if (op_mask & OSH_FLOCK_NB) op |= LOCK_NB;
    int rc;
    do {
        rc = flock(fd, op);
    } while (rc < 0 && errno == EINTR);
    return (rc < 0) ? errno : 0;
}

int32_t osh_sys_unlink(const uint8_t *path, uint64_t len) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    int rc = unlink(cpath);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    return err;
}

int32_t osh_sys_rename(
    const uint8_t *old_path, uint64_t old_len,
    const uint8_t *new_path, uint64_t new_len
) {
    char *cold = dup_cstr(old_path, old_len);
    if (cold == NULL) return EINVAL;
    char *cnew = dup_cstr(new_path, new_len);
    if (cnew == NULL) {
        free(cold);
        return EINVAL;
    }
    int rc = rename(cold, cnew);
    int err = (rc < 0) ? errno : 0;
    free(cnew);
    free(cold);
    return err;
}

/* Queries supplementary group IDs and packs them as little-endian u32 values.
 * If `out_cap_bytes < needed * 4`, writes `*out_needed_count` and returns ERANGE. */
int32_t osh_sys_getgroups(
    uint8_t *out_gids_le, uint64_t out_cap_bytes,
    uint64_t *out_count, uint64_t *out_needed_count
) {
    if (out_count == NULL || out_needed_count == NULL) return EINVAL;
    *out_count = 0;
    *out_needed_count = 0;

    int needed = getgroups(0, NULL);
    if (needed < 0) return errno;
    *out_needed_count = (uint64_t)needed;
    if (needed == 0) return 0;

    uint64_t need_bytes = (uint64_t)needed * 4;
    if (out_gids_le == NULL || out_cap_bytes < need_bytes) {
        return ERANGE;
    }

    gid_t stack_gids[64];
    gid_t *gids = stack_gids;
    int heap_alloc = 0;
    if (needed > 64) {
        gids = (gid_t *)calloc((size_t)needed, sizeof(gid_t));
        if (gids == NULL) return ENOMEM;
        heap_alloc = 1;
    }

    int got = getgroups(needed, gids);
    if (got < 0) {
        int err = errno;
        if (heap_alloc) free(gids);
        return err;
    }

    for (int i = 0; i < got; ++i) {
        uint32_t g = (uint32_t)gids[i];
        out_gids_le[(size_t)i * 4]     = (uint8_t)(g & 0xffu);
        out_gids_le[(size_t)i * 4 + 1] = (uint8_t)((g >> 8) & 0xffu);
        out_gids_le[(size_t)i * 4 + 2] = (uint8_t)((g >> 16) & 0xffu);
        out_gids_le[(size_t)i * 4 + 3] = (uint8_t)((g >> 24) & 0xffu);
    }
    *out_count = (uint64_t)got;
    if (heap_alloc) free(gids);
    return 0;
}

int32_t osh_sys_getpwuid_name(
    uint32_t uid,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_len
) {
    if (out_len == NULL) return EINVAL;
    *out_len = 0;
    size_t buf_cap = 1024;
    for (int attempt = 0; attempt < 8; ++attempt) {
        char *buf = (char *)malloc(buf_cap);
        if (buf == NULL) return ENOMEM;
        struct passwd pwd;
        struct passwd *res = NULL;
        int rc = getpwuid_r((uid_t)uid, &pwd, buf, buf_cap, &res);
        if (rc == ERANGE) {
            free(buf);
            buf_cap *= 2;
            continue;
        }
        if (rc != 0) {
            free(buf);
            return rc;
        }
        if (res == NULL || res->pw_name == NULL) {
            free(buf);
            return ENOENT;
        }
        size_t n = strlen(res->pw_name);
        if (n > out_cap) {
            free(buf);
            return ERANGE;
        }
        if (n > 0) {
            if (out_buf == NULL) {
                free(buf);
                return EINVAL;
            }
            memcpy(out_buf, res->pw_name, n);
        }
        *out_len = (uint64_t)n;
        free(buf);
        return 0;
    }
    return ERANGE;
}

int32_t osh_sys_getgrgid_name(
    uint32_t gid,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_len
) {
    if (out_len == NULL) return EINVAL;
    *out_len = 0;
    size_t buf_cap = 1024;
    for (int attempt = 0; attempt < 8; ++attempt) {
        char *buf = (char *)malloc(buf_cap);
        if (buf == NULL) return ENOMEM;
        struct group grp;
        struct group *res = NULL;
        int rc = getgrgid_r((gid_t)gid, &grp, buf, buf_cap, &res);
        if (rc == ERANGE) {
            free(buf);
            buf_cap *= 2;
            continue;
        }
        if (rc != 0) {
            free(buf);
            return rc;
        }
        if (res == NULL || res->gr_name == NULL) {
            free(buf);
            return ENOENT;
        }
        size_t n = strlen(res->gr_name);
        if (n > out_cap) {
            free(buf);
            return ERANGE;
        }
        if (n > 0) {
            if (out_buf == NULL) {
                free(buf);
                return EINVAL;
            }
            memcpy(out_buf, res->gr_name, n);
        }
        *out_len = (uint64_t)n;
        free(buf);
        return 0;
    }
    return ERANGE;
}

int32_t osh_sys_getpwnam_home(
    const uint8_t *name, uint64_t name_len,
    uint32_t *out_uid, uint32_t *out_gid,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_len
) {
    if (out_uid == NULL || out_gid == NULL || out_len == NULL) return EINVAL;
    *out_uid = 0;
    *out_gid = 0;
    *out_len = 0;
    if (name == NULL || name_len == 0) return EINVAL;
    char *cname = dup_cstr(name, name_len);
    if (cname == NULL) return EINVAL;
    size_t buf_cap = 1024;
    for (int attempt = 0; attempt < 8; ++attempt) {
        char *buf = (char *)malloc(buf_cap);
        if (buf == NULL) {
            free(cname);
            return ENOMEM;
        }
        struct passwd pwd;
        struct passwd *res = NULL;
        int rc = getpwnam_r(cname, &pwd, buf, buf_cap, &res);
        if (rc == ERANGE) {
            free(buf);
            buf_cap *= 2;
            continue;
        }
        if (rc != 0) {
            free(buf);
            free(cname);
            return rc;
        }
        if (res == NULL || res->pw_dir == NULL) {
            free(buf);
            free(cname);
            return ENOENT;
        }
        size_t n = strlen(res->pw_dir);
        if (n > out_cap) {
            free(buf);
            free(cname);
            return ERANGE;
        }
        if (n > 0) {
            if (out_buf == NULL) {
                free(buf);
                free(cname);
                return EINVAL;
            }
            memcpy(out_buf, res->pw_dir, n);
        }
        *out_uid = (uint32_t)res->pw_uid;
        *out_gid = (uint32_t)res->pw_gid;
        *out_len = (uint64_t)n;
        free(buf);
        free(cname);
        return 0;
    }
    free(cname);
    return ERANGE;
}

/* Resolves `path` via POSIX realpath(3) into `out_buf`.
 * If `out_cap < needed`, writes `*out_needed` and returns ERANGE. */
int32_t osh_sys_realpath(
    const uint8_t *path, uint64_t path_len,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_written, uint64_t *out_needed
) {
    if (out_written == NULL || out_needed == NULL) return EINVAL;
    *out_written = 0;
    *out_needed = 0;
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return path_len > 0 ? EINVAL : ENOENT;
    char *resolved = realpath(cpath, NULL);
    int err = (resolved == NULL) ? errno : 0;
    free(cpath);
    if (resolved == NULL) return err;
    uint64_t n = (uint64_t)strlen(resolved);
    *out_needed = n;
    if (out_buf == NULL || out_cap < n) {
        free(resolved);
        return ERANGE;
    }
    if (n > 0) memcpy(out_buf, resolved, (size_t)n);
    *out_written = n;
    free(resolved);
    return 0;
}

int32_t osh_sys_mkdir(const uint8_t *path, uint64_t len, uint32_t mode) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return len > 0 ? EINVAL : ENOENT;
    int rc = mkdir(cpath, (mode_t)mode);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    return err;
}

int32_t osh_sys_rmdir(const uint8_t *path, uint64_t len) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    int rc = rmdir(cpath);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    return err;
}

int32_t osh_sys_chmod(const uint8_t *path, uint64_t len, uint32_t mode) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    int rc = chmod(cpath, (mode_t)mode);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    return err;
}

int32_t osh_sys_symlink(
    const uint8_t *target, uint64_t target_len,
    const uint8_t *link_path, uint64_t link_len
) {
    char *ctarget = dup_cstr(target, target_len);
    if (ctarget == NULL) return EINVAL;
    char *clink = dup_cstr(link_path, link_len);
    if (clink == NULL) {
        free(ctarget);
        return EINVAL;
    }
    int rc = symlink(ctarget, clink);
    int err = (rc < 0) ? errno : 0;
    free(clink);
    free(ctarget);
    return err;
}

int32_t osh_sys_readlink(
    const uint8_t *path, uint64_t len,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_len
) {
    if (out_len == NULL) return EINVAL;
    *out_len = 0;
    if (out_buf == NULL || out_cap == 0) return ERANGE;
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    ssize_t n = readlink(cpath, (char *)out_buf, (size_t)out_cap);
    int err = (n < 0) ? errno : 0;
    free(cpath);
    if (n < 0) return err;
    if ((uint64_t)n >= out_cap) return ERANGE;
    *out_len = (uint64_t)n;
    return 0;
}

int32_t osh_sys_link(
    const uint8_t *old_path, uint64_t old_len,
    const uint8_t *new_path, uint64_t new_len
) {
    char *cold = dup_cstr(old_path, old_len);
    if (cold == NULL) return EINVAL;
    char *cnew = dup_cstr(new_path, new_len);
    if (cnew == NULL) {
        free(cold);
        return EINVAL;
    }
    int rc = link(cold, cnew);
    int err = (rc < 0) ? errno : 0;
    free(cnew);
    free(cold);
    return err;
}

static void set_fd_cloexec(int fd) {
    int fl = fcntl(fd, F_GETFD);
    if (fl >= 0) (void)fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
}

static int make_socket_cloexec(int domain, int type, int protocol) {
    int fd;
#if defined(SOCK_CLOEXEC)
    fd = socket(domain, type | SOCK_CLOEXEC, protocol);
    if (fd >= 0) return fd;
    if (errno != EINVAL) return -1;
#endif
    fd = socket(domain, type, protocol);
    if (fd >= 0) set_fd_cloexec(fd);
    return fd;
}

int32_t osh_sys_tcp_connect(const uint8_t *host, uint64_t host_len, uint32_t port, int32_t *out_fd) {
    if (out_fd == NULL) return EINVAL;
    *out_fd = -1;
    char *chost = dup_cstr(host, host_len);
    if (chost == NULL) return EINVAL;
    char port_buf[16];
    snprintf(port_buf, sizeof(port_buf), "%u", (unsigned)port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = NULL;
    int grc = getaddrinfo(chost, port_buf, &hints, &res);
    free(chost);
    if (grc != 0 || res == NULL) {
        return (grc == EAI_SYSTEM && errno != 0) ? errno : EHOSTUNREACH;
    }

    int last_err = ECONNREFUSED;
    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = make_socket_cloexec(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            last_err = errno;
            continue;
        }
        int rc;
        do {
            rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        } while (rc < 0 && errno == EINTR);
        if (rc == 0) {
            freeaddrinfo(res);
            *out_fd = (int32_t)fd;
            return 0;
        }
        last_err = errno;
        close(fd);
    }
    freeaddrinfo(res);
    return last_err;
}

int32_t osh_sys_tcp_listen(const uint8_t *host, uint64_t host_len, uint32_t port, int32_t backlog, int32_t *out_fd) {
    if (out_fd == NULL) return EINVAL;
    *out_fd = -1;
    char *chost = NULL;
    if (host_len > 0) {
        chost = dup_cstr(host, host_len);
        if (chost == NULL) return EINVAL;
    }
    char port_buf[16];
    snprintf(port_buf, sizeof(port_buf), "%u", (unsigned)port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    struct addrinfo *res = NULL;
    int grc = getaddrinfo(chost, port_buf, &hints, &res);
    free(chost);
    if (grc != 0 || res == NULL) {
        return (grc == EAI_SYSTEM && errno != 0) ? errno : EADDRNOTAVAIL;
    }

    int last_err = EADDRINUSE;
    int qlen = (backlog > 0) ? backlog : 16;
    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        int fd = make_socket_cloexec(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            last_err = errno;
            continue;
        }
        int one = 1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && listen(fd, qlen) == 0) {
            freeaddrinfo(res);
            *out_fd = (int32_t)fd;
            return 0;
        }
        last_err = errno;
        close(fd);
    }
    freeaddrinfo(res);
    return last_err;
}

int32_t osh_sys_unix_connect(const uint8_t *path, uint64_t path_len, int32_t *out_fd) {
    if (out_fd == NULL) return EINVAL;
    *out_fd = -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    if (path_len == 0 || path_len >= sizeof(addr.sun_path)) return EINVAL;
    for (uint64_t i = 0; i < path_len; ++i) {
        if (path[i] == 0) return EINVAL;
    }
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, (size_t)path_len);
    int fd = make_socket_cloexec(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return errno;
    int rc;
    do {
        rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    } while (rc < 0 && errno == EINTR);
    if (rc < 0) {
        int err = errno;
        close(fd);
        return err;
    }
    *out_fd = (int32_t)fd;
    return 0;
}

int32_t osh_sys_unix_listen(const uint8_t *path, uint64_t path_len, int32_t backlog, int32_t *out_fd) {
    if (out_fd == NULL) return EINVAL;
    *out_fd = -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    if (path_len == 0 || path_len >= sizeof(addr.sun_path)) return EINVAL;
    for (uint64_t i = 0; i < path_len; ++i) {
        if (path[i] == 0) return EINVAL;
    }
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, (size_t)path_len);
    int fd = make_socket_cloexec(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return errno;
    int qlen = (backlog > 0) ? backlog : 16;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(fd, qlen) < 0) {
        int err = errno;
        close(fd);
        return err;
    }
    *out_fd = (int32_t)fd;
    return 0;
}

int32_t osh_sys_accept(int32_t listen_fd, int32_t *out_fd) {
    if (out_fd == NULL) return EINVAL;
    *out_fd = -1;
    int cfd;
    for (;;) {
#if defined(__linux__) && defined(SOCK_CLOEXEC)
        cfd = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC);
#else
        cfd = accept(listen_fd, NULL, NULL);
#endif
        if (cfd < 0 && errno == EINTR) {
            if (atomic_load_explicit(&g_pending_signals, memory_order_acquire) != 0) {
                return EINTR;
            }
            continue;
        }
        break;
    }
    if (cfd < 0) return errno;
#if !(defined(__linux__) && defined(SOCK_CLOEXEC))
    set_fd_cloexec(cfd);
#endif
    *out_fd = (int32_t)cfd;
    return 0;
}

int32_t osh_sys_shutdown(int32_t fd, int32_t how) {
    int mode = SHUT_RDWR;
    if (how == 0) mode = SHUT_RD;
    else if (how == 1) mode = SHUT_WR;
    else if (how == 2) mode = SHUT_RDWR;
    else return EINVAL;
    return (shutdown(fd, mode) < 0) ? errno : 0;
}

int32_t osh_sys_sock_port(int32_t fd, uint32_t *out_port) {
    if (out_port == NULL) return EINVAL;
    *out_port = 0;
    struct sockaddr_storage ss;
    socklen_t slen = sizeof(ss);
    memset(&ss, 0, sizeof(ss));
    if (getsockname(fd, (struct sockaddr *)&ss, &slen) < 0) return errno;
    if (ss.ss_family == AF_INET) {
        const struct sockaddr_in *in = (const struct sockaddr_in *)&ss;
        *out_port = (uint32_t)ntohs(in->sin_port);
        return 0;
    }
    if (ss.ss_family == AF_INET6) {
        const struct sockaddr_in6 *in6 = (const struct sockaddr_in6 *)&ss;
        *out_port = (uint32_t)ntohs(in6->sin6_port);
        return 0;
    }
    return EAFNOSUPPORT;
}

int32_t osh_sys_chown(const uint8_t *path, uint64_t len, uint32_t uid, uint32_t gid) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    uid_t u = (uid == UINT32_MAX) ? (uid_t)-1 : (uid_t)uid;
    gid_t g = (gid == UINT32_MAX) ? (gid_t)-1 : (gid_t)gid;
    int rc = chown(cpath, u, g);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    return err;
}

int32_t osh_sys_lchown(const uint8_t *path, uint64_t len, uint32_t uid, uint32_t gid) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return EINVAL;
    uid_t u = (uid == UINT32_MAX) ? (uid_t)-1 : (uid_t)uid;
    gid_t g = (gid == UINT32_MAX) ? (gid_t)-1 : (gid_t)gid;
    int rc = lchown(cpath, u, g);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    return err;
}

int32_t osh_sys_mkfifo(const uint8_t *path, uint64_t len, uint32_t mode) {
    char *cpath = dup_cstr(path, len);
    if (cpath == NULL) return len > 0 ? EINVAL : ENOENT;
    int rc = mkfifo(cpath, (mode_t)mode);
    int err = (rc < 0) ? errno : 0;
    free(cpath);
    return err;
}

void osh_sys_sync(void) {
    sync();
}

/* Portable extended-attribute shims backing `zsh/attr` (Linux & macOS). */
int32_t osh_sys_getxattr(
    const uint8_t *path, uint64_t path_len,
    const uint8_t *name, uint64_t name_len,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_written, uint64_t *out_needed
) {
    if (out_written == NULL || out_needed == NULL) return EINVAL;
    *out_written = 0;
    *out_needed = 0;
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
    char *cname = dup_cstr(name, name_len);
    if (cname == NULL) {
        free(cpath);
        return EINVAL;
    }
#ifdef __APPLE__
    ssize_t need = getxattr(cpath, cname, NULL, 0, 0, 0);
#else
    ssize_t need = getxattr(cpath, cname, NULL, 0);
#endif
    if (need < 0) {
        int err = errno;
        free(cname);
        free(cpath);
        return err;
    }
    *out_needed = (uint64_t)need;
    if (need == 0) {
        free(cname);
        free(cpath);
        return 0;
    }
    if (out_buf == NULL || out_cap < (uint64_t)need) {
        free(cname);
        free(cpath);
        return ERANGE;
    }
#ifdef __APPLE__
    ssize_t got = getxattr(cpath, cname, out_buf, (size_t)out_cap, 0, 0);
#else
    ssize_t got = getxattr(cpath, cname, out_buf, (size_t)out_cap);
#endif
    int err = (got < 0) ? errno : 0;
    free(cname);
    free(cpath);
    if (got < 0) return err;
    *out_written = (uint64_t)got;
    return 0;
}

int32_t osh_sys_setxattr(
    const uint8_t *path, uint64_t path_len,
    const uint8_t *name, uint64_t name_len,
    const uint8_t *val, uint64_t val_len
) {
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
    char *cname = dup_cstr(name, name_len);
    if (cname == NULL) {
        free(cpath);
        return EINVAL;
    }
#ifdef __APPLE__
    int rc = setxattr(cpath, cname, val, (size_t)val_len, 0, 0);
#else
    int rc = setxattr(cpath, cname, val, (size_t)val_len, 0);
#endif
    int err = (rc < 0) ? errno : 0;
    free(cname);
    free(cpath);
    return err;
}

int32_t osh_sys_removexattr(
    const uint8_t *path, uint64_t path_len,
    const uint8_t *name, uint64_t name_len
) {
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
    char *cname = dup_cstr(name, name_len);
    if (cname == NULL) {
        free(cpath);
        return EINVAL;
    }
#ifdef __APPLE__
    int rc = removexattr(cpath, cname, 0);
#else
    int rc = removexattr(cpath, cname);
#endif
    int err = (rc < 0) ? errno : 0;
    free(cname);
    free(cpath);
    return err;
}

int32_t osh_sys_listxattr(
    const uint8_t *path, uint64_t path_len,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_written, uint64_t *out_needed
) {
    if (out_written == NULL || out_needed == NULL) return EINVAL;
    *out_written = 0;
    *out_needed = 0;
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
#ifdef __APPLE__
    ssize_t need = listxattr(cpath, NULL, 0, 0);
#else
    ssize_t need = listxattr(cpath, NULL, 0);
#endif
    if (need < 0) {
        int err = errno;
        free(cpath);
        return err;
    }
    *out_needed = (uint64_t)need;
    if (need == 0) {
        free(cpath);
        return 0;
    }
    if (out_buf == NULL || out_cap < (uint64_t)need) {
        free(cpath);
        return ERANGE;
    }
#ifdef __APPLE__
    ssize_t got = listxattr(cpath, (char *)out_buf, (size_t)out_cap, 0);
#else
    ssize_t got = listxattr(cpath, (char *)out_buf, (size_t)out_cap);
#endif
    int err = (got < 0) ? errno : 0;
    free(cpath);
    if (got < 0) return err;
    *out_written = (uint64_t)got;
    return 0;
}

static _Atomic int32_t g_last_signgam = 1;

double osh_sys_math_unary(int32_t op, double x) {
    switch (op) {
        case 0: return sin(x);
        case 1: return cos(x);
        case 2: return tan(x);
        case 3: return asin(x);
        case 4: return acos(x);
        case 5: return atan(x);
        case 6: return sinh(x);
        case 7: return cosh(x);
        case 8: return tanh(x);
        case 9: return asinh(x);
        case 10: return acosh(x);
        case 11: return atanh(x);
        case 12: return exp(x);
        case 13: return expm1(x);
        case 14: return log(x);
        case 15: return log10(x);
        case 16: return log1p(x);
        case 17: return sqrt(x);
        case 18: return cbrt(x);
        case 19: return fabs(x);
        case 20: return ceil(x);
        case 21: return floor(x);
        case 22: return rint(x);
        case 23: return erf(x);
        case 24: return erfc(x);
        case 25: return tgamma(x);
        case 26: {
            int sg = 1;
#ifdef __APPLE__
            extern int signgam;
            double v = lgamma(x);
            sg = signgam;
#else
            double v = lgamma_r(x, &sg);
#endif
            atomic_store_explicit(&g_last_signgam, (int32_t)sg, memory_order_release);
            return v;
        }
        default: return NAN;
    }
}

double osh_sys_math_binary(int32_t op, double x, double y) {
    switch (op) {
        case 0: return atan2(x, y);
        case 1: return fmod(x, y);
        case 2: return hypot(x, y);
        case 3: return copysign(x, y);
        case 4: return pow(x, y);
        case 5: return nextafter(x, y);
        default: return NAN;
    }
}

int32_t osh_sys_math_signgam(void) {
    return atomic_load_explicit(&g_last_signgam, memory_order_acquire);
}

static _Atomic int g_ctype_locale_ready = 0;

static void ensure_ctype_locale(void) {
    if (atomic_load_explicit(&g_ctype_locale_ready, memory_order_acquire) != 0) {
        return;
    }
    (void)setlocale(LC_CTYPE, "");
    atomic_store_explicit(&g_ctype_locale_ready, 1, memory_order_release);
}

int32_t osh_sys_set_ctype_locale(const uint8_t *loc, uint64_t len) {
    char buf[256];
    if (len >= sizeof(buf)) return EINVAL;
    if (len > 0) {
        if (!loc) return EINVAL;
        for (uint64_t i = 0; i < len; i++) {
            if (loc[i] == 0) return EINVAL;
        }
        memcpy(buf, loc, (size_t)len);
    }
    buf[len] = '\0';
    if (setlocale(LC_CTYPE, buf) == NULL) return EINVAL;
    atomic_store_explicit(&g_ctype_locale_ready, 1, memory_order_release);
    return 0;
}

static int is_utc_tz(const uint8_t *tz, uint64_t tz_len) {
    if (tz_len == 1 && tz[0] == 'Z') return 1;
    if (tz_len == 3 && (memcmp(tz, "UTC", 3) == 0 || memcmp(tz, "GMT", 3) == 0)) return 1;
    if (tz_len == 4 && (memcmp(tz, "UTC0", 4) == 0 || memcmp(tz, "GMT0", 4) == 0)) return 1;
    if (tz_len == 5 && (
        memcmp(tz, "UTC+0", 5) == 0 || memcmp(tz, "UTC-0", 5) == 0 ||
        memcmp(tz, "GMT+0", 5) == 0 || memcmp(tz, "GMT-0", 5) == 0
    )) return 1;
    if (tz_len == 6 && (
        memcmp(tz, "UTC+00", 6) == 0 || memcmp(tz, "UTC-00", 6) == 0 ||
        memcmp(tz, "GMT+00", 6) == 0 || memcmp(tz, "GMT-00", 6) == 0
    )) return 1;
    if (tz_len == 9 && (
        memcmp(tz, "UTC+00:00", 9) == 0 || memcmp(tz, "UTC-00:00", 9) == 0 ||
        memcmp(tz, "GMT+00:00", 9) == 0 || memcmp(tz, "GMT-00:00", 9) == 0
    )) return 1;
    return 0;
}

static void refresh_time_locale(void) {
    (void)setlocale(LC_TIME, "");
}

typedef struct {
    int active;
    int had_prev;
    char *prev_tz;
} OshTzGuard;

static void osh_tz_push(OshTzGuard *g, const uint8_t *tz, uint64_t tz_len) {
    g->active = 0;
    g->had_prev = 0;
    g->prev_tz = NULL;
    if (tz_len == 0 || tz == NULL || tz_len >= 256) return;
    char tz_c[256];
    memcpy(tz_c, tz, (size_t)tz_len);
    tz_c[tz_len] = '\0';
    const char *old = getenv("TZ");
    if (old != NULL) {
        size_t olen = strlen(old);
        g->prev_tz = (char *)malloc(olen + 1);
        if (g->prev_tz != NULL) {
            memcpy(g->prev_tz, old, olen + 1);
            g->had_prev = 1;
        }
    }
    (void)setenv("TZ", tz_c, 1);
    tzset();
    g->active = 1;
}

static void osh_tz_pop(OshTzGuard *g) {
    if (!g->active) return;
    if (g->had_prev && g->prev_tz != NULL) {
        (void)setenv("TZ", g->prev_tz, 1);
    } else {
        (void)unsetenv("TZ");
    }
    free(g->prev_tz);
    g->prev_tz = NULL;
    tzset();
    g->active = 0;
}

int32_t osh_sys_strftime(
    int64_t epoch_sec,
    const uint8_t *fmt,
    uint64_t fmt_len,
    const uint8_t *tz,
    uint64_t tz_len,
    uint8_t *out_buf,
    uint64_t out_cap,
    uint64_t *out_len
) {
    if (!out_len) return EINVAL;
    *out_len = 0;
    if (fmt_len == 0) return 0;
    if (!fmt || fmt_len >= 1024 || tz_len >= 256) return EINVAL;
    if (tz_len > 0 && !tz) return EINVAL;
    for (uint64_t i = 0; i < fmt_len; i++) {
        if (fmt[i] == 0) return EINVAL;
    }
    for (uint64_t i = 0; i < tz_len; i++) {
        if (tz[i] == 0) return EINVAL;
    }

    char fmt_c[1024];
    memcpy(fmt_c, fmt, (size_t)fmt_len);
    fmt_c[fmt_len] = '\0';

    int is_utc = is_utc_tz(tz, tz_len);
    refresh_time_locale();
    OshTzGuard tz_guard;
    tz_guard.active = 0;
    tz_guard.had_prev = 0;
    tz_guard.prev_tz = NULL;
    if (tz_len > 0 && !is_utc) {
        osh_tz_push(&tz_guard, tz, tz_len);
    }
    time_t t = (time_t)epoch_sec;
    struct tm tm_buf;
    struct tm *tp = is_utc ? gmtime_r(&t, &tm_buf) : localtime_r(&t, &tm_buf);
    if (!tp) {
        osh_tz_pop(&tz_guard);
        return EINVAL;
    }

    char tmp[4096];
    size_t n = strftime(tmp, sizeof(tmp), fmt_c, tp);
    osh_tz_pop(&tz_guard);
    if (n > out_cap) return ERANGE;
    if (n > 0 && !out_buf) return EINVAL;
    if (n > 0) memcpy(out_buf, tmp, n);
    *out_len = (uint64_t)n;
    return 0;
}

int32_t osh_sys_strftime_bytes(
    int64_t epoch_sec,
    const uint8_t *fmt,
    uint64_t fmt_len,
    const uint8_t *tz,
    uint64_t tz_len,
    uint8_t *out_buf,
    uint64_t out_cap,
    uint64_t *out_len
) {
    if (!out_len) return EINVAL;
    *out_len = 0;
    if (fmt_len == 0) return 0;
    if (!fmt || fmt_len >= 4096 || tz_len >= 256) return EINVAL;
    if (tz_len > 0 && !tz) return EINVAL;
    for (uint64_t i = 0; i < tz_len; i++) {
        if (tz[i] == 0) return EINVAL;
    }

    int is_utc = is_utc_tz(tz, tz_len);
    refresh_time_locale();
    OshTzGuard tz_guard;
    tz_guard.active = 0;
    tz_guard.had_prev = 0;
    tz_guard.prev_tz = NULL;
    if (tz_len > 0 && !is_utc) {
        osh_tz_push(&tz_guard, tz, tz_len);
    }
    time_t t = (time_t)epoch_sec;
    struct tm tm_buf;
    struct tm *tp = is_utc ? gmtime_r(&t, &tm_buf) : localtime_r(&t, &tm_buf);
    if (!tp) {
        osh_tz_pop(&tz_guard);
        return EINVAL;
    }

    char seg_fmt[1024];
    char seg_out[4096];
    uint64_t written = 0;
    uint64_t pos = 0;
    int32_t err = 0;
    for (;;) {
        uint64_t end = pos;
        while (end < fmt_len && fmt[end] != 0) end++;
        uint64_t seg_len = end - pos;
        if (seg_len > 0) {
            if (seg_len >= sizeof(seg_fmt)) { err = EINVAL; break; }
            memcpy(seg_fmt, fmt + pos, (size_t)seg_len);
            seg_fmt[seg_len] = '\0';
            size_t n = strftime(seg_out, sizeof(seg_out), seg_fmt, tp);
            if (written + (uint64_t)n > out_cap) { err = ERANGE; break; }
            if (n > 0) {
                if (!out_buf) { err = EINVAL; break; }
                memcpy(out_buf + written, seg_out, n);
                written += (uint64_t)n;
            }
        }
        if (end >= fmt_len) break;
        if (written + 1 > out_cap) { err = ERANGE; break; }
        if (!out_buf) { err = EINVAL; break; }
        out_buf[written++] = 0;
        pos = end + 1;
    }
    osh_tz_pop(&tz_guard);
    if (err != 0) return err;
    *out_len = written;
    return 0;
}

int32_t osh_sys_gethostname(uint8_t *out_buf, uint64_t out_cap, uint64_t *out_len) {
    if (!out_buf || !out_len || out_cap == 0) return EINVAL;
    *out_len = 0;
    char tmp[256];
    if (gethostname(tmp, sizeof(tmp)) != 0) return errno ? errno : EIO;
    tmp[sizeof(tmp) - 1] = '\0';
    size_t n = strlen(tmp);
    if (n > out_cap) return ERANGE;
    if (n > 0) memcpy(out_buf, tmp, n);
    *out_len = (uint64_t)n;
    return 0;
}

int32_t osh_sys_flock_timeout(int32_t fd, int32_t op_mask, int64_t timeout_ns, int64_t interval_ns) {
    int op = 0;
    if (op_mask & OSH_FLOCK_SH) op |= LOCK_SH;
    else if (op_mask & OSH_FLOCK_EX) op |= LOCK_EX;
    else if (op_mask & OSH_FLOCK_UN) op |= LOCK_UN;
    else return EINVAL;

    if (timeout_ns < 0 || (op_mask & OSH_FLOCK_UN) || (op_mask & OSH_FLOCK_NB)) {
        if (op_mask & OSH_FLOCK_NB) op |= LOCK_NB;
        int rc;
        do {
            rc = flock(fd, op);
        } while (rc < 0 && errno == EINTR);
        return (rc < 0) ? errno : 0;
    }

    int64_t step_ns = interval_ns > 0 ? interval_ns : 1000000000LL;
    struct timespec start;
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) return errno ? errno : EIO;
    int64_t add_sec = timeout_ns / 1000000000LL;
    int64_t add_nsec = timeout_ns % 1000000000LL;
    int64_t dl_nsec = (int64_t)start.tv_nsec + add_nsec;
    int64_t carry = dl_nsec / 1000000000LL;
    dl_nsec %= 1000000000LL;
    int64_t dl_sec;
    if ((int64_t)start.tv_sec > INT64_MAX - add_sec - carry) {
        dl_sec = INT64_MAX;
        dl_nsec = 999999999LL;
    } else {
        dl_sec = (int64_t)start.tv_sec + add_sec + carry;
    }

    for (;;) {
        int rc = flock(fd, op | LOCK_NB);
        if (rc == 0) return 0;
        int err = errno;
        if (err == EINTR) continue;
        if (err != EWOULDBLOCK && err != EAGAIN) return err;
        if (timeout_ns == 0) return EWOULDBLOCK;

        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return errno ? errno : EIO;
        int64_t now_sec = (int64_t)now.tv_sec;
        int64_t now_nsec = (int64_t)now.tv_nsec;
        if (now_sec > dl_sec || (now_sec == dl_sec && now_nsec >= dl_nsec)) {
            return ETIMEDOUT;
        }
        int64_t d_sec = dl_sec - now_sec;
        int64_t d_nsec = dl_nsec - now_nsec;
        if (d_nsec < 0) {
            --d_sec;
            d_nsec += 1000000000LL;
        }
        int64_t rem_ns = (d_sec > (INT64_MAX - d_nsec) / 1000000000LL)
            ? INT64_MAX
            : (d_sec * 1000000000LL + d_nsec);
        if (rem_ns <= 0) return ETIMEDOUT;
        int64_t sleep_ns = rem_ns < step_ns ? rem_ns : step_ns;
        struct timespec req;
        req.tv_sec = (time_t)(sleep_ns / 1000000000LL);
        req.tv_nsec = (long)(sleep_ns % 1000000000LL);
        (void)nanosleep(&req, NULL);
    }
}

int32_t osh_sys_iswclass(uint32_t codepoint, uint32_t class_id) {
    if (codepoint > 0x10FFFFu) return 0;
    ensure_ctype_locale();
    wint_t wc = (wint_t)codepoint;
    switch (class_id) {
        case 0: return iswalnum(wc) != 0 ? 1 : 0;
        case 1: return iswalpha(wc) != 0 ? 1 : 0;
        case 2: return iswblank(wc) != 0 ? 1 : 0;
        case 3: return iswcntrl(wc) != 0 ? 1 : 0;
        case 4: return iswdigit(wc) != 0 ? 1 : 0;
        case 5: return iswgraph(wc) != 0 ? 1 : 0;
        case 6: return iswlower(wc) != 0 ? 1 : 0;
        case 7: return iswprint(wc) != 0 ? 1 : 0;
        case 8: return iswpunct(wc) != 0 ? 1 : 0;
        case 9: return iswspace(wc) != 0 ? 1 : 0;
        case 10: return iswupper(wc) != 0 ? 1 : 0;
        case 11: return iswxdigit(wc) != 0 ? 1 : 0;
        default: return 0;
    }
}

int32_t osh_sys_wcwidth(uint32_t codepoint) {
    if (codepoint > 0x10FFFFu) return -1;
    ensure_ctype_locale();
    return (int32_t)wcwidth((wchar_t)codepoint);
}

static size_t encode_utf8_cp(uint32_t cp, uint8_t out[4]) {
    if (cp <= 0x7Fu) {
        out[0] = (uint8_t)cp;
        return 1;
    }
    if (cp <= 0x7FFu) {
        out[0] = (uint8_t)(0xC0u | (cp >> 6));
        out[1] = (uint8_t)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp <= 0xFFFFu) {
        out[0] = (uint8_t)(0xE0u | (cp >> 12));
        out[1] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (uint8_t)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    out[0] = (uint8_t)(0xF0u | (cp >> 18));
    out[1] = (uint8_t)(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = (uint8_t)(0x80u | (cp & 0x3Fu));
    return 4;
}

static int ascii_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'a' && ca <= 'z') ca = (unsigned char)(ca - 32);
        if (cb >= 'a' && cb <= 'z') cb = (unsigned char)(cb - 32);
        if (ca != cb) return 0;
    }
    return *a == '\0' && *b == '\0';
}

static void extract_charset_upper(const char *loc, char out_cs[128]) {
    const char *dot = strchr(loc, '.');
    const char *src = dot ? (dot + 1) : loc;
    size_t j = 0;
    while (src[j] != '\0' && src[j] != '@' && j + 1 < 128) {
        unsigned char c = (unsigned char)src[j];
        out_cs[j] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;
        j++;
    }
    out_cs[j] = '\0';
}

int32_t osh_sys_encode_codepoint(
    const uint8_t *loc, uint64_t loc_len,
    const uint8_t *locpath, uint64_t locpath_len,
    uint32_t cp,
    uint8_t *out_buf, uint64_t out_cap,
    uint64_t *out_len
) {
    (void)locpath;
    if (out_len == NULL) return EINVAL;
    *out_len = 0;
    if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) return EILSEQ;
    if (loc_len >= 256 || locpath_len >= 1024) return EINVAL;
    if (loc_len > 0 && loc == NULL) return EINVAL;

    if (cp <= 0x7Fu) {
        if (out_cap < 1) return ERANGE;
        if (out_buf == NULL) return EINVAL;
        out_buf[0] = (uint8_t)cp;
        *out_len = 1;
        return 0;
    }

    char loc_c[256];
    for (uint64_t i = 0; i < loc_len; ++i) {
        if (loc[i] == 0) return EINVAL;
        loc_c[i] = (char)loc[i];
    }
    loc_c[loc_len] = '\0';

    char cs[128];
    extract_charset_upper(loc_c, cs);

    if (loc_len > 0 && (strcmp(loc_c, "C") == 0 || strcmp(loc_c, "POSIX") == 0)) {
        return EILSEQ;
    }

    uint8_t utf8[4];
    size_t utf8_len = encode_utf8_cp(cp, utf8);

    if (loc_len == 0 || ascii_eq_ci(cs, "UTF-8") || ascii_eq_ci(cs, "UTF8")) {
        if (out_cap < (uint64_t)utf8_len) return ERANGE;
        if (out_buf == NULL) return EINVAL;
        memcpy(out_buf, utf8, utf8_len);
        *out_len = (uint64_t)utf8_len;
        return 0;
    }

#if defined(__linux__)
    if (cs[0] != '\0') {
        iconv_t cd = iconv_open(cs, "UTF-8");
        if (cd != (iconv_t)-1) {
            char in_arr[4];
            memcpy(in_arr, utf8, utf8_len);
            char *in_ptr = in_arr;
            size_t in_left = utf8_len;
            char tmp_out[32];
            char *out_ptr = tmp_out;
            size_t out_left = sizeof(tmp_out);
            size_t rc = iconv(cd, &in_ptr, &in_left, &out_ptr, &out_left);
            int saved_err = errno;
            (void)iconv_close(cd);
            if (rc != (size_t)-1 && in_left == 0) {
                size_t produced = sizeof(tmp_out) - out_left;
                if (produced == 0) return EILSEQ;
                if (out_cap < (uint64_t)produced) return ERANGE;
                if (out_buf == NULL) return EINVAL;
                memcpy(out_buf, tmp_out, produced);
                *out_len = (uint64_t)produced;
                return 0;
            }
            if (rc == (size_t)-1 && saved_err == EILSEQ) {
                return EILSEQ;
            }
        }
    }
#endif

    locale_t nl = newlocale(LC_CTYPE_MASK, loc_c, (locale_t)0);
    if (nl == (locale_t)0) return ENOENT;
    locale_t old_loc = uselocale(nl);
    char mb[MB_LEN_MAX + 8];
    mbstate_t mbs;
    memset(&mbs, 0, sizeof(mbs));
    size_t n = wcrtomb(mb, (wchar_t)cp, &mbs);
    int saved_err = errno;
    (void)uselocale(old_loc);
    freelocale(nl);
    if (n == (size_t)-1 || n == 0) {
        return saved_err ? saved_err : EILSEQ;
    }
    if (out_cap < (uint64_t)n) return ERANGE;
    if (out_buf == NULL) return EINVAL;
    memcpy(out_buf, mb, n);
    *out_len = (uint64_t)n;
    return 0;
}

static int decode_utf8_cp(const uint8_t *s, size_t len, uint32_t *out_cp, size_t *out_consumed) {
    if (len == 0) return EILSEQ;
    uint8_t b0 = s[0];
    if (b0 <= 0x7Fu) {
        *out_cp = (uint32_t)b0;
        *out_consumed = 1;
        return 0;
    }
    if ((b0 & 0xE0u) == 0xC0u) {
        if (len < 2 || (s[1] & 0xC0u) != 0x80u) return EILSEQ;
        uint32_t cp = ((uint32_t)(b0 & 0x1Fu) << 6) | (uint32_t)(s[1] & 0x3Fu);
        if (cp < 0x80u) return EILSEQ;
        *out_cp = cp;
        *out_consumed = 2;
        return 0;
    }
    if ((b0 & 0xF0u) == 0xE0u) {
        if (len < 3 || (s[1] & 0xC0u) != 0x80u || (s[2] & 0xC0u) != 0x80u) return EILSEQ;
        uint32_t cp = ((uint32_t)(b0 & 0x0Fu) << 12)
                    | ((uint32_t)(s[1] & 0x3Fu) << 6)
                    | (uint32_t)(s[2] & 0x3Fu);
        if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) return EILSEQ;
        *out_cp = cp;
        *out_consumed = 3;
        return 0;
    }
    if ((b0 & 0xF8u) == 0xF0u) {
        if (len < 4 || (s[1] & 0xC0u) != 0x80u || (s[2] & 0xC0u) != 0x80u || (s[3] & 0xC0u) != 0x80u) {
            return EILSEQ;
        }
        uint32_t cp = ((uint32_t)(b0 & 0x07u) << 18)
                    | ((uint32_t)(s[1] & 0x3Fu) << 12)
                    | ((uint32_t)(s[2] & 0x3Fu) << 6)
                    | (uint32_t)(s[3] & 0x3Fu);
        if (cp < 0x10000u || cp > 0x10FFFFu) return EILSEQ;
        *out_cp = cp;
        *out_consumed = 4;
        return 0;
    }
    return EILSEQ;
}

int32_t osh_sys_decode_mb_char(
    const uint8_t *loc, uint64_t loc_len,
    const uint8_t *input, uint64_t input_len,
    uint32_t *out_cp, uint64_t *out_consumed
) {
    if (out_cp == NULL || out_consumed == NULL) return EINVAL;
    *out_cp = 0;
    *out_consumed = 0;
    if (input == NULL || input_len == 0) return EILSEQ;
    if (loc_len >= 256 || (loc_len > 0 && loc == NULL)) return EINVAL;

    if (input[0] <= 0x7Fu) {
        *out_cp = (uint32_t)input[0];
        *out_consumed = 1;
        return 0;
    }

    char loc_c[256];
    for (uint64_t i = 0; i < loc_len; ++i) {
        if (loc[i] == 0) return EINVAL;
        loc_c[i] = (char)loc[i];
    }
    loc_c[loc_len] = '\0';

    if (loc_len > 0 && (strcmp(loc_c, "C") == 0 || strcmp(loc_c, "POSIX") == 0)) {
        return EILSEQ;
    }

    char cs[128];
    extract_charset_upper(loc_c, cs);

    if (loc_len == 0 || ascii_eq_ci(cs, "UTF-8") || ascii_eq_ci(cs, "UTF8")) {
        uint32_t cp = 0;
        size_t cons = 0;
        int rc = decode_utf8_cp(input, (size_t)input_len, &cp, &cons);
        if (rc != 0) return rc;
        *out_cp = cp;
        *out_consumed = (uint64_t)cons;
        return 0;
    }

#if defined(__linux__)
    if (cs[0] != '\0') {
        iconv_t cd = iconv_open("UTF-8", cs);
        if (cd != (iconv_t)-1) {
            size_t max_try = (input_len < 4u) ? (size_t)input_len : 4u;
            for (size_t try_len = 1; try_len <= max_try; ++try_len) {
                char in_arr[4];
                memcpy(in_arr, input, try_len);
                char *in_ptr = in_arr;
                size_t in_left = try_len;
                char tmp_out[16];
                char *out_ptr = tmp_out;
                size_t out_left = sizeof(tmp_out);
                (void)iconv(cd, NULL, NULL, NULL, NULL);
                size_t rc = iconv(cd, &in_ptr, &in_left, &out_ptr, &out_left);
                int saved_err = errno;
                if (rc != (size_t)-1 && in_left == 0) {
                    size_t prod = sizeof(tmp_out) - out_left;
                    uint32_t cp = 0;
                    size_t cons = 0;
                    if (decode_utf8_cp((const uint8_t *)tmp_out, prod, &cp, &cons) == 0 && cons == prod) {
                        (void)iconv_close(cd);
                        *out_cp = cp;
                        *out_consumed = (uint64_t)try_len;
                        return 0;
                    }
                    (void)iconv_close(cd);
                    return EILSEQ;
                }
                if (rc == (size_t)-1 && saved_err == EINVAL) {
                    continue;
                }
                (void)iconv_close(cd);
                return saved_err ? saved_err : EILSEQ;
            }
            (void)iconv_close(cd);
            return EINVAL;
        }
    }
#endif

    locale_t nl = newlocale(LC_CTYPE_MASK, loc_c, (locale_t)0);
    if (nl == (locale_t)0) return ENOENT;
    locale_t old_loc = uselocale(nl);
    wchar_t wc = 0;
    mbstate_t mbs;
    memset(&mbs, 0, sizeof(mbs));
    size_t n = mbrtowc(&wc, (const char *)input, (size_t)input_len, &mbs);
    int saved_err = errno;
    (void)uselocale(old_loc);
    freelocale(nl);
    if (n == (size_t)-1 || n == (size_t)-2 || n == 0) {
        return saved_err ? saved_err : EILSEQ;
    }
    *out_cp = (uint32_t)wc;
    *out_consumed = (uint64_t)n;
    return 0;
}

int32_t osh_sys_mmap_file_ro(
    const uint8_t *path, uint64_t path_len,
    uint64_t *out_addr, uint64_t *out_len
) {
    if (out_addr == NULL || out_len == NULL) return EINVAL;
    *out_addr = 0;
    *out_len = 0;
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return path_len > 0 ? EINVAL : ENOENT;
    int flags = O_RDONLY;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    int fd;
    do {
        fd = open(cpath, flags);
    } while (fd < 0 && errno == EINTR);
    int err = (fd < 0) ? errno : 0;
    free(cpath);
    if (fd < 0) return err;
#ifndef O_CLOEXEC
    {
        int cur = fcntl(fd, F_GETFD);
        if (cur >= 0) fcntl(fd, F_SETFD, cur | FD_CLOEXEC);
    }
#endif
    struct stat st;
    if (fstat(fd, &st) < 0) {
        err = errno;
        close(fd);
        return err;
    }
    if (!S_ISREG(st.st_mode) || st.st_size <= 0 || (uint64_t)st.st_size > (64u * 1024u * 1024u)) {
        close(fd);
        return EINVAL;
    }
    size_t sz = (size_t)st.st_size;
    void *p = mmap(NULL, sz, PROT_READ, MAP_PRIVATE, fd, 0);
    err = (p == MAP_FAILED) ? errno : 0;
    close(fd);
    if (p == MAP_FAILED) return err;
    *out_addr = (uint64_t)(uintptr_t)p;
    *out_len = (uint64_t)sz;
    return 0;
}

int32_t osh_sys_munmap_ro(uint64_t addr, uint64_t len) {
    if (addr == 0 || len == 0) return 0;
    if (munmap((void *)(uintptr_t)addr, (size_t)len) != 0) return errno;
    return 0;
}

int32_t osh_sys_mmap_read_slice(
    uint64_t addr, uint64_t total_len, uint64_t off,
    uint8_t *dst, uint64_t dst_len
) {
    if (dst_len == 0) return 0;
    if (addr == 0 || dst == NULL || off > total_len || dst_len > total_len - off) {
        return EINVAL;
    }
    memcpy(dst, (const uint8_t *)(uintptr_t)addr + (size_t)off, (size_t)dst_len);
    return 0;
}

int32_t osh_sys_mkdir_p(const uint8_t *path, uint64_t path_len, uint32_t mode) {
    if (path_len == 0) return EINVAL;
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
    for (char *p = cpath + 1; *p != '\0'; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(cpath, (mode_t)mode) < 0 && errno != EEXIST) {
                int err = errno;
                free(cpath);
                return err;
            }
            *p = '/';
        }
    }
    if (mkdir(cpath, (mode_t)mode) < 0 && errno != EEXIST) {
        int err = errno;
        free(cpath);
        return err;
    }
    free(cpath);
    return 0;
}

int32_t osh_sys_posix_spawn_simple(
    const uint8_t *path, uint64_t path_len,
    const uint8_t *argv_nul, uint64_t argv_len,
    const uint8_t *envp_nul, uint64_t envp_len,
    int32_t dup_stdin_fd,
    int32_t dup_stdout_fd,
    int32_t close_extra_fd,
    int32_t stdout_devnull,
    int32_t stderr_devnull,
    uint64_t reset_mask,
    int32_t *out_pid
) {
    if (out_pid == NULL || path_len == 0) return EINVAL;
    if (g_agent_cap.active) {
        osh_agent_cap_spill();
    }
    char *cpath = dup_cstr(path, path_len);
    if (cpath == NULL) return EINVAL;
    char **argv = NULL;
    char **envp = NULL;
    int err = parse_nul_list(argv_nul, argv_len, &argv);
    if (err != 0) {
        free(cpath);
        return err;
    }
    err = parse_nul_list(envp_nul, envp_len, &envp);
    if (err != 0) {
        free(argv);
        free(cpath);
        return err;
    }

    posix_spawn_file_actions_t fa;
    posix_spawnattr_t attr;
    err = posix_spawn_file_actions_init(&fa);
    if (err != 0) {
        free(envp);
        free(argv);
        free(cpath);
        return err;
    }
    err = posix_spawnattr_init(&attr);
    if (err != 0) {
        (void)posix_spawn_file_actions_destroy(&fa);
        free(envp);
        free(argv);
        free(cpath);
        return err;
    }

    int tmp_stdout_fd = -1;
    if (close_extra_fd >= 0) {
        (void)posix_spawn_file_actions_addclose(&fa, close_extra_fd);
    }
    if (dup_stdin_fd >= 0 && dup_stdin_fd != 0) {
        (void)posix_spawn_file_actions_adddup2(&fa, dup_stdin_fd, 0);
        (void)posix_spawn_file_actions_addclose(&fa, dup_stdin_fd);
    }
    if (dup_stdout_fd >= 0) {
        if (dup_stdout_fd != 1) {
            (void)posix_spawn_file_actions_adddup2(&fa, dup_stdout_fd, 1);
            (void)posix_spawn_file_actions_addclose(&fa, dup_stdout_fd);
        } else {
            int fl = fcntl(1, F_GETFD);
            if (fl >= 0 && (fl & FD_CLOEXEC) != 0) {
#ifdef F_DUPFD_CLOEXEC
                tmp_stdout_fd = fcntl(1, F_DUPFD_CLOEXEC, 3);
#else
                tmp_stdout_fd = fcntl(1, F_DUPFD, 3);
                if (tmp_stdout_fd >= 0) {
                    int tfl = fcntl(tmp_stdout_fd, F_GETFD);
                    if (tfl >= 0) (void)fcntl(tmp_stdout_fd, F_SETFD, tfl | FD_CLOEXEC);
                }
#endif
                if (tmp_stdout_fd >= 0) {
                    (void)posix_spawn_file_actions_adddup2(&fa, tmp_stdout_fd, 1);
                    (void)posix_spawn_file_actions_addclose(&fa, tmp_stdout_fd);
                }
            }
        }
    } else if (stdout_devnull != 0) {
        (void)posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    }
    if (stderr_devnull != 0) {
        (void)posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    }
    if (reset_mask != 0) {
        sigset_t dfl;
        sigemptyset(&dfl);
        uint64_t m = reset_mask;
        for (int sig = 1; sig <= 63 && m != 0; ++sig) {
            uint64_t bit = (uint64_t)1 << (sig - 1);
            if ((m & bit) != 0) {
                sigaddset(&dfl, sig);
                m &= ~bit;
            }
        }
        (void)posix_spawnattr_setsigdefault(&attr, &dfl);
        (void)posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF);
    }

    pid_t pid = -1;
    int rc = posix_spawn(&pid, cpath, &fa, &attr, argv, envp);
    if (tmp_stdout_fd >= 0) {
        close(tmp_stdout_fd);
    }
    (void)posix_spawnattr_destroy(&attr);
    (void)posix_spawn_file_actions_destroy(&fa);
    free(envp);
    free(argv);
    free(cpath);
    if (rc != 0) return rc;
    *out_pid = (int32_t)pid;
    return 0;
}

static uint64_t osh_fnv1a64_slice(const uint8_t *p, uint64_t len) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (uint64_t i = 0; i < len; ++i) {
        h ^= (uint64_t)p[i];
        h *= 0x00000100000001B3ULL;
    }
    return h;
}

static uint64_t osh_obc1_mix(uint64_t seed, const uint8_t *p, uint64_t len) {
    uint64_t h = osh_fnv1a64_slice(p, len);
    uint64_t x = seed ^ h;
    return x ^ (x >> 33) ^ (h << 13);
}

int32_t osh_sys_mmap_obc1_verify(
    uint64_t addr,
    uint64_t total_len,
    uint64_t top_off,
    uint64_t top_len,
    uint64_t dir_off,
    uint64_t dir_len,
    uint64_t expected_csum
) {
    if (addr == 0 || total_len < 88) return EINVAL;
    if (top_off > total_len || top_len > total_len - top_off) return EINVAL;
    if (dir_off > total_len || dir_len > total_len - dir_off) return EINVAL;
    const uint8_t *base = (const uint8_t *)(uintptr_t)addr;
    uint64_t csum = 0xCBF29CE484222325ULL;
    csum = osh_obc1_mix(csum, base, 80);
    csum = osh_obc1_mix(csum, base + (size_t)top_off, top_len);
    csum = osh_obc1_mix(csum, base + (size_t)dir_off, dir_len);
    return (csum == expected_csum) ? 0 : EINVAL;
}

int32_t osh_sys_memfd_create(const uint8_t *name, uint64_t name_len, int32_t cloexec, int32_t *out_fd) {
    if (out_fd == NULL) return EINVAL;
    *out_fd = -1;
    char cname[128];
    size_t copy_len = (name != NULL && name_len > 0) ? (size_t)(name_len < 120 ? name_len : 120) : 0;
    if (copy_len > 0) {
        memcpy(cname, name, copy_len);
        for (size_t i = 0; i < copy_len; ++i) {
            if (cname[i] == '\0') cname[i] = '_';
        }
        cname[copy_len] = '\0';
    } else {
        memcpy(cname, "osh_cap", 8);
    }
    int fd = -1;
#if defined(__linux__)
    unsigned int mflags = cloexec ? MFD_CLOEXEC : 0u;
    fd = memfd_create(cname, mflags);
    if (fd >= 0) {
        *out_fd = (int32_t)fd;
        return 0;
    }
    if (errno != ENOSYS && errno != EINVAL) {
        return errno;
    }
#endif
    const char *tmp = getenv("TMPDIR");
    if (tmp == NULL || tmp[0] == '\0') tmp = "/tmp";
    char path_buf[PATH_MAX];
    int n = snprintf(path_buf, sizeof(path_buf), "%s/osh-cap-XXXXXX", tmp);
    if (n < 0 || (size_t)n >= sizeof(path_buf)) {
        n = snprintf(path_buf, sizeof(path_buf), "/tmp/osh-cap-XXXXXX");
        if (n < 0 || (size_t)n >= sizeof(path_buf)) return ENAMETOOLONG;
    }
    fd = mkstemp(path_buf);
    if (fd < 0) return errno;
    (void)unlink(path_buf);
    if (cloexec) {
        int fl = fcntl(fd, F_GETFD);
        if (fl >= 0) (void)fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
    }
    *out_fd = (int32_t)fd;
    return 0;
}

int32_t osh_sys_lseek(int32_t fd, int64_t offset, int32_t whence, int64_t *out_off) {
    if (out_off == NULL) return EINVAL;
    if (g_agent_cap.active && fd >= 0 && fd <= 2) {
        osh_agent_cap_spill();
    }
    int w = SEEK_SET;
    if (whence == 0) w = SEEK_SET;
    else if (whence == 1) w = SEEK_CUR;
    else if (whence == 2) w = SEEK_END;
    else return EINVAL;
    off_t r = lseek(fd, (off_t)offset, w);
    if (r == (off_t)-1) return errno;
    *out_off = (int64_t)r;
    return 0;
}

int32_t osh_sys_ftruncate(int32_t fd, uint64_t len) {
    if (g_agent_cap.active && fd >= 0 && fd <= 2) {
        osh_agent_cap_spill();
    }
    if (ftruncate(fd, (off_t)len) < 0) return errno;
    return 0;
}

int32_t osh_sys_set_alarm_ms(uint64_t ms) {
    struct itimerval tv;
    memset(&tv, 0, sizeof(tv));
    if (ms > 0) {
        tv.it_value.tv_sec = (time_t)(ms / 1000u);
        tv.it_value.tv_usec = (suseconds_t)((ms % 1000u) * 1000u);
    }
    if (setitimer(ITIMER_REAL, &tv, NULL) < 0) return errno;
    return 0;
}

/* Bash loadable builtins (`enable -f` / `enable -d`) and exported `strmatch` ABI. */

#define OSH_FNM_PATHNAME (1 << 0)
#define OSH_FNM_NOESCAPE (1 << 1)
#define OSH_FNM_PERIOD   (1 << 2)
#define OSH_FNM_CASEFOLD (1 << 4)
#define OSH_FNM_EXTMATCH (1 << 5)

static unsigned char sm_fold(unsigned char c, int flags) {
    if ((flags & OSH_FNM_CASEFOLD) != 0) {
        return (unsigned char)tolower(c);
    }
    return c;
}

static int sm_posix_class(const char *name, size_t nlen, unsigned char c) {
    if (nlen == 5 && memcmp(name, "alnum", 5) == 0) return isalnum(c) != 0;
    if (nlen == 5 && memcmp(name, "alpha", 5) == 0) return isalpha(c) != 0;
    if (nlen == 5 && memcmp(name, "ascii", 5) == 0) return c < 128u;
    if (nlen == 5 && memcmp(name, "blank", 5) == 0) return c == ' ' || c == '\t';
    if (nlen == 5 && memcmp(name, "cntrl", 5) == 0) return iscntrl(c) != 0;
    if (nlen == 5 && memcmp(name, "digit", 5) == 0) return isdigit(c) != 0;
    if (nlen == 5 && memcmp(name, "graph", 5) == 0) return isgraph(c) != 0;
    if (nlen == 5 && memcmp(name, "lower", 5) == 0) return islower(c) != 0;
    if (nlen == 5 && memcmp(name, "print", 5) == 0) return isprint(c) != 0;
    if (nlen == 5 && memcmp(name, "punct", 5) == 0) return ispunct(c) != 0;
    if (nlen == 5 && memcmp(name, "space", 5) == 0) return isspace(c) != 0;
    if (nlen == 5 && memcmp(name, "upper", 5) == 0) return isupper(c) != 0;
    if (nlen == 6 && memcmp(name, "xdigit", 6) == 0) return isxdigit(c) != 0;
    return -1;
}

static int sm_collsym(const char *sym, size_t slen, unsigned char *out) {
    if (slen == 1) { *out = (unsigned char)sym[0]; return 1; }
    if (slen == 0) return 0;
    if (slen == 3 && memcmp(sym, "NUL", 3) == 0) { *out = 0; return 1; }
    if (slen == 5 && memcmp(sym, "space", 5) == 0) { *out = ' '; return 1; }
    if (slen == 3 && memcmp(sym, "tab", 3) == 0) { *out = '\t'; return 1; }
    if (slen == 7 && memcmp(sym, "newline", 7) == 0) { *out = '\n'; return 1; }
    if (slen == 6 && memcmp(sym, "hyphen", 6) == 0) { *out = '-'; return 1; }
    if (slen == 6 && memcmp(sym, "period", 6) == 0) { *out = '.'; return 1; }
    if (slen == 5 && memcmp(sym, "slash", 5) == 0) { *out = '/'; return 1; }
    if (slen == 12 && memcmp(sym, "grave-accent", 12) == 0) { *out = '`'; return 1; }
    if (slen == 10 && memcmp(sym, "underscore", 10) == 0) { *out = '_'; return 1; }
    return 0;
}

static const char *sm_parse_delim(const char *p, const char *p_end, char delim, int flags, int *saw_slash) {
    if (p_end - p < 2 || p[0] != '[' || p[1] != delim) return NULL;
    const char *j = p + 2;
    while (p_end - j >= 2) {
        if ((flags & OSH_FNM_PATHNAME) != 0 && *j == '/') *saw_slash = 1;
        if (j[0] == delim && j[1] == ']') {
            if (delim == '=' && j == p + 2) return NULL;
            return j + 2;
        }
        if (delim != '.' && *j == ']') return NULL;
        j++;
    }
    return NULL;
}

/* Scans bracket `[...]` starting at `p[0] == '['`.
 * If valid, returns pointer after closing `]` and sets `*matched` (when `test_c >= 0`).
 * If invalid/unclosed or contains `/` under FNM_PATHNAME, returns NULL. */
static const char *sm_bracket(const char *p, const char *p_end, int test_c, int flags, int *matched) {
    const char *i = p + 1;
    if (i >= p_end) return NULL;
    int negated = 0;
    if (*i == '!' || *i == '^') {
        negated = 1;
        i++;
    }
    int noesc = (flags & OSH_FNM_NOESCAPE) != 0;
    int pathname = (flags & OSH_FNM_PATHNAME) != 0;
    int first = 1;
    int hit = 0;
    unsigned char uc = (test_c >= 0) ? sm_fold((unsigned char)test_c, flags) : 0;

    while (i < p_end) {
        char b = *i;
        if (!first && b == ']') {
            if (matched != NULL) *matched = negated ? !hit : hit;
            return i + 1;
        }
        first = 0;
        if (pathname && b == '/') return NULL;

        if (!noesc && b == '\\') {
            if (i + 1 >= p_end) return NULL;
            unsigned char eb = (unsigned char)i[1];
            if (pathname && eb == '/') return NULL;
            if (i + 2 < p_end && i[2] == '-' && i + 3 < p_end && i[3] != ']') {
                const char *ri = i + 3;
                unsigned char hi = 0;
                int hi_ok = 1;
                if (*ri == '[' && p_end - ri >= 2 && ri[1] == '.') {
                    int ss = 0;
                    const char *ni = sm_parse_delim(ri, p_end, '.', flags, &ss);
                    if (ni != NULL) {
                        if (ss) return NULL;
                        hi_ok = sm_collsym(ri + 2, (size_t)(ni - ri - 4), &hi);
                        ri = ni;
                    } else {
                        hi = (unsigned char)*ri++;
                    }
                } else if (!noesc && *ri == '\\' && ri + 1 < p_end) {
                    hi = (unsigned char)ri[1];
                    if (pathname && hi == '/') return NULL;
                    ri += 2;
                } else {
                    hi = (unsigned char)*ri++;
                    if (pathname && hi == '/') return NULL;
                }
                if (test_c >= 0 && hi_ok) {
                    unsigned char flo = sm_fold(eb, flags);
                    unsigned char fhi = sm_fold(hi, flags);
                    if (uc >= flo && uc <= fhi) hit = 1;
                }
                i = ri;
                continue;
            }
            if (test_c >= 0 && sm_fold(eb, flags) == uc) hit = 1;
            i += 2;
            continue;
        }

        if (b == '[' && p_end - i >= 2) {
            char delim = i[1];
            if (delim == ':' || delim == '.' || delim == '=') {
                int saw_slash = 0;
                const char *ni = sm_parse_delim(i, p_end, delim, flags, &saw_slash);
                if (ni != NULL) {
                    if (saw_slash) return NULL;
                    size_t nlen = (size_t)(ni - i - 4);
                    if (delim == ':') {
                        if (test_c >= 0) {
                            int r = sm_posix_class(i + 2, nlen, (unsigned char)test_c);
                            if (r == 1) hit = 1;
                            else if (r == 0 && (flags & OSH_FNM_CASEFOLD) != 0 && nlen == 5 &&
                                     (memcmp(i + 2, "lower", 5) == 0 || memcmp(i + 2, "upper", 5) == 0)) {
                                if (isalpha((unsigned char)test_c)) hit = 1;
                            }
                        }
                        i = ni;
                        continue;
                    } else if (delim == '.') {
                        unsigned char lo = 0;
                        int lo_ok = sm_collsym(i + 2, nlen, &lo);
                        if (ni < p_end && *ni == '-' && ni + 1 < p_end && ni[1] != ']') {
                            const char *ri = ni + 1;
                            unsigned char hi = 0;
                            int hi_ok = 1;
                            if (*ri == '[' && p_end - ri >= 2 && ri[1] == '.') {
                                int ss = 0;
                                const char *n2 = sm_parse_delim(ri, p_end, '.', flags, &ss);
                                if (n2 != NULL) {
                                    if (ss) return NULL;
                                    hi_ok = sm_collsym(ri + 2, (size_t)(n2 - ri - 4), &hi);
                                    ri = n2;
                                } else {
                                    hi = (unsigned char)*ri++;
                                }
                            } else if (!noesc && *ri == '\\' && ri + 1 < p_end) {
                                hi = (unsigned char)ri[1];
                                if (pathname && hi == '/') return NULL;
                                ri += 2;
                            } else {
                                hi = (unsigned char)*ri++;
                                if (pathname && hi == '/') return NULL;
                            }
                            if (test_c >= 0 && lo_ok && hi_ok) {
                                if (uc >= sm_fold(lo, flags) && uc <= sm_fold(hi, flags)) hit = 1;
                            }
                            i = ri;
                            continue;
                        }
                        if (test_c >= 0 && lo_ok && sm_fold(lo, flags) == uc) hit = 1;
                        i = ni;
                        continue;
                    } else { /* '=' */
                        unsigned char eq = 0;
                        if (sm_collsym(i + 2, nlen, &eq) && test_c >= 0 && sm_fold(eq, flags) == uc) hit = 1;
                        i = ni;
                        continue;
                    }
                }
            }
        }

        if (i + 1 < p_end && i[1] == '-' && i + 2 < p_end && i[2] != ']') {
            const char *ri = i + 2;
            unsigned char hi = 0;
            int hi_ok = 1;
            if (*ri == '[' && p_end - ri >= 2 && ri[1] == '.') {
                int ss = 0;
                const char *ni = sm_parse_delim(ri, p_end, '.', flags, &ss);
                if (ni != NULL) {
                    if (ss) return NULL;
                    hi_ok = sm_collsym(ri + 2, (size_t)(ni - ri - 4), &hi);
                    ri = ni;
                } else {
                    hi = (unsigned char)*ri++;
                }
            } else if (!noesc && *ri == '\\' && ri + 1 < p_end) {
                hi = (unsigned char)ri[1];
                if (pathname && hi == '/') return NULL;
                ri += 2;
            } else {
                hi = (unsigned char)*ri++;
                if (pathname && hi == '/') return NULL;
            }
            if (test_c >= 0 && hi_ok) {
                unsigned char flo = sm_fold((unsigned char)b, flags);
                unsigned char fhi = sm_fold(hi, flags);
                if (uc >= flo && uc <= fhi) hit = 1;
            }
            i = ri;
            continue;
        }

        if (test_c >= 0 && sm_fold((unsigned char)b, flags) == uc) hit = 1;
        i++;
    }
    return NULL;
}

static int sm_is_extglob_op(char c) {
    return c == '?' || c == '*' || c == '+' || c == '@' || c == '!';
}

/* Finds matching `)` for an extglob group whose `(` is at `open_paren`. */
static const char *sm_find_extglob_end(const char *open_paren, const char *p_end, int flags) {
    int noesc = (flags & OSH_FNM_NOESCAPE) != 0;
    const char *i = open_paren + 1;
    int depth = 1;
    while (i < p_end) {
        char c = *i;
        if (!noesc && c == '\\') {
            i += (i + 1 < p_end) ? 2 : 1;
            continue;
        }
        if (c == '[') {
            const char *bend = sm_bracket(i, p_end, -1, flags, NULL);
            if (bend != NULL) {
                i = bend;
                continue;
            }
        }
        if (c == '(') {
            depth++;
        } else if (c == ')') {
            depth--;
            if (depth == 0) return i;
        }
        i++;
    }
    return NULL;
}

static int sm_match_rec(
    const char *p, const char *p_end,
    const char *s, const char *s_end,
    const char *s_orig,
    int flags, int depth
);

static int sm_is_leading_period(const char *s, const char *s_orig, int flags) {
    if ((flags & OSH_FNM_PERIOD) == 0 || *s != '.') return 0;
    if (s == s_orig) return 1;
    if ((flags & OSH_FNM_PATHNAME) != 0 && s > s_orig && s[-1] == '/') return 1;
    return 0;
}

static int sm_match_extglob(
    char op,
    const char *group_start, const char *group_end,
    const char *rest_p, const char *p_end,
    const char *s, const char *s_end,
    const char *s_orig,
    int flags, int depth
) {
    if (depth > 64) return 1;
    int noesc = (flags & OSH_FNM_NOESCAPE) != 0;
    int pathname = (flags & OSH_FNM_PATHNAME) != 0;

    /* Determine max prefix length (cannot cross '/' under FNM_PATHNAME unless op matches? In extglob, '!' cannot match '/' unless explicit). */
    size_t max_len = (size_t)(s_end - s);
    if (op == '!' && pathname) {
        const char *sl = (const char *)memchr(s, '/', max_len);
        if (sl != NULL) max_len = (size_t)(sl - s);
    }

    if (op == '?') {
        if (sm_match_rec(rest_p, p_end, s, s_end, s_orig, flags, depth + 1) == 0) return 0;
        op = '@';
    }

    if (op == '*' || op == '+') {
        if (op == '*') {
            if (sm_match_rec(rest_p, p_end, s, s_end, s_orig, flags, depth + 1) == 0) return 0;
        }
        for (size_t k = 0; k <= (size_t)(s_end - s); ++k) {
            if (op == '*' && k == 0) continue;
            const char *seg_end = s + k;
            int any_branch = 0;
            const char *b = group_start;
            while (b <= group_end) {
                const char *cur = b;
                int paren_d = 0;
                while (cur < group_end) {
                    if (!noesc && *cur == '\\') { cur += (cur + 1 < group_end) ? 2 : 1; continue; }
                    if (*cur == '[') {
                        const char *be = sm_bracket(cur, group_end, -1, flags, NULL);
                        if (be != NULL) { cur = be; continue; }
                    }
                    if (*cur == '(') paren_d++;
                    else if (*cur == ')' && paren_d > 0) paren_d--;
                    else if (*cur == '|' && paren_d == 0) break;
                    cur++;
                }
                if (sm_match_rec(b, cur, s, seg_end, s_orig, flags, depth + 1) == 0) {
                    any_branch = 1;
                    break;
                }
                if (cur >= group_end) break;
                b = cur + 1;
            }
            if (any_branch) {
                if (sm_match_rec(rest_p, p_end, seg_end, s_end, s_orig, flags, depth + 1) == 0) return 0;
                if (k > 0) {
                    if (sm_match_extglob('*', group_start, group_end, rest_p, p_end, seg_end, s_end, s_orig, flags, depth + 1) == 0) return 0;
                }
            }
        }
        return 1;
    }

    if (op == '@') {
        for (size_t k = 0; k <= (size_t)(s_end - s); ++k) {
            const char *seg_end = s + k;
            const char *b = group_start;
            while (b <= group_end) {
                const char *cur = b;
                int paren_d = 0;
                while (cur < group_end) {
                    if (!noesc && *cur == '\\') { cur += (cur + 1 < group_end) ? 2 : 1; continue; }
                    if (*cur == '[') {
                        const char *be = sm_bracket(cur, group_end, -1, flags, NULL);
                        if (be != NULL) { cur = be; continue; }
                    }
                    if (*cur == '(') paren_d++;
                    else if (*cur == ')' && paren_d > 0) paren_d--;
                    else if (*cur == '|' && paren_d == 0) break;
                    cur++;
                }
                if (sm_match_rec(b, cur, s, seg_end, s_orig, flags, depth + 1) == 0) {
                    if (sm_match_rec(rest_p, p_end, seg_end, s_end, s_orig, flags, depth + 1) == 0) return 0;
                    break;
                }
                if (cur >= group_end) break;
                b = cur + 1;
            }
        }
        return 1;
    }

    /* op == '!' */
    int leading_dot = (s < s_end && sm_is_leading_period(s, s_orig, flags));
    for (size_t k = 0; k <= max_len; ++k) {
        if (k > 0 && leading_dot) break;
        const char *seg_end = s + k;
        int any_branch = 0;
        const char *b = group_start;
        while (b <= group_end) {
            const char *cur = b;
            int paren_d = 0;
            while (cur < group_end) {
                if (!noesc && *cur == '\\') { cur += (cur + 1 < group_end) ? 2 : 1; continue; }
                if (*cur == '[') {
                    const char *be = sm_bracket(cur, group_end, -1, flags, NULL);
                    if (be != NULL) { cur = be; continue; }
                }
                if (*cur == '(') paren_d++;
                else if (*cur == ')' && paren_d > 0) paren_d--;
                else if (*cur == '|' && paren_d == 0) break;
                cur++;
            }
            if (sm_match_rec(b, cur, s, seg_end, s_orig, flags, depth + 1) == 0) {
                any_branch = 1;
                break;
            }
            if (cur >= group_end) break;
            b = cur + 1;
        }
        if (!any_branch) {
            if (sm_match_rec(rest_p, p_end, seg_end, s_end, s_orig, flags, depth + 1) == 0) return 0;
        }
    }
    return 1;
}

static int sm_match_rec(
    const char *p, const char *p_end,
    const char *s, const char *s_end,
    const char *s_orig,
    int flags, int depth
) {
    if (depth > 64) return 1;
    int noesc = (flags & OSH_FNM_NOESCAPE) != 0;
    int pathname = (flags & OSH_FNM_PATHNAME) != 0;
    int extmatch = (flags & OSH_FNM_EXTMATCH) != 0;

    while (p < p_end) {
        char pc = *p;
        if (extmatch && sm_is_extglob_op(pc) && p + 1 < p_end && p[1] == '(') {
            const char *gend = sm_find_extglob_end(p + 1, p_end, flags);
            if (gend != NULL) {
                return sm_match_extglob(pc, p + 2, gend, gend + 1, p_end, s, s_end, s_orig, flags, depth + 1);
            }
        }
        if (pc == '*') {
            while (p < p_end && *p == '*') p++;
            if (s < s_end && sm_is_leading_period(s, s_orig, flags)) {
                return 1;
            }
            if (p == p_end) {
                if (pathname && memchr(s, '/', (size_t)(s_end - s)) != NULL) return 1;
                return 0;
            }
            for (const char *t = s; t <= s_end; ++t) {
                if (sm_match_rec(p, p_end, t, s_end, s_orig, flags, depth + 1) == 0) return 0;
                if (t < s_end && pathname && *t == '/') break;
            }
            return 1;
        }
        if (s >= s_end) return 1;
        if (pc == '?') {
            if (pathname && *s == '/') return 1;
            if (sm_is_leading_period(s, s_orig, flags)) return 1;
            p++;
            s++;
            continue;
        }
        if (pc == '[') {
            int matched = 0;
            const char *bend = sm_bracket(p, p_end, (unsigned char)*s, flags, &matched);
            if (bend != NULL) {
                if (pathname && *s == '/') return 1;
                if (sm_is_leading_period(s, s_orig, flags)) return 1;
                if (!matched) return 1;
                p = bend;
                s++;
                continue;
            }
        }
        if (!noesc && pc == '\\') {
            if (p + 1 < p_end) {
                p++;
                pc = *p;
            }
        }
        if (sm_fold((unsigned char)pc, flags) != sm_fold((unsigned char)*s, flags)) {
            return 1;
        }
        p++;
        s++;
    }
    return (s == s_end) ? 0 : 1;
}

int strmatch(const char *pattern, const char *string, int flags) {
    if (pattern == NULL || string == NULL) return 1;
    size_t plen = strlen(pattern);
    size_t slen = strlen(string);
    return sm_match_rec(pattern, pattern + plen, string, string + slen, string, flags, 0);
}

typedef struct {
    char *word;
    int flags;
} OshBashWordDesc;

typedef struct OshBashWordList {
    struct OshBashWordList *next;
    OshBashWordDesc *word;
} OshBashWordList;

typedef int (*OshBashBuiltinFn)(OshBashWordList *);
typedef int (*OshBashLoadFn)(const char *);
typedef void (*OshBashUnloadFn)(const char *);

typedef struct {
    const char *name;
    OshBashBuiltinFn function;
    int flags;
    const char **long_doc;
    const char *short_doc;
    char *handle;
} OshBashBuiltinStruct;

typedef struct {
    void *dl_handle;
    OshBashBuiltinFn func;
    OshBashUnloadFn unload_fn;
} OshLoadedBuiltin;

static void write_dl_err(uint8_t *out_err, uint64_t cap, uint64_t *out_len, const char *msg) {
    if (out_len == NULL) return;
    size_t len = (msg != NULL) ? strlen(msg) : 0;
    if (out_err != NULL && cap > 0 && len > 0) {
        size_t copy = len < (size_t)cap ? len : (size_t)cap;
        memcpy(out_err, msg, copy);
        *out_len = (uint64_t)copy;
    } else {
        *out_len = 0;
    }
}

static int ensure_strmatch_exported_global(void) {
    static _Atomic int bridge_state = 0; /* 0 = init, 1 = ready, -1 = unavailable */
    int st = atomic_load_explicit(&bridge_state, memory_order_acquire);
    if (st == 1) return 1;
    if (st == -1) return 0;
    if (dlsym(RTLD_DEFAULT, "strmatch") != NULL) {
        atomic_store_explicit(&bridge_state, 1, memory_order_release);
        return 1;
    }
    const char *tmp = getenv("TMPDIR");
    if (tmp == NULL || tmp[0] == '\0') tmp = "/tmp";
    char c_path[PATH_MAX];
    char so_path[PATH_MAX];
    pid_t me = getpid();
    if (snprintf(c_path, sizeof(c_path), "%s/osh-sm-bridge-%ld.c", tmp, (long)me) >= (int)sizeof(c_path) ||
        snprintf(so_path, sizeof(so_path), "%s/osh-sm-bridge-%ld.so", tmp, (long)me) >= (int)sizeof(so_path)) {
        atomic_store_explicit(&bridge_state, -1, memory_order_release);
        return 0;
    }
    FILE *fp = fopen(c_path, "w");
    if (fp == NULL) {
        atomic_store_explicit(&bridge_state, -1, memory_order_release);
        return 0;
    }
    fputs("static int (*g_sm)(const char*, const char*, int) = 0;\n"
          "void osh_bridge_set_strmatch(int (*fn)(const char*, const char*, int)) { g_sm = fn; }\n"
          "int strmatch(const char *p, const char *s, int f) { return g_sm ? g_sm(p, s, f) : 1; }\n", fp);
    fclose(fp);

    const char *cc = getenv("CC");
    if (cc == NULL || cc[0] == '\0') cc = "cc";
    pid_t pid = fork();
    int compiled = 0;
    if (pid == 0) {
        char *cc_argv[6];
        cc_argv[0] = (char *)cc;
        cc_argv[1] = (char *)"-shared";
        cc_argv[2] = (char *)"-fPIC";
        cc_argv[3] = (char *)"-o";
        cc_argv[4] = so_path;
        cc_argv[5] = c_path;
        char *cc_args[7] = { cc_argv[0], cc_argv[1], cc_argv[2], cc_argv[3], cc_argv[4], cc_argv[5], NULL };
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            (void)dup2(devnull, STDOUT_FILENO);
            (void)dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
        execvp(cc, cc_args);
        _exit(127);
    } else if (pid > 0) {
        int wst = 0;
        while (waitpid(pid, &wst, 0) < 0 && errno == EINTR) {}
        if (WIFEXITED(wst) && WEXITSTATUS(wst) == 0) compiled = 1;
    }
    (void)unlink(c_path);
    if (!compiled) {
        (void)unlink(so_path);
        atomic_store_explicit(&bridge_state, -1, memory_order_release);
        return 0;
    }
    void *bh = dlopen(so_path, RTLD_NOW | RTLD_GLOBAL);
    (void)unlink(so_path);
    if (bh == NULL) {
        atomic_store_explicit(&bridge_state, -1, memory_order_release);
        return 0;
    }
    void *reg = dlsym(bh, "osh_bridge_set_strmatch");
    if (reg == NULL) {
        atomic_store_explicit(&bridge_state, -1, memory_order_release);
        return 0;
    }
    typedef void (*SetSmFn)(int (*)(const char *, const char *, int));
    SetSmFn set_fn = NULL;
    memcpy(&set_fn, &reg, sizeof(set_fn));
    set_fn(strmatch);
    atomic_store_explicit(&bridge_state, 1, memory_order_release);
    return 1;
}

int32_t osh_sys_dl_load_builtin(
    const uint8_t *path, uint64_t path_len,
    const uint8_t *name, uint64_t name_len,
    uint64_t *out_handle,
    uint8_t *out_err, uint64_t out_err_cap, uint64_t *out_err_len
) {
    if (out_handle == NULL || out_err_len == NULL) return EINVAL;
    *out_handle = 0;
    *out_err_len = 0;
    if (path_len == 0 || name_len == 0) {
        write_dl_err(out_err, out_err_cap, out_err_len, "invalid shared object or builtin name");
        return EINVAL;
    }
    char *cpath = dup_cstr(path, path_len);
    char *cname = dup_cstr(name, name_len);
    if (cpath == NULL || cname == NULL) {
        free(cpath);
        free(cname);
        write_dl_err(out_err, out_err_cap, out_err_len, "invalid shared object or builtin name");
        return EINVAL;
    }

    size_t nlen = strlen(cname);
    char *struct_sym = (char *)malloc(nlen + 8);
    if (struct_sym == NULL) {
        free(cpath);
        free(cname);
        return ENOMEM;
    }
    memcpy(struct_sym, cname, nlen);
    memcpy(struct_sym + nlen, "_struct", 8);

    (void)dlerror();
    void *dl_h = dlopen(cpath, RTLD_NOW | RTLD_LOCAL);
    if (dl_h == NULL) {
        const char *dle = dlerror();
        if (dle != NULL && strstr(dle, "strmatch") != NULL && ensure_strmatch_exported_global()) {
            (void)dlerror();
            dl_h = dlopen(cpath, RTLD_NOW | RTLD_LOCAL);
            dle = (dl_h == NULL) ? dlerror() : NULL;
        }
        if (dl_h == NULL) {
            char msg[512];
            snprintf(msg, sizeof(msg), "cannot open shared object %s: %s",
                     cpath, dle ? dle : "unknown dynamic linker error");
            write_dl_err(out_err, out_err_cap, out_err_len, msg);
            free(struct_sym);
            free(cpath);
            free(cname);
            return ENOENT;
        }
    }

    (void)dlerror();
    void *sym = dlsym(dl_h, struct_sym);
    free(struct_sym);
    if (sym == NULL) {
        const char *dle = dlerror();
        char msg[512];
        snprintf(msg, sizeof(msg), "cannot find %s in %s: %s",
                 cname, cpath, dle ? dle : "missing symbol");
        write_dl_err(out_err, out_err_cap, out_err_len, msg);
        dlclose(dl_h);
        free(cpath);
        free(cname);
        return ENOENT;
    }

    const OshBashBuiltinStruct *bs = (const OshBashBuiltinStruct *)sym;
    if (bs->function == NULL) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s: missing builtin function", cname);
        write_dl_err(out_err, out_err_cap, out_err_len, msg);
        dlclose(dl_h);
        free(cpath);
        free(cname);
        return EINVAL;
    }

    char *load_sym = (char *)malloc(nlen + 14);
    OshBashLoadFn load_fn = NULL;
    if (load_sym != NULL) {
        memcpy(load_sym, cname, nlen);
        memcpy(load_sym + nlen, "_builtin_load", 14);
        void *lp = dlsym(dl_h, load_sym);
        if (lp != NULL) memcpy(&load_fn, &lp, sizeof(load_fn));
        free(load_sym);
    }

    char *unload_sym = (char *)malloc(nlen + 16);
    OshBashUnloadFn unload_fn = NULL;
    if (unload_sym != NULL) {
        memcpy(unload_sym, cname, nlen);
        memcpy(unload_sym + nlen, "_builtin_unload", 16);
        void *up = dlsym(dl_h, unload_sym);
        if (up != NULL) memcpy(&unload_fn, &up, sizeof(unload_fn));
        free(unload_sym);
    }

    if (load_fn != NULL && load_fn(cname) == 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "%s: load failed", cname);
        write_dl_err(out_err, out_err_cap, out_err_len, msg);
        dlclose(dl_h);
        free(cpath);
        free(cname);
        return EIO;
    }

    OshLoadedBuiltin *entry = (OshLoadedBuiltin *)malloc(sizeof(OshLoadedBuiltin));
    if (entry == NULL) {
        if (unload_fn != NULL) unload_fn(cname);
        dlclose(dl_h);
        free(cpath);
        free(cname);
        return ENOMEM;
    }
    entry->dl_handle = dl_h;
    entry->func = bs->function;
    entry->unload_fn = unload_fn;

    free(cpath);
    free(cname);
    *out_handle = (uint64_t)(uintptr_t)entry;
    return 0;
}

int32_t osh_sys_dl_unload_builtin(uint64_t handle, const uint8_t *name, uint64_t name_len) {
    if (handle == 0) return EINVAL;
    OshLoadedBuiltin *entry = (OshLoadedBuiltin *)(uintptr_t)handle;
    if (entry->unload_fn != NULL && name != NULL && name_len > 0) {
        char *cname = dup_cstr(name, name_len);
        if (cname != NULL) {
            entry->unload_fn(cname);
            free(cname);
        }
    }
    if (entry->dl_handle != NULL) {
        (void)dlclose(entry->dl_handle);
    }
    free(entry);
    return 0;
}

int32_t osh_sys_dl_call_builtin(
    uint64_t handle,
    const uint8_t *argv_nul, uint64_t argv_len,
    int32_t *out_rc
) {
    if (handle == 0 || out_rc == NULL) return EINVAL;
    *out_rc = 1;
    OshLoadedBuiltin *entry = (OshLoadedBuiltin *)(uintptr_t)handle;
    if (entry->func == NULL) return EINVAL;

    char **argv = NULL;
    int err = parse_nul_list(argv_nul, argv_len, &argv);
    if (err != 0) return err;

    size_t argc = 0;
    while (argv[argc] != NULL) argc++;

    OshBashWordList *head = NULL;
    OshBashWordList *nodes = NULL;
    OshBashWordDesc *descs = NULL;
    char **word_bufs = NULL;

    if (argc > 0) {
        nodes = (OshBashWordList *)calloc(argc, sizeof(OshBashWordList));
        descs = (OshBashWordDesc *)calloc(argc, sizeof(OshBashWordDesc));
        word_bufs = (char **)calloc(argc, sizeof(char *));
        if (nodes == NULL || descs == NULL || word_bufs == NULL) {
            free(nodes);
            free(descs);
            free(word_bufs);
            free(argv);
            return ENOMEM;
        }
        for (size_t i = 0; i < argc; ++i) {
            size_t len = strlen(argv[i]);
            word_bufs[i] = (char *)malloc(len + 1);
            if (word_bufs[i] == NULL) {
                for (size_t k = 0; k < i; ++k) free(word_bufs[k]);
                free(nodes);
                free(descs);
                free(word_bufs);
                free(argv);
                return ENOMEM;
            }
            memcpy(word_bufs[i], argv[i], len + 1);
            descs[i].word = word_bufs[i];
            descs[i].flags = 0;
            nodes[i].word = &descs[i];
            nodes[i].next = (i + 1 < argc) ? &nodes[i + 1] : NULL;
        }
        head = &nodes[0];
    }

    int rc = entry->func(head);
    *out_rc = (int32_t)rc;

    if (word_bufs != NULL) {
        for (size_t i = 0; i < argc; ++i) free(word_bufs[i]);
        free(word_bufs);
    }
    free(descs);
    free(nodes);
    free(argv);
    return 0;
}
