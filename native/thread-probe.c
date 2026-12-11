/* SPDX-License-Identifier: MIT
 * Bare ABI diagnostic using real SDK allocation and native Mesa CPU sync.
 * No ordinary worker-side kernel ABI calls or GPU submission.
 */
#include <pinstant/pin_abi.h>
#include <pinstant/pin_threads.h>
#include <pinstant/pin_thread_sync.h>
#include <pinstant/pin_thread_libc.h>
#include <stdlib.h>
#include <errno.h>
#include "pinstant_vk_sync.h"
#include "pinstant_v3d.h"
#include "drm-uapi/v3d_drm.h"
#define WORKERS 8
#define ROUNDS 2000
#include <stddef.h>

struct note {
    uint32_t namesz, descsz, type;
    char name[12];
    struct pin_elf_note_desc desc;
};
__attribute__((used, section(".note.pinstant"), aligned(4)))
static const struct note note = {9, sizeof(struct pin_elf_note_desc),
    PIN_NOTE_TYPE_ABI, "Pinstant", {1, offsetof(struct pin_abi, time_us)+8,
    65536, 0, "thread-probe"}};
static const struct pin_abi *os;
static const struct pin_threads_api *threads;
static volatile uint32_t gate, ready, count;
static struct context { uint32_t id, local_count, core, timer_word; uint64_t stack; } contexts[WORKERS+1];
static struct pin_thread_mutex mutex;
static struct pin_thread_cond condition;
static uint32_t protected_count;
static uint32_t main_call_count;
static int64_t main_identity(void *arg) {
    uint64_t core;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(core));
    if ((core&3) != 1 || threads->current() || threads->tls_get() != &contexts[0] || errno != 123)
        return -1;
    main_call_count++;
    int64_t nested;
    if (threads->main_call(main_identity,arg,&nested) != PIN_E_BUSY) return -2;
    return *(uint64_t *)arg ^ INT64_C(0x123456789abcdef0);
}
static void log_line(const char *s) {
    size_t n = 0; while (s[n]) n++;
    os->sys_log(PIN_LOG_INFO, s, n);
}
static void fail(const char *s) {
    log_line(s); os->sys_exit(1);
    for (;;) {}
}
void __pin_heap_init(void) {
    struct pin_mem_region heap;
    if (os->mem_region(PIN_MEM_HEAP, &heap)) fail("APPTHREADS heap region failure\n");
    libc_heap_init((void *)(uintptr_t)heap.base, (size_t)heap.size);
}
static int reuse_worker(void *arg) {
    return errno == 0 && threads->tls_get() == arg ? 77 : -20;
}
static struct pinstant_vk_sync_domain vk_domain;
static struct pinstant_vk_sync_type vk_type;
static struct pinstant_vk_sync_domain *vk_get_domain(struct vk_device *device) {
    (void)device;
    return &vk_domain;
}
struct vk_wait_info {
    struct pinstant_vk_sync_payload *payload;
    uint32_t ready, done;
};
static int vk_wait_worker(void *arg) {
    struct vk_wait_info *w = arg;
    if (pinstant_vk_sync_payload_wait(w->payload,0) != VK_TIMEOUT) return -31;
    __atomic_store_n(&w->ready,1,__ATOMIC_RELEASE);
    int r = pinstant_vk_sync_payload_wait(w->payload,UINT64_MAX);
    __atomic_store_n(&w->done,1,__ATOMIC_RELEASE);
    return r;
}
static struct vk_sync *vk_new_sync(void) {
    struct vk_sync *s = calloc(1,vk_type.vk.size);
    if (!s) fail("VK_SYNC allocation failure\n");
    s->type = &vk_type.vk;
    if (vk_type.vk.init(NULL,s,0)) fail("VK_SYNC init failure\n");
    return s;
}
static void vk_native_probe(void) {
    if (pinstant_vk_sync_domain_init(&vk_domain,threads)) fail("VK_SYNC domain failure\n");
    pinstant_vk_sync_type_init(&vk_type,vk_get_domain);
    struct vk_sync *a = vk_new_sync(), *b = vk_new_sync();
    struct vk_sync_wait wait = {.sync=a};
    uint64_t before = threads->clock_us();
    if (vk_type.vk.wait_many(NULL,1,&wait,0,before*1000+1000000) != VK_TIMEOUT ||
        threads->clock_us()-before < 1000) fail("VK_SYNC deadline failure\n");
    if (vk_type.vk.features & VK_SYNC_FEATURE_TIMELINE)
        fail("VK_SYNC unsupported capabilities\n");
    void *stack = malloc(65536);
    if (!stack) fail("VK_SYNC stack allocation failure\n");
    for (unsigned i=0;i<1001;i++) {
        if (vk_type.vk.reset(NULL,a)) fail("VK_SYNC reset failure\n");
        struct vk_wait_info w = {0};
        if (pinstant_vk_sync_capture(a,&w.payload)) fail("VK_SYNC capture failure\n");
        struct pin_thread_desc d = {sizeof(d),0,vk_wait_worker,&w,stack,65536,&w};
        uint64_t handle;
        if (threads->create(&d,&handle)) fail("VK_SYNC worker create failure\n");
        uint64_t start = threads->clock_us();
        while (!__atomic_load_n(&w.ready,__ATOMIC_ACQUIRE)) {
            if (threads->clock_us()-start > 2000000) fail("VK_SYNC waiter startup timeout\n");
            threads->yield();
        }
        if (i==1000) pinstant_vk_sync_domain_lost(&vk_domain);
        else {
            if (vk_type.vk.move(NULL,b,a) || vk_type.vk.signal(NULL,a,0))
                fail("VK_SYNC payload move failure\n");
            threads->yield();
            if (__atomic_load_n(&w.done,__ATOMIC_ACQUIRE)) fail("VK_SYNC completed early\n");
            if (pinstant_vk_sync_payload_signal(w.payload)) fail("VK_SYNC signal failure\n");
        }
        int result;
        if (threads->join(handle,&result,2000000) || result != (i==1000 ? VK_ERROR_DEVICE_LOST : VK_SUCCESS))
            fail("VK_SYNC worker wait/join failure\n");
        pinstant_vk_sync_payload_release(w.payload);
    }
    free(stack);
    vk_type.vk.finish(NULL,a); vk_type.vk.finish(NULL,b); free(a); free(b);
    if (pinstant_vk_sync_domain_finish(&vk_domain) || libc_heap_used()) fail("VK_SYNC cleanup failure\n");
    log_line("VK_SYNC PASS: 1000 native payload moves; no early signal\n");
    log_line("VK_SYNC PASS: deadline; device loss; heap empty\n");
}
static int worker(void *arg) {
    struct context *c = arg;
    if (threads->tls_get() != c || !threads->current() || errno != 0) return -1;
    if (pin_thread_libc_init(threads) != PIN_E_ACCES) return -21;
    if (malloc(SIZE_MAX) || errno != ENOMEM) return -22;
    if (calloc(SIZE_MAX,2) || errno != ENOMEM) return -23;
    errno = 0;
    for (unsigned i=0;i<64;i++) {
        uint64_t input = ((uint64_t)c->id<<32)|i;
        int64_t output;
        if (threads->main_call(main_identity,&input,&output) ||
            output != (int64_t)(input ^ INT64_C(0x123456789abcdef0)) || errno != 0)
            return -41;
    }
    struct drm_v3d_create_bo gpu_bo = {.size=4096};
    if (pinstant_v3d_ioctl(DRM_IOCTL_V3D_CREATE_BO,&gpu_bo)) return -42;
    unsigned char *gpu_map = pinstant_v3d_map(gpu_bo.handle,4096);
    if (!gpu_map) return -43;
    for (unsigned j=0;j<4096;j++) gpu_map[j]=(unsigned char)c->id;
    struct drm_v3d_get_bo_offset gpu_offset = {.handle=gpu_bo.handle};
    if (pinstant_v3d_ioctl(DRM_IOCTL_V3D_GET_BO_OFFSET,&gpu_offset) ||
        gpu_offset.offset != gpu_bo.offset) return -44;
    struct drm_gem_close gpu_close = {.handle=gpu_bo.handle};
    if (pinstant_v3d_ioctl(DRM_IOCTL_GEM_CLOSE,&gpu_close)) return -45;
    uint64_t core;
    volatile uint32_t stack_mark = 0;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(core));
    c->core = (uint32_t)core & 3;
    if (c->core < 2 || c->core > 3 || (uint64_t)(uintptr_t)&stack_mark < c->stack ||
        (uint64_t)(uintptr_t)&stack_mark >= c->stack+65536) return -5;
    uint64_t fp_expected, fpsr_expected = c->id & 31;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fp_expected));
    fp_expected = (fp_expected & ~(3ull<<22)) | ((uint64_t)(c->id & 3)<<22);
    __asm__ volatile("msr fpcr, %0; msr fpsr, %1; isb" :: "r"(fp_expected), "r"(fpsr_expected) : "memory");
    uint64_t start = threads->clock_us();
    if (threads->wait_word(&c->timer_word, 0, 1000) != PIN_E_TIMEDOUT ||
        threads->clock_us()-start < 1000) return -11;
    __atomic_add_fetch(&ready, 1, __ATOMIC_RELEASE);
    if (pin_thread_mutex_lock(threads, &mutex, UINT64_MAX)) return -6;
    while (!__atomic_load_n(&gate, __ATOMIC_ACQUIRE))
        if (pin_thread_cond_wait(threads, &condition, &mutex, UINT64_MAX)) return -2;
    if (pin_thread_mutex_unlock(threads, &mutex)) return -7;
    for (unsigned i=0; i<ROUNDS; i++) {
        if (threads->tls_get() != c) return -3;
        uint64_t fp, fpsr;
        __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(fp), "=r"(fpsr));
        if (fp != fp_expected || (fpsr & 31) != fpsr_expected) return -10;
        int marker = 1000+(int)c->id;
        errno = marker;
        unsigned n = 19+i%128;
        unsigned char *p = malloc(n);
        if (!p) return -12;
        for (unsigned j=0; j<n; j++) p[j]=(unsigned char)(c->id+i);
        unsigned char *q = realloc(p,n+500);
        if (!q) { free(p); return -13; }
        for (unsigned j=0; j<n; j++) if (q[j] != (unsigned char)(c->id+i)) return -14;
        free(q);
        q = calloc(7,13);
        if (!q) return -15;
        for (unsigned j=0; j<91; j++) if (q[j]) return -16;
        free(q);
        void *aligned = 0;
        if (posix_memalign(&aligned,64,97) || ((uintptr_t)aligned & 63)) return -17;
        free(aligned);
        c->local_count++;
        if (pin_thread_mutex_lock(threads, &mutex, UINT64_MAX)) return -8;
        protected_count++;
        if (pin_thread_mutex_unlock(threads, &mutex)) return -9;
        __atomic_add_fetch(&count, 1, __ATOMIC_RELAXED);
        if (threads->yield()) return -4;
        if (errno != marker) return -18;
    }
    return (int)c->id * 11;
}
static int waiting_worker(void *arg) {
    (void)arg;
    __atomic_store_n(&ready, 1, __ATOMIC_RELEASE);
    for (;;) threads->wait_word(&gate, 0, UINT64_MAX);
}
int _pin_start(const struct pin_boot *boot) {
    os = boot->get_abi(1, offsetof(struct pin_abi, time_us)+8);
    if (!os) return 1;
    threads = (const struct pin_threads_api *)boot->get_abi(PIN_THREADS_ABI, sizeof(*threads));
    if (!threads) { log_line("APPTHREADS unavailable: PTH1 runtime ABI not present\n"); return 2; }
    if (threads->abi_major != PIN_THREADS_ABI || threads->abi_minor < 2 || threads->size < sizeof(*threads))
        fail("APPTHREADS unsupported extension version\n");
    __pin_heap_init();
    if (pin_thread_libc_init(threads)) fail("APPTHREADS libc init failure\n");
    if (pinstant_v3d_init_threaded(os,threads)) fail("V3D_DISPATCH transport init failure\n");
    errno = 123;
    struct pin_thread_caps caps; caps.size = sizeof(caps);
    if (threads->query(&caps) || caps.max_workers < WORKERS || !(caps.flags & PIN_THREAD_MULTIPLEXED)) fail("APPTHREADS capability failure\n");
    struct pin_mem_region heap;
    if (os->mem_region(PIN_MEM_HEAP, &heap) || heap.size < WORKERS*65536 || (heap.base & 15))
        fail("APPTHREADS heap failure\n");
    for (unsigned i=0; i<WORKERS+1; i++) { contexts[i].id = i; contexts[i].local_count = 0; }
    if (threads->tls_set(&contexts[0])) fail("APPTHREADS main TLS failure\n");
    uint64_t handles[WORKERS];
    void *stacks[WORKERS];
    struct pin_thread_desc d;
    d.size = sizeof(d); d.flags = 0; d.entry = worker; d.stack_size = 65536;
    for (unsigned i=0; i<WORKERS; i++) {
        d.arg = &contexts[i+1]; d.tls = d.arg;
        stacks[i] = malloc(65536);
        if (!stacks[i]) fail("APPTHREADS stack allocation failure\n");
        d.stack = stacks[i];
        contexts[i+1].stack = (uint64_t)(uintptr_t)d.stack;
        int r;
        uint64_t start = os->time_us();
        do { r = threads->create(&d, &handles[i]);
             if (r == PIN_E_BUSY) os->sys_yield();
        } while (r == PIN_E_BUSY && os->time_us()-start < 2000000);
        if (r) fail("APPTHREADS create failure\n");
    }
    uint64_t start = os->time_us();
    while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) != WORKERS) {
        if (os->time_us()-start > 2000000) fail("APPTHREADS worker startup timeout\n");
        os->sys_yield();
    }
    if (threads->join(handles[0], NULL, 0) != PIN_E_TIMEDOUT)
        fail("APPTHREADS join poll failure\n");
    if (pin_thread_mutex_lock(threads, &mutex, UINT64_MAX)) fail("APPTHREADS gate lock failure\n");
    __atomic_store_n(&gate, 1, __ATOMIC_RELEASE);
    pin_thread_cond_signal(threads, &condition, UINT32_MAX);
    pin_thread_mutex_unlock(threads, &mutex);
    for (unsigned i=0; i<WORKERS; i++) {
        int result;
        if (threads->join(handles[i], &result, 2000000) || result != (int)(i+1)*11 ||
            contexts[i+1].local_count != ROUNDS) fail("APPTHREADS result failure\n");
    }
    if (errno != 123) fail("APPTHREADS main errno isolation failure\n");
    if (main_call_count != WORKERS*64) fail("MAIN_CALL count failure\n");
    log_line("MAIN_CALL PASS: 512 callbacks on core 1; TLS and errno\n");
    log_line("V3D_DISPATCH PASS: 8 worker BO create/map/info/free\n");
    for (unsigned i=0; i<WORKERS; i++) free(stacks[i]);
    if (libc_heap_used()) fail("APPTHREADS heap accounting failure\n");
    if (count != WORKERS*ROUNDS || protected_count != WORKERS*ROUNDS || threads->tls_get() != &contexts[0]) fail("APPTHREADS TLS/atomics failure\n");
    uint32_t core_mask = 0;
    for (unsigned i=1; i<=WORKERS; i++) core_mask |= 1u << contexts[i].core;
    if (core_mask != 12) fail("APPTHREADS core placement failure\n");
    log_line("APPTHREADS PASS: 8 contexts / 2 cores; TLS and stack isolation\n");
    log_line("APPTHREADS PASS: atomic=16000 mutex=16000; cond wait and joins\n");
    log_line("APPTHREADS PASS: deadlines; FPCR/FPSR saved across switches\n");
    log_line("APPTHREADS PASS: real SDK malloc/realloc/calloc/alignment; errno\n");
    d.entry = reuse_worker; d.arg = &contexts[1]; d.tls = d.arg;
    d.stack = malloc(65536);
    if (!d.stack || threads->create(&d,&handles[0])) fail("APPTHREADS reuse setup failure\n");
    int reuse;
    if (threads->join(handles[0],&reuse,2000000) || reuse != 77) fail("APPTHREADS errno generation failure\n");
    free(d.stack);
    if (libc_heap_used()) fail("APPTHREADS reused heap accounting failure\n");
    log_line("APPTHREADS PASS: reused context errno starts at zero; heap empty\n");
    vk_native_probe();
    gate = ready = 0;
    d.entry = waiting_worker; d.stack = malloc(65536);
    if (!d.stack) fail("APPTHREADS waiter stack failure\n");
    int r;
    start = os->time_us();
    do { r = threads->create(&d, &handles[0]); if (r == PIN_E_BUSY) os->sys_yield(); }
    while (r == PIN_E_BUSY && os->time_us()-start < 2000000);
    if (r) fail("APPTHREADS cancellation setup failure\n");
    start = os->time_us();
    while (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) {
        if (os->time_us()-start > 2000000) fail("APPTHREADS cancellation startup timeout\n");
        os->sys_yield();
    }
    log_line("APPTHREADS exiting with live waiter: kernel must retire before reclaim\n");
    os->sys_exit(0);
    return 0;
}
