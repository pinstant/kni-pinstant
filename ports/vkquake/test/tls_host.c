/* SPDX-License-Identifier: GPL-2.0-or-later. The harness uses host TLS. */
#include "vq_native_tls.h"
#include <pinstant/pin_abi.h>
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
static _Thread_local uint32_t index;
static _Thread_local uint64_t generation;
static uint32_t context_index(void){return index;}
static uint64_t current(void){return generation;}
int vq_tls_values(unsigned,int);
static void *worker(void *arg){index=(uint32_t)(uintptr_t)arg;generation=100+index;assert(!vq_tls_values(index,1));for(unsigned i=0;i<10000;i++)assert(!vq_tls_values(index,0));return NULL;}
int main(void){struct pin_threads_api api={.abi_major=PIN_THREADS_ABI,.abi_minor=2,.size=sizeof(api),.context_index=context_index,.current=current};assert(!vq_tls_init(&api));assert(vq_tls_release_current()==PIN_E_ACCES);assert(!vq_tls_values(99,1));pthread_t workers[4];for(unsigned i=0;i<4;i++)assert(!pthread_create(&workers[i],NULL,worker,(void *)(uintptr_t)(i+1)));for(unsigned i=0;i<4;i++)assert(!pthread_join(workers[i],NULL));assert(vq_tls_shutdown()==PIN_E_BUSY);for(unsigned i=0;i<4;i++)assert(!vq_tls_retire(101+i));assert(!vq_tls_values(99,0));index=1;generation=201;assert(!vq_tls_values(7,1));generation=202;assert(!vq_tls_values(8,1));index=0;generation=0;assert(!vq_tls_retire(202));assert(!vq_tls_values(99,0));assert(!vq_tls_shutdown());puts("vkQuake TLS PASS: compiler emulation, initializers, alignment, concurrent isolation, slot generations and joined teardown");return 0;}
