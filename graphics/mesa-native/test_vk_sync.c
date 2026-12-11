/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "pinstant_vk_sync.h"
#include <assert.h>
#include <errno.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static atomic_uint waits_entered, spurious, fail_alloc, allocations;
static bool allocation_fails(void) {
   unsigned n=atomic_load(&fail_alloc);
   while(n && !atomic_compare_exchange_weak(&fail_alloc,&n,n-1)) {}
   return n==1;
}
void *sync_test_malloc(size_t n) {
   if (allocation_fails()) return NULL;
   void *p = malloc(n);
   if (p) atomic_fetch_add(&allocations, 1);
   return p;
}
void *sync_test_calloc(size_t n, size_t size) {
   if (allocation_fails()) return NULL;
   void *p = calloc(n, size);
   if (p) atomic_fetch_add(&allocations, 1);
   return p;
}
void sync_test_free(void *p) {
   if (p) atomic_fetch_sub(&allocations, 1);
   free(p);
}
static uint64_t clock_us(void) {
   struct timespec t;
   assert(!clock_gettime(CLOCK_MONOTONIC, &t));
   return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
static int wait_word(volatile uint32_t *p, uint32_t expected, uint64_t us) {
   atomic_fetch_add(&waits_entered, 1);
   if (atomic_exchange(&spurious, 0)) return 0;
   struct timespec t = {us / 1000000, (us % 1000000) * 1000};
   int r = syscall(SYS_futex, p, FUTEX_WAIT_PRIVATE, expected,
                   us == UINT64_MAX ? NULL : &t, NULL, 0);
   if (!r || errno == EINTR) return 0;
   return errno == EAGAIN ? PIN_E_AGAIN : errno == ETIMEDOUT ? PIN_E_TIMEDOUT : PIN_E_IO;
}
static int wake_word(volatile uint32_t *p, uint32_t n) {
   return syscall(SYS_futex, p, FUTEX_WAKE_PRIVATE, n > INT32_MAX ? INT32_MAX : n, NULL, NULL, 0);
}
static const struct pin_threads_api api = {
   .abi_major = PIN_THREADS_ABI, .abi_minor = 2, .size = sizeof(api),
   .clock_us = clock_us, .wait_word = wait_word, .wake_word = wake_word,
};
struct fake_device { struct pinstant_vk_sync_domain domain; };
static struct pinstant_vk_sync_domain *domain(struct vk_device *d) {
   return &((struct fake_device *)d)->domain;
}
static struct pinstant_vk_sync_type type;
static struct vk_sync *new_sync(struct fake_device *dev, unsigned value) {
   struct vk_sync *s = calloc(1, type.vk.size); assert(s);
   s->type = &type.vk;
   assert(type.vk.init((void *)dev, s, value) == VK_SUCCESS);
   return s;
}
static void finish_sync(struct vk_sync *s) { type.vk.finish(NULL, s); free(s); }
static VkResult poll_sync(struct vk_sync *s) {
   struct vk_sync_wait w = {.sync = s};
   return type.vk.wait_many(NULL, 1, &w, 0, 0);
}
static struct pinstant_vk_sync_payload *capture(struct vk_sync *s) {
   struct pinstant_vk_sync_payload *p;
   assert(pinstant_vk_sync_capture(s, &p) == VK_SUCCESS);
   return p;
}
struct waiter {
   struct vk_sync_wait waits[2];
   struct pinstant_vk_sync_payload *payload;
   unsigned count;
   enum vk_sync_wait_flags flags;
   uint64_t deadline;
   atomic_uint done;
   VkResult result;
};
static void *wait_thread(void *arg) {
   struct waiter *w = arg;
   w->result = w->payload ? pinstant_vk_sync_payload_wait(w->payload, w->deadline) :
      type.vk.wait_many(NULL, w->count, w->waits, w->flags, w->deadline);
   atomic_store(&w->done, 1);
   return NULL;
}
static pthread_t start(struct waiter *w) {
   unsigned before = atomic_load(&waits_entered);
   pthread_t thread; assert(!pthread_create(&thread, NULL, wait_thread, w));
   uint64_t end = clock_us() + 2000000;
   while (atomic_load(&waits_entered) == before) {
      assert(clock_us() < end); sched_yield();
   }
   assert(!atomic_load(&w->done));
   return thread;
}
static void join(pthread_t t, struct waiter *w, VkResult result) {
   assert(!pthread_join(t, NULL));
   assert(atomic_load(&w->done) && w->result == result);
}
int main(void) {
   struct fake_device dev = {0}, other = {0};
   assert(pinstant_vk_sync_domain_init(&dev.domain, NULL) == PIN_E_NOSYS);
   assert(!pinstant_vk_sync_domain_init(&dev.domain, &api));
   assert(!pinstant_vk_sync_domain_init(&other.domain, &api));
   assert(pinstant_vk_sync_domain_status(&dev.domain)==VK_SUCCESS);
   pinstant_vk_sync_type_init(&type, domain);
   assert(!(type.vk.features & (VK_SYNC_FEATURE_TIMELINE | VK_SYNC_FEATURE_WAIT_BEFORE_SIGNAL)));
   assert(type.vk.features & VK_SYNC_FEATURE_GPU_WAIT);
   assert(type.vk.features & VK_SYNC_FEATURE_WAIT_PENDING);
   assert(!type.vk.import_opaque_fd && !type.vk.export_sync_file);
   struct vk_sync *a = new_sync(&dev, 0), *b = new_sync(&dev, 1);
   assert(poll_sync(a) == VK_TIMEOUT && poll_sync(b) == VK_SUCCESS);
   assert(type.vk.signal(NULL, a, 1) == VK_ERROR_FEATURE_NOT_PRESENT);
   struct vk_sync_wait wa = {.sync = a};
   assert(type.vk.wait_many(NULL, 1, &wa, VK_SYNC_WAIT_PENDING, 0) == VK_TIMEOUT);
   assert(type.vk.wait_many(NULL, 0, NULL, 0, 0) == VK_SUCCESS);
   assert(pinstant_vk_sync_domain_finish(&dev.domain) == PIN_E_BUSY);

   /* Accepted signals are pending before GPU completion. A binary wait moves
    * the old payload immediately; the producer must not signal its replacement. */
   struct pinstant_vk_sync_payload **accepted = NULL;
   struct vk_sync_signal signal = {.sync=a};
   struct waiter pending_wait = {.waits={{.sync=a}},.count=1,
      .flags=VK_SYNC_WAIT_PENDING,.deadline=UINT64_MAX};
   pthread_t pending_thread=start(&pending_wait);
   assert(pinstant_vk_sync_submit_prepare(&dev.domain,1,&signal,&accepted)==VK_SUCCESS);
   join(pending_thread,&pending_wait,VK_SUCCESS);
   assert(poll_sync(a)==VK_TIMEOUT);
   assert(type.vk.move(NULL,b,a)==VK_SUCCESS);
   assert(type.vk.wait_many(NULL,1,&wa,VK_SYNC_WAIT_PENDING,0)==VK_TIMEOUT);
   struct pinstant_vk_sync_payload **replacement=NULL;
   assert(pinstant_vk_sync_submit_prepare(&dev.domain,1,&signal,&replacement)==VK_SUCCESS);
   assert(pinstant_vk_sync_payload_signal(accepted[0])==VK_SUCCESS);
   assert(poll_sync(b)==VK_SUCCESS && poll_sync(a)==VK_TIMEOUT);
   pinstant_vk_sync_submit_finish(1,accepted);
   assert(pinstant_vk_sync_payload_signal(replacement[0])==VK_SUCCESS);
   assert(poll_sync(a)==VK_SUCCESS);
   pinstant_vk_sync_submit_finish(1,replacement);

   /* Failed admission must neither publish pending state nor retain refs. */
   assert(type.vk.reset(NULL,a)==VK_SUCCESS);
   atomic_store(&fail_alloc,1);
   assert(pinstant_vk_sync_submit_prepare(&dev.domain,1,&signal,&accepted)==VK_ERROR_OUT_OF_HOST_MEMORY);
   assert(!accepted && type.vk.wait_many(NULL,1,&wa,VK_SYNC_WAIT_PENDING,0)==VK_TIMEOUT);
   struct vk_sync *foreign=new_sync(&other,0);
   struct vk_sync_signal bad_signals[]={{.sync=a},{.sync=foreign}};
   assert(pinstant_vk_sync_submit_prepare(&dev.domain,2,bad_signals,&accepted)==VK_ERROR_UNKNOWN);
   assert(!accepted && type.vk.wait_many(NULL,1,&wa,VK_SYNC_WAIT_PENDING,0)==VK_TIMEOUT);
   finish_sync(foreign);

   for(unsigned i=0;i<1000;i++) {
      assert(type.vk.reset(NULL,a)==VK_SUCCESS);
      assert(pinstant_vk_sync_submit_prepare(&dev.domain,1,&signal,&accepted)==VK_SUCCESS);
      assert(type.vk.move(NULL,b,a)==VK_SUCCESS);
      assert(poll_sync(b)==VK_TIMEOUT);
      assert(type.vk.signal(NULL,a,0)==VK_SUCCESS);
      assert(poll_sync(b)==VK_TIMEOUT);
      assert(pinstant_vk_sync_payload_signal(accepted[0])==VK_SUCCESS);
      assert(poll_sync(b)==VK_SUCCESS);
      pinstant_vk_sync_submit_finish(1,accepted);
   }
   assert(type.vk.reset(NULL,a)==VK_SUCCESS);

   /* A retained GPU completion token cannot accidentally signal a newer reset. */
   struct pinstant_vk_sync_payload *old = capture(a);
   struct waiter w = {.waits = {{.sync = a}}, .count = 1, .deadline = UINT64_MAX};
   pthread_t t = start(&w);
   assert(type.vk.reset(NULL, a) == VK_SUCCESS);
   assert(type.vk.signal(NULL, a, 0) == VK_SUCCESS);
   assert(!atomic_load(&w.done));
   assert(pinstant_vk_sync_payload_signal(old) == VK_SUCCESS);
   join(t, &w, VK_SUCCESS);
   pinstant_vk_sync_payload_release(old);
   assert(poll_sync(a) == VK_SUCCESS);

   /* Moving a binary payload preserves captured waits and resets the source. */
   old = capture(a);
   struct pinstant_vk_sync_payload *discarded = capture(b);
   assert(type.vk.reset(NULL, a) == VK_SUCCESS);
   pinstant_vk_sync_payload_release(old);
   old = capture(a);
   assert(type.vk.reset(NULL, b) == VK_SUCCESS);
   pinstant_vk_sync_payload_release(discarded);
   discarded = capture(b);
   assert(type.vk.move(NULL, b, a) == VK_SUCCESS);
   assert(type.vk.signal(NULL, a, 0) == VK_SUCCESS);
   assert(poll_sync(b) == VK_TIMEOUT);
   assert(pinstant_vk_sync_payload_signal(old) == VK_SUCCESS);
   assert(poll_sync(b) == VK_SUCCESS);
   assert(pinstant_vk_sync_payload_wait(discarded, 0) == VK_TIMEOUT);
   pinstant_vk_sync_payload_release(discarded);
   pinstant_vk_sync_payload_release(old);

   /* All/any, absolute deadlines and a permitted spurious wake. */
   assert(type.vk.reset(NULL, a) == VK_SUCCESS);
   struct vk_sync_wait pair[] = {{.sync = a}, {.sync = b}};
   assert(type.vk.wait_many(NULL, 2, pair, VK_SYNC_WAIT_ANY, 0) == VK_SUCCESS);
   assert(type.vk.wait_many(NULL, 2, pair, 0, 0) == VK_TIMEOUT);
   atomic_store(&spurious, 1);
   uint64_t before = clock_us();
   assert(type.vk.wait_many(NULL, 1, &wa, 0, before * 1000 + 2000000) == VK_TIMEOUT);
   assert(clock_us() >= before + 2000);
   w = (struct waiter){.waits = {{.sync = a}, {.sync = b}}, .count = 2, .deadline = UINT64_MAX};
   t = start(&w);
   assert(type.vk.signal(NULL, a, 0) == VK_SUCCESS);
   join(t, &w, VK_SUCCESS);

   /* Failed allocation/reset/move preserves both original payloads. */
   atomic_store(&fail_alloc, 1);
   assert(type.vk.reset(NULL, a) == VK_ERROR_OUT_OF_HOST_MEMORY);
   assert(poll_sync(a) == VK_SUCCESS);
   atomic_store(&fail_alloc, 1);
   assert(type.vk.move(NULL, b, a) == VK_ERROR_OUT_OF_HOST_MEMORY);
   assert(poll_sync(a) == VK_SUCCESS && poll_sync(b) == VK_SUCCESS);
   atomic_store(&fail_alloc, 1);
   assert(type.vk.wait_many(NULL, 1, &wa, 0, 0) == VK_ERROR_OUT_OF_HOST_MEMORY);

   /* Repeated payload movement/reuse while asynchronous waiters retain it. */
   for (unsigned i = 0; i < 1000; i++) {
      assert(type.vk.reset(NULL, a) == VK_SUCCESS);
      old = capture(a);
      w = (struct waiter){.payload = old, .deadline = UINT64_MAX};
      t = start(&w);
      assert(type.vk.move(NULL, b, a) == VK_SUCCESS);
      assert(type.vk.signal(NULL, a, 0) == VK_SUCCESS);
      assert(!atomic_load(&w.done));
      assert(pinstant_vk_sync_payload_signal(old) == VK_SUCCESS);
      join(t, &w, VK_SUCCESS);
      assert(poll_sync(b) == VK_SUCCESS);
      pinstant_vk_sync_payload_release(old);
   }

   /* Presentation atomically consumes several admitted binary generations,
    * retaining their payloads independently of reusable semaphore wrappers. */
   uint32_t baseline_payloads=dev.domain.payloads;
   struct vk_sync *pa=new_sync(&dev,0),*pb=new_sync(&dev,1);
   struct vk_sync *present_waits[]={pa,pb};
   struct pinstant_vk_sync_payload **present_payloads=NULL,**producer=NULL;
   assert(pinstant_vk_sync_present_prepare(&dev.domain,2,present_waits,&present_payloads)==VK_ERROR_UNKNOWN && !present_payloads);
   struct vk_sync_signal psignal={.sync=pa};
   assert(!pinstant_vk_sync_submit_prepare(&dev.domain,1,&psignal,&producer));
   unsigned before_allocations=atomic_load(&allocations);
   for(unsigned point=1;point<=4;point++) {
      atomic_store(&fail_alloc,point);
      assert(pinstant_vk_sync_present_prepare(&dev.domain,2,present_waits,&present_payloads)==VK_ERROR_OUT_OF_HOST_MEMORY && !present_payloads);
      assert(atomic_load(&allocations)==before_allocations && poll_sync(pb)==VK_SUCCESS && poll_sync(pa)==VK_TIMEOUT);
   }
   struct vk_sync *duplicate[]={pa,pa};
   assert(pinstant_vk_sync_present_prepare(&dev.domain,2,duplicate,&present_payloads)==VK_ERROR_UNKNOWN && !present_payloads);
   assert(!pinstant_vk_sync_present_prepare(&dev.domain,2,present_waits,&present_payloads));
   assert(poll_sync(pa)==VK_TIMEOUT && poll_sync(pb)==VK_TIMEOUT);
   assert(pinstant_vk_sync_payload_wait(present_payloads[0],0)==VK_TIMEOUT);
   assert(pinstant_vk_sync_payload_wait(present_payloads[1],0)==VK_SUCCESS);
   finish_sync(pa);finish_sync(pb); // captured generations outlive the wrappers
   assert(!pinstant_vk_sync_payload_signal(producer[0]));
   assert(!pinstant_vk_sync_payload_wait(present_payloads[0],0));
   pinstant_vk_sync_submit_finish(1,producer);pinstant_vk_sync_submit_finish(2,present_payloads);
   assert(dev.domain.payloads==baseline_payloads);

   /* Destroying the wrapper cannot free a retained in-flight payload. */
   assert(type.vk.reset(NULL, a) == VK_SUCCESS);
   old = capture(a);
   w = (struct waiter){.payload = old, .deadline = UINT64_MAX};
   t = start(&w);
   finish_sync(a);
   assert(pinstant_vk_sync_payload_signal(old) == VK_SUCCESS);
   join(t, &w, VK_SUCCESS);
   pinstant_vk_sync_payload_release(old);

   /* Device loss wakes blocked waits and stays latched; domains are isolated. */
   assert(type.vk.reset(NULL, b) == VK_SUCCESS);
   struct vk_sync *c = new_sync(&other, 1);
   old = capture(b);
   w = (struct waiter){.payload = old, .deadline = UINT64_MAX};
   t = start(&w);
   pinstant_vk_sync_domain_lost(&dev.domain);
   assert(pinstant_vk_sync_domain_status(&dev.domain)==VK_ERROR_DEVICE_LOST);
   join(t, &w, VK_ERROR_DEVICE_LOST);
   assert(pinstant_vk_sync_payload_signal(old) == VK_ERROR_DEVICE_LOST);
   assert(poll_sync(b) == VK_ERROR_DEVICE_LOST);
   assert(type.vk.reset(NULL, b) == VK_ERROR_DEVICE_LOST);
   assert(poll_sync(c) == VK_SUCCESS);
   finish_sync(b);
   assert(pinstant_vk_sync_domain_finish(&dev.domain) == PIN_E_BUSY);
   pinstant_vk_sync_payload_release(old);
   finish_sync(c);
   assert(!pinstant_vk_sync_domain_finish(&dev.domain));
   assert(!pinstant_vk_sync_domain_finish(&other.domain));
   assert(!atomic_load(&allocations));
   puts("Native Mesa vk_sync PASS: 1000 asynchronous moves + 1000 admitted binary reuses; pending/completion separation, deadlines, OOM, device loss and zero leaks");
}
