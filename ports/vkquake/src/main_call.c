/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vq_main_call.h"
#include <pinstant/pin_abi.h>
#include <stddef.h>
static const struct pin_threads_api *threads;
int vq_main_init(const struct pin_threads_api *api) {
 if(!api || api->abi_major!=PIN_THREADS_ABI || api->abi_minor<3 ||
    api->size<offsetof(struct pin_threads_api,main_call)+sizeof(api->main_call) ||
    !api->context_index || !api->main_call || api->context_index()!=0)return PIN_E_INVAL;
 if(threads && threads!=api)return PIN_E_BUSY;
 threads=api;return 0;
}
const struct pin_threads_api *vq_threads(void){return threads;}
int vq_main_invoke(int64_t (*fn)(void *),void *arg,int64_t *result) {
 if(!threads || !fn || !result)return PIN_E_INVAL;
 if(threads->context_index()==0){*result=fn(arg);return 0;}
 return threads->main_call(fn,arg,result);
}
