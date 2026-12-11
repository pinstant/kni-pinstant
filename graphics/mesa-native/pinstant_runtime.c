/* SPDX-License-Identifier: MIT
 * AArch64 Linux-header ABI adapters for Mesa objects, backed by Pinstant.
 * This file is compiled with the same public pthread/time layouts as Mesa,
 * then linked statically to the SDK. No Linux library is linked or invoked.
 */
#define _GNU_SOURCE
#include "pinstant_runtime.h"
#include <pinstant/pin_thread_sync.h>
#include <pthread.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <linux/futex.h>
#include <sys/auxv.h>
#define VK_NO_PROTOTYPES
#include <pinstant/pin_vulkan.h>

static const struct pin_threads_api *threads;
static const struct pin_abi *os;
const struct pin_threads_api *pinstant_runtime_threads(void) { return threads; }
extern void pinstant_compat_init(void);
struct native_thread { void *(*entry)(void *); void *arg,*result,*stack; uint64_t handle; };
static struct native_thread main_thread;
static long heap_pages;
extern int libc_thread_checkpoint_install(void (*)(void));
static uint64_t checkpoint_at[PIN_THREAD_MAX_WORKERS+1];
static unsigned checkpoint_busy[PIN_THREAD_MAX_WORKERS+1];
static void compiler_checkpoint(void) {
   unsigned c=threads->context_index();
   if(!c || c>PIN_THREAD_MAX_WORKERS || checkpoint_busy[c])return;
   uint64_t now=threads->clock_us();if(now-checkpoint_at[c]<2000)return;
   checkpoint_at[c]=now;checkpoint_busy[c]=1;
   int saved=errno;threads->yield();errno=saved;checkpoint_busy[c]=0;
}
extern void (*libc_console_hook)(const char *);
static int64_t log_main(void *arg) {
   int saved=errno;
   const char *text=arg;os->sys_log(PIN_LOG_INFO,text,strlen(text));
   errno=saved;return 0;
}
static void console(const char *text) {
   if (!threads->current()) { log_main((void *)text);return; }
   int64_t ignored;threads->main_call(log_main,(void *)text,&ignored);
}
struct native_mutex { struct pin_thread_mutex lock; unsigned kind; uint64_t owner; unsigned depth; };
struct native_cond { struct pin_thread_cond cond; clockid_t clock; };
_Static_assert(sizeof(struct native_mutex)<=sizeof(pthread_mutex_t),"pthread mutex storage");
_Static_assert(sizeof(struct native_cond)<=sizeof(pthread_cond_t),"pthread condition storage");
_Static_assert(sizeof(pthread_t)>=sizeof(void *),"pthread identity storage");

static int error_number(int r) {
   return r==PIN_E_TIMEDOUT ? ETIMEDOUT : r==PIN_E_NOMEM ? ENOMEM :
          r==PIN_E_BUSY ? EBUSY : r==PIN_E_ACCES ? EPERM : r ? EINVAL : 0;
}
static uint64_t identity(void) { return threads->current()+1; }
int pinstant_runtime_init(const struct pin_abi *api,const struct pin_threads_api *t) {
   if (!api || !pin_thread_sync_available(t) || !t->create || !t->join || !t->tls_get ||
       !t->tls_set || !t->current || !t->context_index || !t->yield || t->abi_minor<3 ||
       t->size<offsetof(struct pin_threads_api,main_call)+sizeof(t->main_call) || !t->main_call) return PIN_E_NOSYS;
   if (threads) return threads==t && os==api ? 0 : PIN_E_BUSY;
   if (t->current()) return PIN_E_ACCES;
   int r=t->tls_set(&main_thread); if (r) return r;
   os=api; threads=t;
   struct pin_mem_region heap;
   if (!api->mem_region(PIN_MEM_HEAP,&heap)) heap_pages=(long)(heap.size/4096);
   pinstant_compat_init();
   libc_console_hook=console;
   if(libc_thread_checkpoint_install(compiler_checkpoint))return PIN_E_BUSY;
   return 0;
}
int pthread_mutexattr_init(pthread_mutexattr_t *a) { memset(a,0,sizeof(*a));return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { (void)a;return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *a,int kind) {
   if (kind!=PTHREAD_MUTEX_NORMAL && kind!=PTHREAD_MUTEX_RECURSIVE) return ENOTSUP;
   memcpy(a,&kind,sizeof(kind));return 0;
}
int pthread_mutex_init(pthread_mutex_t *m,const pthread_mutexattr_t *a) {
   memset(m,0,sizeof(*m));
   if (a) memcpy(&((struct native_mutex *)(void *)m)->kind,a,sizeof(int));
   return 0;
}
int pthread_mutex_destroy(pthread_mutex_t *m) {
   struct native_mutex *n=(void *)m;
   return __atomic_load_n(&n->lock.state,__ATOMIC_ACQUIRE) ? EBUSY : 0;
}
int pthread_mutex_lock(pthread_mutex_t *m) {
   if (!threads) return ENOSYS;
   struct native_mutex *n=(void *)m;
   uint64_t me=identity();
   if (n->kind==PTHREAD_MUTEX_RECURSIVE && __atomic_load_n(&n->owner,__ATOMIC_ACQUIRE)==me) {
      if (n->depth==UINT32_MAX) return EAGAIN;
      n->depth++;return 0;
   }
   int r=pin_thread_mutex_lock(threads,&n->lock,UINT64_MAX);
   if (!r) { n->depth=1;__atomic_store_n(&n->owner,me,__ATOMIC_RELEASE); }
   return error_number(r);
}
int pthread_mutex_unlock(pthread_mutex_t *m) {
   if (!threads) return ENOSYS;
   struct native_mutex *n=(void *)m;
   if (__atomic_load_n(&n->owner,__ATOMIC_ACQUIRE)!=identity()) return EPERM;
   if (--n->depth) return 0;
   __atomic_store_n(&n->owner,0,__ATOMIC_RELEASE);
   return error_number(pin_thread_mutex_unlock(threads,&n->lock));
}
int pthread_condattr_init(pthread_condattr_t *a) { memset(a,0,sizeof(*a));return 0; }
int pthread_condattr_destroy(pthread_condattr_t *a) { (void)a;return 0; }
int pthread_condattr_setclock(pthread_condattr_t *a,clockid_t clock) {
   if (clock!=CLOCK_MONOTONIC && clock!=CLOCK_REALTIME) return EINVAL;
   memcpy(a,&clock,sizeof(clock));return 0;
}
int pthread_cond_init(pthread_cond_t *c,const pthread_condattr_t *a) {
   memset(c,0,sizeof(*c));
   if (a) memcpy(&((struct native_cond *)(void *)c)->clock,a,sizeof(clockid_t));
   return 0;
}
int pthread_cond_destroy(pthread_cond_t *c) { (void)c;return 0; } // caller retires waiters first
int pthread_cond_signal(pthread_cond_t *c) {
   return threads ? error_number(pin_thread_cond_signal(threads,&((struct native_cond *)(void *)c)->cond,1)) : ENOSYS;
}
int pthread_cond_broadcast(pthread_cond_t *c) {
   return threads ? error_number(pin_thread_cond_signal(threads,&((struct native_cond *)(void *)c)->cond,UINT32_MAX)) : ENOSYS;
}
struct utc_request { int64_t us; };
static int64_t utc_on_main(void *arg) {
   int saved=errno;
   int64_t r=os->time_utc(&((struct utc_request *)arg)->us);
   errno=saved;return r;
}
int clock_gettime(clockid_t clock,struct timespec *out) {
   if (!threads) { errno=ENOSYS;return -1; }
   uint64_t us;
   if (clock==CLOCK_MONOTONIC || clock==CLOCK_MONOTONIC_RAW) us=threads->clock_us();
   else if (clock==CLOCK_REALTIME && PIN_ABI_HAS(os,time_utc) && os->time_utc) {
      struct utc_request utc;
      int64_t result;
      if (threads->current()) {
         if (threads->size<offsetof(struct pin_threads_api,main_call)+sizeof(threads->main_call) ||
             !threads->main_call || threads->main_call(utc_on_main,&utc,&result)) { errno=ENOSYS;return -1; }
      } else result=utc_on_main(&utc);
      if (result<0 || utc.us<0) { errno=ENOSYS;return -1; }
      us=(uint64_t)utc.us;
   } else { errno=EINVAL;return -1; }
   out->tv_sec=us/1000000;out->tv_nsec=(us%1000000)*1000;return 0;
}
int clock_getres(clockid_t clock,struct timespec *out) {
   if (clock!=CLOCK_MONOTONIC && clock!=CLOCK_MONOTONIC_RAW && clock!=CLOCK_REALTIME) { errno=EINVAL;return -1; }
   if (out) *out=(struct timespec){0,1000};
   return 0;
}
static int cond_wait(pthread_cond_t *c,pthread_mutex_t *m,uint64_t us) {
   if (!threads) return ENOSYS;
   struct native_mutex *n=(void *)m;
   if (__atomic_load_n(&n->owner,__ATOMIC_ACQUIRE)!=identity() || n->depth!=1) return EPERM;
   n->depth=0;__atomic_store_n(&n->owner,0,__ATOMIC_RELEASE);
   int r=pin_thread_cond_wait(threads,&((struct native_cond *)(void *)c)->cond,&n->lock,us);
   n->depth=1;__atomic_store_n(&n->owner,identity(),__ATOMIC_RELEASE);
   return error_number(r);
}
int pthread_cond_wait(pthread_cond_t *c,pthread_mutex_t *m) { return cond_wait(c,m,UINT64_MAX); }
int pthread_cond_timedwait(pthread_cond_t *c,pthread_mutex_t *m,const struct timespec *deadline) {
   if (deadline->tv_nsec<0 || deadline->tv_nsec>=1000000000) return EINVAL;
   struct timespec now;
   if (clock_gettime(((struct native_cond *)(void *)c)->clock,&now)) return errno;
   if (deadline->tv_sec<now.tv_sec || (deadline->tv_sec==now.tv_sec && deadline->tv_nsec<=now.tv_nsec)) return ETIMEDOUT;
   uint64_t sec=(uint64_t)(deadline->tv_sec-now.tv_sec);
   int64_t ns=deadline->tv_nsec-now.tv_nsec;
   if (ns<0) { sec--;ns+=1000000000; }
   uint64_t tail=(uint64_t)ns/1000+((uint64_t)ns%1000!=0);
   uint64_t us=sec>(UINT64_MAX-tail)/1000000 ? UINT64_MAX : sec*1000000+tail;
   return cond_wait(c,m,us);
}
int pthread_once(pthread_once_t *once,void (*init)(void)) {
   if (!threads) return ENOSYS;
   uint32_t *state=(void *)once;
   uint32_t value=0;
   if (__atomic_compare_exchange_n(state,&value,1,0,__ATOMIC_ACQUIRE,__ATOMIC_ACQUIRE)) {
      init();__atomic_store_n(state,2,__ATOMIC_RELEASE);threads->wake_word(state,UINT32_MAX);return 0;
   }
   while (__atomic_load_n(state,__ATOMIC_ACQUIRE)!=2) {
      int r=threads->wait_word(state,1,UINT64_MAX);
      if (r && r!=PIN_E_AGAIN) return error_number(r);
   }
   return 0;
}
static int thread_entry(void *arg) {
   struct native_thread *t=arg;
   t->result=t->entry(t->arg);return 0;
}
int pthread_create(pthread_t *id,const pthread_attr_t *attr,void *(*entry)(void *),void *arg) {
   if (!threads) return ENOSYS;
   if (attr) return ENOTSUP;
   struct native_thread *t=calloc(1,sizeof(*t));if (!t) return ENOMEM;
   t->stack=malloc(1048576);if (!t->stack) { free(t);return ENOMEM; }
   t->entry=entry;t->arg=arg;
   struct pin_thread_desc d={sizeof(d),0,thread_entry,t,t->stack,1048576,t};
   int r=threads->create(&d,&t->handle);
   if (r) { free(t->stack);free(t);return error_number(r); }
   *id=(pthread_t)(uintptr_t)t;return 0;
}
int pthread_join(pthread_t id,void **result) {
   if (!threads) return ENOSYS;
   struct native_thread *t=(void *)(uintptr_t)id;
   if (t==&main_thread || pthread_self()==id) return EDEADLK;
   int r=threads->join(t->handle,NULL,UINT64_MAX);if (r) return error_number(r);
   if (result) *result=t->result;
   free(t->stack);free(t);return 0;
}
struct setup_work {struct pin_vk_setup context;int (*work)(const struct pin_vk_setup *,void *);void *arg;int result;};
static void *setup_entry(void *arg) {
   struct setup_work *w=arg;w->result=w->work(&w->context,w->arg);return NULL;
}
int pinstant_runtime_setup(const struct pin_loading_api *jobs,const struct pin_loading_desc *desc,
                          int (*work)(const struct pin_vk_setup *,void *),void *arg) {
   if(!threads || threads->current())return PIN_E_ACCES;
   struct setup_work w={.context={.jobs=jobs,.threads=threads},.work=work,.arg=arg,.result=PIN_LOADING_CANCELLED};
   int r=jobs->begin(desc,&w.context.handle);if(r)return r;
   pthread_t id;int created=pthread_create(&id,NULL,setup_entry,&w);
   if(created){jobs->finish(w.context.handle,PIN_E_NOMEM);return created==ENOMEM?PIN_E_NOMEM:PIN_E_BUSY;}
   struct native_thread *t=(void *)(uintptr_t)id;
   r=jobs->attach(w.context.handle,t->handle);
   if(pthread_join(id,NULL)) {fprintf(stderr,"Vulkan setup worker failed to retire\n");abort();}
   struct pin_loading_status status={.size=sizeof(status)};
   if(!r)r=jobs->status(w.context.handle,&status);
   if(r)w.result=r;
   r=jobs->finish(w.context.handle,w.result);
   fprintf(stderr,"VULKAN_SETUP joined result %d finish %d\n",w.result,r);
   threads->yield(); // remove the system card before returning to rendering
   return r?r:w.result;
}
pthread_t pthread_self(void) {
   return (pthread_t)(uintptr_t)(threads ? threads->tls_get() : &main_thread);
}
int sched_yield(void) {
   if (!threads) { errno=ENOSYS;return -1; }
   int r=threads->yield();if (r) { errno=error_number(r);return -1; }return 0;
}
static int affinity(size_t n,cpu_set_t *set) {
   if (n<sizeof(uint64_t)) return EINVAL;
   memset(set,0,n);*(uint64_t *)(void *)set=7;return 0;
}
int pthread_getaffinity_np(pthread_t t,size_t n,cpu_set_t *set) { (void)t;return affinity(n,set); }
int pthread_setaffinity_np(pthread_t t,size_t n,const cpu_set_t *set) { (void)t;(void)n;(void)set;return ENOTSUP; }
int sched_getaffinity(pid_t pid,size_t n,cpu_set_t *set) {
   if (pid && pid!=1) { errno=ESRCH;return -1; }
   int r=affinity(n,set);if (r) { errno=r;return -1; }return 0;
}
int __sched_cpucount(size_t size,const cpu_set_t *set) {
   unsigned count=0;const unsigned char *p=(const void *)set;
   for (size_t i=0;i<size;i++) count+=__builtin_popcount(p[i]);
   return (int)count;
}
pid_t getpid(void) { return 1; }
uid_t getuid(void) { return 0; }
uid_t geteuid(void) { return 0; }
gid_t getgid(void) { return 0; }
gid_t getegid(void) { return 0; }
long sysconf(int name) {
   if (name==_SC_NPROCESSORS_ONLN || name==_SC_NPROCESSORS_CONF) return 3;
   if (name==_SC_PAGESIZE) return 4096;
   if (name==_SC_CLK_TCK) return 100;
   if (name==_SC_PHYS_PAGES || name==_SC_AVPHYS_PAGES) {
      if (heap_pages) return heap_pages;
   }
   errno=EINVAL;return -1;
}
unsigned long __getauxval(unsigned long type) {
   if (type==AT_HWCAP) return 3; // ARM64 FP and ASIMD; no unsupported LSE promise
   if (type==AT_PAGESZ) return 4096;
   errno=ENOENT;return 0;
}
int usleep(useconds_t us) {
   if (!threads) { errno=ENOSYS;return -1; }
   volatile uint32_t word=0;
   int r=threads->wait_word(&word,0,us);
   if (!r || r==PIN_E_TIMEDOUT) return 0;
   errno=error_number(r);return -1;
}
long syscall(long number,...) {
   if (number!=SYS_futex || !threads) { errno=ENOSYS;return -1; }
   va_list ap;va_start(ap,number);
   volatile uint32_t *p=va_arg(ap,volatile uint32_t *);
   int op=va_arg(ap,int),value=va_arg(ap,int);
   va_end(ap);
   if ((op&FUTEX_CMD_MASK)==FUTEX_WAKE) {
      int r=threads->wake_word(p,(uint32_t)value);
      if (r<0) { errno=error_number(r);return -1; }return r;
   }
   if ((op&FUTEX_CMD_MASK)==FUTEX_WAIT) {
      va_start(ap,number);(void)va_arg(ap,void *);(void)va_arg(ap,int);(void)va_arg(ap,int);
      const struct timespec *timeout=va_arg(ap,const struct timespec *);va_end(ap);
      uint64_t us=UINT64_MAX;
      if (timeout) {
         if (timeout->tv_sec<0 || timeout->tv_nsec<0 || timeout->tv_nsec>=1000000000) { errno=EINVAL;return -1; }
         uint64_t tail=(uint64_t)timeout->tv_nsec/1000+((uint64_t)timeout->tv_nsec%1000!=0);
         us=(uint64_t)timeout->tv_sec>(UINT64_MAX-tail)/1000000 ? UINT64_MAX : (uint64_t)timeout->tv_sec*1000000+tail;
      }
      int r=threads->wait_word(p,(uint32_t)value,us);
      if (!r) return 0;
      errno=r==PIN_E_AGAIN ? EAGAIN : error_number(r);return -1;
   }
   errno=ENOSYS;return -1;
}
