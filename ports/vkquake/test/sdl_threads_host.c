/* SPDX-License-Identifier: GPL-2.0-or-later. PTH contract backed by host futexes. */
#define _GNU_SOURCE
#include "vq_native_sdl.h"
#include "vq_main_call.h"
#include "vq_native_tls.h"
#include <pinstant/pin_abi.h>
#include <assert.h>
#include <pthread.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
static _Thread_local unsigned context;
static _Thread_local uint64_t generation;
static _Thread_local void *os_identity;
static unsigned create_count,join_count;
struct host_worker {pthread_t thread;struct pin_thread_desc d;uint64_t handle;unsigned index;int used;};
static struct host_worker host_workers[8];
static uint64_t clock_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
static uint32_t context_index(void){return context;}
static uint64_t current(void){return generation;}
static void *tls_get(void){return os_identity;}
static int yield(void){sched_yield();return 0;}
static int wait_word(volatile uint32_t *p,uint32_t expected,uint64_t timeout){
 struct timespec t={timeout/1000000,(timeout%1000000)*1000};
 int r=syscall(SYS_futex,p,FUTEX_WAIT_PRIVATE,expected,timeout==UINT64_MAX?NULL:&t,NULL,0);
 if(!r)return 0;if(errno==ETIMEDOUT)return PIN_E_TIMEDOUT;if(errno==EAGAIN || errno==EINTR)return PIN_E_AGAIN;abort();
}
static int wake_word(volatile uint32_t *p,uint32_t count){return syscall(SYS_futex,p,FUTEX_WAKE_PRIVATE,count>INT_MAX?INT_MAX:count,NULL,NULL,0);}
static int main_call(int64_t (*fn)(void *),void *arg,int64_t *out){(void)fn;(void)arg;(void)out;abort();}
static void *run(void *arg){struct host_worker *w=arg;context=w->index;generation=w->handle;os_identity=w->d.tls;assert(os_identity==w->d.arg);return (void *)(intptr_t)w->d.entry(w->d.arg);}
static int create(const struct pin_thread_desc *d,uint64_t *handle){
 assert(!context && d->stack && !((uintptr_t)d->stack%16) && d->stack_size>=2*1024*1024 && d->tls);
 for(unsigned j=0;j<8;j++)if(host_workers[j].used)assert(host_workers[j].d.tls!=d->tls);
 unsigned i=0;while(i<8 && host_workers[i].used)i++;assert(i<8);
 struct host_worker *w=&host_workers[i];w->used=1;w->d=*d;w->index=i+1;w->handle=100+(++create_count);
 *handle=w->handle;return pthread_create(&w->thread,NULL,run,w)?PIN_E_IO:0;
}
static int join(uint64_t handle,int *result,uint64_t timeout){
 (void)timeout;assert(!context);for(unsigned i=0;i<8;i++)if(host_workers[i].used && host_workers[i].handle==handle){
  void *value;assert(!pthread_join(host_workers[i].thread,&value));host_workers[i].used=0;join_count++;if(result)*result=(intptr_t)value;return 0;
 }
 return PIN_E_INVAL;
}
int vq_sdl_error(const char *s){(void)s;return -1;}
void vq_check_fatal(void){}
int vq_tls_values(unsigned,int);
static SDL_mutex *mutex;
static SDL_cond *condition;
static SDL_sem *done;
static unsigned ready,counter;
static int worker(void *arg){unsigned id=(uintptr_t)arg;assert(SDL_UnlockMutex(mutex)==-1);
 assert(tls_get());
 assert(!vq_tls_values(id,1));assert(!SDL_LockMutex(mutex));while(!ready)assert(!SDL_CondWait(condition,mutex));assert(!SDL_UnlockMutex(mutex));
 for(unsigned i=0;i<20000;i++){assert(!SDL_LockMutex(mutex));counter++;assert(!SDL_UnlockMutex(mutex));assert(!vq_tls_values(id,0));}
 assert(!SDL_SemPost(done));return 10+id;
}
static int finite(void *arg){assert(tls_get());assert(!vq_tls_values((uintptr_t)arg,1));assert(!vq_tls_release_current());return 31;}
int main(void){
 struct pin_threads_api api={.abi_major=PIN_THREADS_ABI,.abi_minor=3,.size=sizeof(api),.create=create,.join=join,.tls_get=tls_get,.context_index=context_index,.current=current,.clock_us=clock_us,.yield=yield,.wait_word=wait_word,.wake_word=wake_word,.main_call=main_call};
 assert(!vq_main_init(&api));assert(!vq_tls_init(&api));
 mutex=SDL_CreateMutex();condition=SDL_CreateCond();done=SDL_CreateSemaphore(0);assert(mutex && condition && done);
 assert(!SDL_LockMutex(mutex));assert(!SDL_LockMutex(mutex));assert(SDL_CondWaitTimeout(condition,mutex,0)==-1);assert(!SDL_UnlockMutex(mutex));
 assert(SDL_CondWaitTimeout(condition,mutex,5)==SDL_MUTEX_TIMEDOUT);assert(!SDL_UnlockMutex(mutex));
 SDL_Thread *a=SDL_CreateThread(worker,"worker",(void *)1),*b=SDL_CreateThread(worker,"worker",(void *)2);assert(a && b);
 assert(create_count==0 && SDL_SemTryWait(done)==SDL_MUTEX_TIMEDOUT);assert(!vq_start_workers());
 assert(!SDL_LockMutex(mutex));ready=1;assert(!SDL_CondBroadcast(condition));assert(!SDL_UnlockMutex(mutex));
 assert(!SDL_SemWait(done));assert(!SDL_SemWait(done));int ra,rb;SDL_WaitThread(a,&ra);SDL_WaitThread(b,&rb);assert(ra==11 && rb==12 && counter==40000);
 SDL_Thread *c=SDL_CreateThread(finite,"detached",(void *)9);assert(c);SDL_DetachThread(c);assert(!vq_join_workers());assert(join_count==3 && !vq_tls_shutdown());
 SDL_sem *full=SDL_CreateSemaphore(UINT32_MAX);assert(full && SDL_SemPost(full)==-1);assert(!SDL_SemTryWait(full));assert(!SDL_SemPost(full));SDL_DestroySemaphore(full);
 SDL_DestroySemaphore(done);SDL_DestroyCond(condition);SDL_DestroyMutex(mutex);
 puts("vkQuake SDL threads PASS: deferred start, recursive ownership, condition timeout/broadcast, concurrent task counters, semaphores, detached join and TLS retirement");return 0;
}
