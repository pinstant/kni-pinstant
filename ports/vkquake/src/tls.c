/* SPDX-License-Identifier: GPL-2.0-or-later
 * Clang emulated TLS over Pinstant's generation-aware context indices.
 * It does not replace the OS TLS pointer used by Mesa's runtime.
 */
#include "vq_native_tls.h"
#include <pinstant/pin_abi.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
struct emutls_control { uintptr_t size, alignment; void *reserved; const void *initial; };
struct tls_object { const struct emutls_control *control; void *data; struct tls_object *next; };
struct tls_context { uint64_t generation; struct tls_object *objects; };
static const struct pin_threads_api *threads;
static struct tls_context contexts[PIN_THREAD_MAX_WORKERS+1];
static void clear(struct tls_context *context) {
 struct tls_object *object=context->objects;
 while(object){struct tls_object *next=object->next;free(object->data);free(object);object=next;}
 context->objects=NULL;context->generation=UINT64_MAX;
}
int vq_tls_init(const struct pin_threads_api *api) {
 if(!api || api->abi_major!=PIN_THREADS_ABI || api->abi_minor<2 ||
    api->size<offsetof(struct pin_threads_api,context_index)+sizeof(api->context_index) ||
    !api->context_index || !api->current || api->context_index()!=0 || api->current()!=0)return PIN_E_INVAL;
 if(threads && threads!=api)return PIN_E_BUSY;
 threads=api;return 0;
}
void *__emutls_get_address(struct emutls_control *control) {
 if(!threads || !control || !control->size || !control->alignment ||
    (control->alignment&(control->alignment-1)))abort();
 unsigned index=threads->context_index();uint64_t generation=threads->current();
 if(index>PIN_THREAD_MAX_WORKERS || (!index && generation) || (index && !generation))abort();
 struct tls_context *context=&contexts[index];
 if(context->generation!=generation){clear(context);context->generation=generation;}
 for(struct tls_object *object=context->objects;object;object=object->next)
  if(object->control==control)return object->data;
 struct tls_object *object=calloc(1,sizeof(*object));if(!object)abort();
 size_t alignment=control->alignment<sizeof(void *)?sizeof(void *):control->alignment;
 if(posix_memalign(&object->data,alignment,control->size)){free(object);abort();}
 if(control->initial)memcpy(object->data,control->initial,control->size);
 else memset(object->data,0,control->size);
 object->control=control;object->next=context->objects;context->objects=object;
 return object->data;
}
int vq_tls_retire(uint64_t handle) {
 if(!threads || threads->context_index()!=0 || threads->current()!=0)return PIN_E_ACCES;
 if(!handle)return PIN_E_INVAL;
 for(unsigned i=1;i<=PIN_THREAD_MAX_WORKERS;i++)if(contexts[i].generation==handle)clear(&contexts[i]);
 return 0;
}
int vq_tls_release_current(void) {
 if(!threads)return PIN_E_INVAL;unsigned index=threads->context_index();
 if(!index || index>PIN_THREAD_MAX_WORKERS)return PIN_E_ACCES;
 clear(&contexts[index]);return 0;
}
int vq_tls_shutdown(void) {
 if(!threads || threads->context_index()!=0 || threads->current()!=0)return PIN_E_ACCES;
 for(unsigned i=1;i<=PIN_THREAD_MAX_WORKERS;i++)if(contexts[i].objects)return PIN_E_BUSY;
 clear(&contexts[0]);threads=NULL;return 0;
}
