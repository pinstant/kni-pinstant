/* SPDX-License-Identifier: GPL-2.0-or-later.
 * SDL2 interface for the pinned game, implemented over PTH1. SDL itself is
 * not linked or modified. Engine task count is independent of OS core count.
 */
#include "vq_native_sdl.h"
#include "vq_main_call.h"
#include "vq_native_tls.h"
#include <pinstant/pin_abi.h>
#include <pinstant/pin_thread_sync.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
struct SDL_mutex {struct pin_thread_mutex lock;uint64_t owner;unsigned depth;};
struct SDL_cond {struct pin_thread_cond cond;};
struct SDL_semaphore {uint32_t count;};
struct SDL_Thread {SDL_ThreadFunction fn;void *arg,*stack;uint64_t handle;int result,detached;};
static SDL_Thread *workers[8];
static int started;
static uint64_t identity(void){return vq_threads()->current()+1;}
static int status(int rc){if(!rc)return 0;if(rc==PIN_E_TIMEDOUT)return SDL_MUTEX_TIMEDOUT;return vq_sdl_error("Pinstant synchronization failed");}
SDL_mutex *SDL_CreateMutex(void){return calloc(1,sizeof(SDL_mutex));}
void SDL_DestroyMutex(SDL_mutex *m){free(m);}
int SDL_LockMutex(SDL_mutex *m){
 if(!m)return vq_sdl_error("NULL mutex");uint64_t self=identity();
 if(__atomic_load_n(&m->owner,__ATOMIC_RELAXED)==self){if(m->depth==UINT_MAX)return vq_sdl_error("Mutex recursion overflow");m->depth++;return 0;}
 int rc;do {vq_check_fatal();rc=pin_thread_mutex_lock(vq_threads(),&m->lock,10000);}while(rc==PIN_E_TIMEDOUT);if(rc)return status(rc);
 m->depth=1;__atomic_store_n(&m->owner,self,__ATOMIC_RELAXED);return 0;
}
int SDL_UnlockMutex(SDL_mutex *m){
 if(!m || __atomic_load_n(&m->owner,__ATOMIC_RELAXED)!=identity())return vq_sdl_error("Mutex unlock by non-owner");
 if(--m->depth)return 0;__atomic_store_n(&m->owner,0,__ATOMIC_RELAXED);
 return status(pin_thread_mutex_unlock(vq_threads(),&m->lock));
}
SDL_cond *SDL_CreateCond(void){return calloc(1,sizeof(SDL_cond));}
void SDL_DestroyCond(SDL_cond *c){free(c);}
int SDL_CondSignal(SDL_cond *c){return c?status(pin_thread_cond_signal(vq_threads(),&c->cond,1)):vq_sdl_error("NULL condition");}
int SDL_CondBroadcast(SDL_cond *c){return c?status(pin_thread_cond_signal(vq_threads(),&c->cond,UINT32_MAX)):vq_sdl_error("NULL condition");}
int SDL_CondWaitTimeout(SDL_cond *c,SDL_mutex *m,Uint32 ms){
 if(!c || !m || m->depth!=1 || __atomic_load_n(&m->owner,__ATOMIC_RELAXED)!=identity())return vq_sdl_error("Condition requires owned mutex at depth one");
 // The generic helper releases the lock, so clear adapter ownership first.
 m->depth=0;__atomic_store_n(&m->owner,0,__ATOMIC_RELAXED);
 uint64_t start=vq_threads()->clock_us(),limit=ms==SDL_MUTEX_MAXWAIT?UINT64_MAX:(uint64_t)ms*1000;int rc;
 do {uint64_t elapsed=vq_threads()->clock_us()-start;
  uint64_t remaining=limit==UINT64_MAX?10000:elapsed>=limit?0:limit-elapsed;
  if(remaining>10000)remaining=10000;
  rc=pin_thread_cond_wait(vq_threads(),&c->cond,&m->lock,remaining);
  if(rc!=PIN_E_TIMEDOUT || (limit!=UINT64_MAX && vq_threads()->clock_us()-start>=limit))break;
  // Ownership metadata belongs to this reacquired lock while inspecting fatal.
  m->depth=1;__atomic_store_n(&m->owner,identity(),__ATOMIC_RELAXED);vq_check_fatal();
  m->depth=0;__atomic_store_n(&m->owner,0,__ATOMIC_RELAXED);
 }while(1);
 m->depth=1;__atomic_store_n(&m->owner,identity(),__ATOMIC_RELAXED);return status(rc);
}
int SDL_CondWait(SDL_cond *c,SDL_mutex *m){return SDL_CondWaitTimeout(c,m,SDL_MUTEX_MAXWAIT);}
SDL_sem *SDL_CreateSemaphore(Uint32 initial){SDL_sem *s=malloc(sizeof(*s));if(s)s->count=initial;return s;}
void SDL_DestroySemaphore(SDL_sem *s){free(s);}
int SDL_SemPost(SDL_sem *s){
 if(!s)return vq_sdl_error("NULL semaphore");uint32_t n=__atomic_load_n(&s->count,__ATOMIC_RELAXED);
 do {if(n==UINT32_MAX)return vq_sdl_error("Semaphore overflow");}while(!__atomic_compare_exchange_n(&s->count,&n,n+1,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED));
 return status(vq_threads()->wake_word(&s->count,1)<0?PIN_E_IO:0);
}
int SDL_SemTryWait(SDL_sem *s){
 if(!s)return vq_sdl_error("NULL semaphore");uint32_t n=__atomic_load_n(&s->count,__ATOMIC_ACQUIRE);
 while(n)if(__atomic_compare_exchange_n(&s->count,&n,n-1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return 0;
 return SDL_MUTEX_TIMEDOUT;
}
int SDL_SemWait(SDL_sem *s){
 for(;;){int r=SDL_SemTryWait(s);if(r!=SDL_MUTEX_TIMEDOUT)return r;
  vq_check_fatal();r=vq_threads()->wait_word(&s->count,0,10000);if(r && r!=PIN_E_AGAIN && r!=PIN_E_TIMEDOUT)return status(r);
 }
}
static int run(void *arg){SDL_Thread *t=arg;t->result=t->fn(t->arg);return t->result;}
static int start(SDL_Thread *t){
 if(t->handle)return 0;
 const size_t bytes=2*1024*1024;if(posix_memalign(&t->stack,16,bytes))return vq_sdl_error("Worker stack allocation failed");
 // Mesa's pthread_self adapter reads this opaque OS identity. Game emulated
 // TLS remains indexed independently by context/generation.
 struct pin_thread_desc d={.size=sizeof(d),.entry=run,.arg=t,.stack=t->stack,.stack_size=bytes,.tls=t};
 int r=vq_threads()->create(&d,&t->handle);if(r){free(t->stack);t->stack=NULL;return vq_sdl_error("Worker creation failed");}return 0;
}
SDL_Thread *SDL_CreateThread(SDL_ThreadFunction fn,const char *name,void *arg){
 (void)name;if(!fn || vq_threads()->context_index()!=0){vq_sdl_error("Threads must be created by main");return NULL;}
 unsigned i=0;while(i<SDL_arraysize(workers) && workers[i])i++;
 if(i==SDL_arraysize(workers)){vq_sdl_error("Engine thread registry full");return NULL;}
 SDL_Thread *t=calloc(1,sizeof(*t));if(!t)return NULL;t->fn=fn;t->arg=arg;workers[i]=t;
 if(started && start(t)){workers[i]=NULL;free(t);return NULL;}return t;
}
void SDL_DetachThread(SDL_Thread *t){if(t)t->detached=1;}
static int join(SDL_Thread *t,int *result){
 if(!t || vq_threads()->context_index()!=0)return vq_sdl_error("Worker join must run on main");
 if(start(t))return -1;int rc=vq_threads()->join(t->handle,NULL,UINT64_MAX);if(rc)return status(rc);
 if(vq_tls_retire(t->handle))return vq_sdl_error("Worker TLS retirement failed");
 if(result)*result=t->result;for(unsigned i=0;i<SDL_arraysize(workers);i++)if(workers[i]==t)workers[i]=NULL;
 free(t->stack);free(t);return 0;
}
void SDL_WaitThread(SDL_Thread *t,int *result){if(t && join(t,result))abort();}
int vq_start_workers(void){started=1;for(unsigned i=0;i<SDL_arraysize(workers);i++)if(workers[i] && start(workers[i]))return -1;return 0;}
// Caller first stops task submission and requests the task queue sentinel.
int vq_join_workers(void){for(unsigned i=0;i<SDL_arraysize(workers);i++)if(workers[i] && join(workers[i],NULL))return -1;started=0;return 0;}
