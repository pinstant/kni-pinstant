/* GPL-2.0-or-later: actual native Mesa, deterministic GPU completion only. */
#define main queue_fixture_unused_main
#include "test_queue_driver.c"
#undef main
#include "gpu_submit_check.h"
#include "vq.h"
#include <stdarg.h>
extern VkResult pinstant_vk_surface_create(VkInstance,uint32_t,uint32_t,VkSurfaceKHR *);
static unsigned csd_jobs,scanning;
static int csd_param(uint32_t n,uint64_t *v){if(n==PIN_V3D_PARAM_SUPPORTS_CSD){*v=1;return 0;}return param(n,v);}
static int owned_range(void *p,uint32_t a,uint64_t size){(void)p;for(unsigned i=1;i<=bo_count;i++)if(bos[i].map&&a>=bos[i].offset&&(uint64_t)a-bos[i].offset<bos[i].size&&size<=bos[i].size-((uint64_t)a-bos[i].offset))return 1;return 0;}
static int owned_handle(void *p,uint32_t h){(void)p;return h&&h<=bo_count&&bos[h].map;}
static int64_t csd(const struct pin_v3d_submit_csd *s){assert(!context());assert(!gpu_csd_check(s,NULL,owned_range,owned_handle,0,UINT64_MAX,4096));csd_jobs++;return atomic_fetch_add(&submitted,1)+1;}
static int display_info(struct pin_display_info *out){*out=(struct pin_display_info){.size=sizeof(*out),.width=1920,.height=1080};return 0;}
static int display_commit(const struct pin_plane *p,uint32_t n,uint32_t flags){assert(!context()&&flags==PIN_COMMIT_WAIT);if(!p){assert(!n);scanning=0;return 0;}assert(n==1&&p->bo_handle&&bos[p->bo_handle].map);scanning=p->bo_handle;return 0;}
static int safe_free(uint32_t h){assert(h!=scanning);return release(h);}
void vq_log(const char *fmt,...){va_list ap;va_start(ap,fmt);vprintf(fmt,ap);va_end(ap);puts("");fflush(stdout);}
int vq_setup(const struct pin_loading_desc *d,int (*fn)(const struct pin_vk_setup *,void *),void *arg){(void)d;return fn(NULL,arg);}
int vq_present(VkDevice d,VkFence f,VkDeviceMemory m,VkDeviceSize offset,uint32_t pitch){(void)d;(void)f;(void)m;(void)offset;(void)pitch;return 0;}
VkResult vq_surface(VkInstance i,VkSurfaceKHR *s){return pinstant_vk_surface_create(i,512,512,s);}
void vq_capture(const unsigned char *data,unsigned w,unsigned h){(void)data;(void)w;(void)h;}
void vq_detach(void){display_commit(NULL,0,PIN_COMMIT_WAIT);}
int main(void){main_thread=pthread_self();atomic_store(&gate,1);struct pin_abi api={.abi_major=PIN_ABI_MAJOR,.size=sizeof(api),.gpu_get_param=csd_param,.gpu_bo_create=create,.gpu_bo_info=info,.gpu_bo_free=safe_free,.gpu_submit_cl=ordinary_submit,.gpu_submit_csd=csd,.gpu_wait=ordinary_wait,.gpu_wait_bo=wait_bo,.display_info=display_info,.display_commit=display_commit};assert(!pinstant_v3d_init_threaded(&api,&threads));vq_resolve=vk_icdGetInstanceProcAddr;int result=vq_probe(1,0,0);for(unsigned i=1;i<=bo_count;i++)assert(!bos[i].map);assert(!result&&csd_jobs==3&&!scanning);printf("vkQuake native contract PASS CSD=%u CL=%u BOs=%u all freed\n",csd_jobs,atomic_load(&submitted)-csd_jobs,bo_count);return result?1:0;}
