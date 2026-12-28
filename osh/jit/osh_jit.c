/* W^X page-sealed CodeArena and SysV AMD64 trampoline for `osh.jit`.
 * Isolated inside the second (and only other) FFI package in osh-blood. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#endif

typedef int32_t (*osh_jit_fn_t)(
    int64_t *slots,
    uint64_t num_slots,
    uint64_t *dirty_mask,
    const volatile uint64_t *pending_sig
);

int32_t osh_jit_arch_supported(void) {
#if defined(__x86_64__) && (defined(__linux__) || defined(__APPLE__))
    return 1;
#elif defined(__aarch64__) && (defined(__linux__) || defined(__APPLE__))
    return 2;
#else
    return 0;
#endif
}

static void osh_jit_fill_trap_padding(uint8_t *dst, uint64_t code_len, uint64_t page_span) {
    if (code_len >= page_span) return;
#if defined(__aarch64__)
    uint64_t pos = (code_len + 3u) & ~3u;
    if (pos > page_span) {
        memset(dst + code_len, 0, (size_t)(page_span - code_len));
        return;
    }
    if (pos > code_len) {
        memset(dst + code_len, 0, (size_t)(pos - code_len));
    }
    static const uint8_t brk0[4] = { 0x00u, 0x00u, 0x20u, 0xD4u }; /* brk #0 */
    while (pos + 4u <= page_span) {
        memcpy(dst + pos, brk0, 4u);
        pos += 4u;
    }
    if (pos < page_span) {
        memset(dst + pos, 0, (size_t)(page_span - pos));
    }
#else
    memset(dst + code_len, 0xCC, (size_t)(page_span - code_len));
#endif
}

uint64_t osh_jit_page_size(void) {
    long ps = sysconf(_SC_PAGESIZE);
    return (ps > 0) ? (uint64_t)ps : 4096u;
}

int32_t osh_jit_alloc_chunk(uint64_t size, uint64_t *out_base) {
    if (out_base == NULL || size == 0) return EINVAL;
    *out_base = 0;
#if defined(__APPLE__) && defined(MAP_JIT)
    void *p = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, -1, 0);
    if (p == MAP_FAILED) return errno;
    pthread_jit_write_protect_np(1);
    *out_base = (uint64_t)(uintptr_t)p;
    return 0;
#elif defined(__linux__)
    void *p = mmap(NULL, (size_t)size, PROT_NONE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return errno;
    *out_base = (uint64_t)(uintptr_t)p;
    return 0;
#else
    (void)size;
    return ENOSYS;
#endif
}

int32_t osh_jit_publish_page(
    uint64_t base,
    uint64_t page_off,
    uint64_t page_span,
    const uint8_t *code,
    uint64_t code_len
) {
    if (base == 0 || page_span == 0 || code_len > page_span) return EINVAL;
    uint64_t ps = osh_jit_page_size();
    if ((base % ps) != 0 || (page_off % ps) != 0 || (page_span % ps) != 0) {
        return EINVAL;
    }
    uint8_t *dst = (uint8_t *)(uintptr_t)(base + page_off);
#if defined(__APPLE__) && defined(MAP_JIT)
    pthread_jit_write_protect_np(0);
    if (code_len > 0 && code != NULL) {
        memcpy(dst, code, (size_t)code_len);
    }
    if (code_len < page_span) {
        osh_jit_fill_trap_padding(dst, code_len, page_span);
    }
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate(dst, (size_t)page_span);
    return 0;
#elif defined(__linux__)
    if (mprotect(dst, (size_t)page_span, PROT_READ | PROT_WRITE) != 0) {
        return errno;
    }
    if (code_len > 0 && code != NULL) {
        memcpy(dst, code, (size_t)code_len);
    }
    if (code_len < page_span) {
        osh_jit_fill_trap_padding(dst, code_len, page_span);
    }
    if (mprotect(dst, (size_t)page_span, PROT_READ | PROT_EXEC) != 0) {
        int err = errno;
        (void)mprotect(dst, (size_t)page_span, PROT_NONE);
        return err;
    }
#if defined(__aarch64__)
    __builtin___clear_cache((char *)dst, (char *)(dst + page_span));
#endif
    return 0;
#else
    (void)dst;
    (void)code;
    return ENOSYS;
#endif
}

int32_t osh_jit_unmap_chunk(uint64_t base, uint64_t size) {
    if (base == 0 || size == 0) return 0;
    if (munmap((void *)(uintptr_t)base, (size_t)size) != 0) return errno;
    return 0;
}

int32_t osh_jit_invoke_i64(
    uint64_t entry_addr,
    int64_t *slots,
    uint64_t num_slots,
    uint64_t *dirty_mask,
    uint64_t pending_sig_addr
) {
    if (entry_addr == 0 || dirty_mask == NULL) return 3;
    osh_jit_fn_t fn = (osh_jit_fn_t)(uintptr_t)entry_addr;
    return fn(
        slots,
        num_slots,
        dirty_mask,
        (const volatile uint64_t *)(uintptr_t)pending_sig_addr
    );
}

uint64_t osh_jit_slice_ptr(const uint8_t *buf, uint64_t len) {
    if (len == 0 || buf == NULL) return 0u;
    return (uint64_t)(uintptr_t)buf;
}

void osh_jit_read_slice(uint64_t ptr, uint64_t len, uint8_t *dst, uint64_t dst_len) {
    if (len == 0 || ptr == 0 || dst == NULL || len > dst_len) return;
    memcpy(dst, (const void *)(uintptr_t)ptr, (size_t)len);
}
