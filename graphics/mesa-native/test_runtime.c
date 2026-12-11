/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <pinstant/pin_thread_sync.h>
#include <pthread.h>
#include <assert.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/futex.h>
#define VK_NO_PROTOTYPES
#include <pinstant/pin_vulkan.h>

int pin_pinstant_runtime_init(const struct pin_abi *,const struct pin_threads_api *);
int pin_pinstant_runtime_setup(const struct pin_loading_api *,const struct pin_loading_desc *,int (*)(const struct pin_vk_setup *,void *),void *);
int pin_pthread_mutex_lock(pthread_mutex_t *),pin_pthread_mutex_unlock(pthread_mutex_t *);
int pin_pthread_mutex_init(pthread_mutex_t *,const pthread_mutexattr_t *),pin_pthread_mutex_destroy(pthread_mutex_t *);
int pin_pthread_mutexattr_init(pthread_mutexattr_t *),pin_pthread_mutexattr_settype(pthread_mutexattr_t *,int);
int pin_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *),pin_pthread_join(pthread_t,void **);
int pin_pthread_cond_init(pthread_cond_t *,const pthread_condattr_t *),pin_pthread_cond_wait(pthread_cond_t *,pthread_mutex_t *);
int pin_pthread_cond_broadcast(pthread_cond_t *),pin_pthread_cond_timedwait(pthread_cond_t *,pthread_mutex_t *,const struct timespec *);
int pin_pthread_condattr_init(pthread_condattr_t *),pin_pthread_condattr_setclock(pthread_condattr_t *,clockid_t);
int pin_pthread_once(pthread_once_t *,void (*)(void));
int pin_clock_gettime(clockid_t,struct timespec *),pin_sched_yield(void);
long pin_sysconf(int);
static _Thread_local unsigned context;
static _Thread_local void *tls;
static struct record { pthread_t thread;struct pin_thread_desc d;unsigned slot; } records[16];
static unsigned launched,compat_init_calls;
static unsigned joined[16];
static void (*allocation_checkpoint)(void);
int libc_thread_checkpoint_install(void (*p)(void)){allocation_checkpoint=p;return 0;}
void (*libc_console_hook)(const char *);
void pinstant_compat_init(void) { compat_init_calls++; }
static uint64_t current(void) { return context; }
static uint32_t context_index(void) {return context;}
static uint64_t clock_us(void) {
   struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
static int wait_word(volatile uint32_t *p,uint32_t value,uint64_t us) {
   struct timespec t={us/1000000,(us%1000000)*1000};
   int r=syscall(SYS_futex,p,FUTEX_WAIT_PRIVATE,value,us==UINT64_MAX ? NULL : &t,NULL,0);
   return !r || errno==EINTR ? 0 : errno==EAGAIN ? PIN_E_AGAIN : errno==ETIMEDOUT ? PIN_E_TIMEDOUT : PIN_E_IO;
}
static int wake_word(volatile uint32_t *p,uint32_t n) {
   return syscall(SYS_futex,p,FUTEX_WAKE_PRIVATE,n>INT32_MAX ? INT32_MAX : n,NULL,NULL,0);
}
static int tls_set(void *p) { tls=p;return 0; }
static void *tls_get(void) { return tls; }
static int yield(void) { return sched_yield(); }
static void *entry(void *arg) {
   struct record *r=arg;context=r->slot;tls=r->d.tls;
   assert(!r->d.entry(r->d.arg));return NULL;
}
static int create(const struct pin_thread_desc *d,uint64_t *handle) {
   assert(!context && launched<16 && d->stack && d->stack_size==1048576);
   struct record *r=&records[launched];r->slot=++launched;r->d=*d;
   int error=pthread_create(&r->thread,NULL,entry,r);assert(!error);*handle=r->slot;return 0;
}
static int join(uint64_t handle,int *result,uint64_t timeout) {
   assert(!context && timeout==UINT64_MAX && handle && handle<=launched);
   assert(!pthread_join(records[handle-1].thread,NULL));joined[handle-1]=1;if(result)*result=0;return 0;
}
static int region(uint32_t kind,struct pin_mem_region *out) {
   assert(!context && kind==PIN_MEM_HEAP);*out=(struct pin_mem_region){.size=128*1024*1024};return 0;
}
static int utc(int64_t *out) { assert(!context);*out=INT64_C(1700000000123456);return 0; }
static int main_call(int64_t (*fn)(void *),void *arg,int64_t *out) {
   unsigned saved=context;context=0;*out=fn(arg);context=saved;return 0;
}
static const struct pin_threads_api api={.abi_major=PIN_THREADS_ABI,.abi_minor=3,.size=sizeof(api),
   .current=current,.context_index=context_index,.clock_us=clock_us,.wait_word=wait_word,.wake_word=wake_word,
   .create=create,.join=join,.tls_get=tls_get,.tls_set=tls_set,.yield=yield,.main_call=main_call};
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond;
static pthread_once_t once=PTHREAD_ONCE_INIT;
static unsigned ready,gate,count;
static atomic_uint once_count;
static void init_once(void) { atomic_fetch_add(&once_count,1); }
static void *worker(void *arg) {
   int saved=errno;usleep(3000);allocation_checkpoint();assert(errno==saved);
   assert(pin_sysconf(_SC_PHYS_PAGES)==128*1024*1024/4096);
   struct timespec t;assert(!pin_clock_gettime(CLOCK_REALTIME,&t) && t.tv_sec==1700000000 && t.tv_nsec==123456000);
   assert(!pin_pthread_once(&once,init_once));
   assert(!pin_pthread_mutex_lock(&mutex));ready++;
   while(!gate) assert(!pin_pthread_cond_wait(&cond,&mutex));
   assert(!pin_pthread_mutex_unlock(&mutex));
   for(unsigned i=0;i<3000;i++) {
      assert(!pin_pthread_mutex_lock(&mutex));count++;
      assert(!pin_pthread_mutex_unlock(&mutex));
      if(!(i%128)) assert(!pin_sched_yield());
   }
   return (void *)((uintptr_t)arg*7);
}
static struct pin_loading_status job_status;
static uint64_t job_worker_handle;
static int job_begin(const struct pin_loading_desc *d,uint64_t *h){assert(!context&&d->size==sizeof(*d));*h=77;job_worker_handle=0;job_status=(struct pin_loading_status){.size=sizeof(job_status),.state=PIN_LOADING_RUNNING};return 0;}
static int job_attach(uint64_t h,uint64_t worker){assert(!context&&h==77&&worker);job_worker_handle=worker;return 0;}
static int job_update(uint64_t h,const struct pin_loading_update *u){assert(context&&h==77);job_status.progress=u->progress;return 0;}
static int job_get(uint64_t h,struct pin_loading_status *s){assert(h==77);*s=job_status;return 0;}
static int job_finish(uint64_t h,int result){assert(!context&&h==77&&job_worker_handle&&joined[job_worker_handle-1]);job_status.result=result;return 0;}
static const struct pin_loading_api jobs={.begin=job_begin,.attach=job_attach,.update=job_update,.status=job_get,.finish=job_finish};
static int setup_callback(const struct pin_vk_setup *s,void *arg){
 assert(context && tls && s->threads==&api && s->jobs==&jobs);
 struct pin_loading_update u={.size=sizeof(u),.progress=500};assert(!s->jobs->update(s->handle,&u));
 if((uintptr_t)arg==1){job_status.cancel_requested=1;return PIN_LOADING_CANCELLED;}
 return (uintptr_t)arg==2?PIN_E_IO:0;
}
int main(void) {
   struct pin_abi os={.abi_major=1,.size=sizeof(os),.mem_region=region,.time_utc=utc};
   assert(!pin_pinstant_runtime_init(&os,&api) && compat_init_calls==1);
   assert(!pin_pinstant_runtime_init(&os,&api) && compat_init_calls==1);
   pthread_condattr_t attr;assert(!pin_pthread_condattr_init(&attr));
   assert(!pin_pthread_condattr_setclock(&attr,CLOCK_MONOTONIC));
   assert(!pin_pthread_cond_init(&cond,&attr));
   pthread_t ids[8];
   for(unsigned i=0;i<8;i++) assert(!pin_pthread_create(&ids[i],NULL,worker,(void *)(uintptr_t)(i+1)));
   uint64_t end=clock_us()+2000000;
   for(;;) {
      assert(clock_us()<end);assert(!pin_pthread_mutex_lock(&mutex));
      if(ready==8) break;
      assert(!pin_pthread_mutex_unlock(&mutex));sched_yield();
   }
   gate=1;assert(!pin_pthread_cond_broadcast(&cond));assert(!pin_pthread_mutex_unlock(&mutex));
   for(unsigned i=0;i<8;i++) {
      void *result;assert(!pin_pthread_join(ids[i],&result));assert(result==(void *)(uintptr_t)((i+1)*7));
   }
   assert(count==24000 && atomic_load(&once_count)==1);
   assert(!pin_pthread_mutex_lock(&mutex));
   uint64_t before=clock_us();struct timespec deadline={before/1000000,((before%1000000)+2000)*1000};
   if(deadline.tv_nsec>=1000000000) { deadline.tv_sec++;deadline.tv_nsec-=1000000000; }
   assert(pin_pthread_cond_timedwait(&cond,&mutex,&deadline)==ETIMEDOUT);
   assert(clock_us()>=before+2000);assert(!pin_pthread_mutex_unlock(&mutex));
   pthread_mutexattr_t ma;assert(!pin_pthread_mutexattr_init(&ma));assert(!pin_pthread_mutexattr_settype(&ma,PTHREAD_MUTEX_RECURSIVE));
   pthread_mutex_t recursive;assert(!pin_pthread_mutex_init(&recursive,&ma));
   assert(!pin_pthread_mutex_lock(&recursive) && !pin_pthread_mutex_lock(&recursive));
   assert(pin_pthread_mutex_destroy(&recursive)==EBUSY);
   assert(!pin_pthread_mutex_unlock(&recursive) && !pin_pthread_mutex_unlock(&recursive));
   assert(!pin_pthread_mutex_destroy(&recursive) && !pin_pthread_mutex_destroy(&mutex));
   struct pin_loading_desc desc={.size=sizeof(desc),.flags=PIN_LOADING_CANCELABLE};
   assert(pin_pinstant_runtime_setup(&jobs,&desc,setup_callback,NULL)==0 && job_status.progress==500);
   assert(pin_pinstant_runtime_setup(&jobs,&desc,setup_callback,(void *)1)==PIN_LOADING_CANCELLED);
   assert(pin_pinstant_runtime_setup(&jobs,&desc,setup_callback,(void *)2)==PIN_E_IO);
   puts("Setup worker PASS: native TLS, progress, joined retirement, cancellation and failure propagation");
   puts("Mesa native pthread PAL PASS: 8 real threads, 24000 increments, conditions, once, joins, recursive locks and monotonic timeout");
}
