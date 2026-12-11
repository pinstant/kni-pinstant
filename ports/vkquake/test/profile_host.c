/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "quakedef.h"
#include "vq_profile.h"
#include "vq_main_call.h"
#include "pinstant_v3d.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
static uint64_t clock_value=1000;
static unsigned submit_count,wait_count,logs;
void Cvar_RegisterVariable(cvar_t *v) { v->value=100; }
int pinstant_v3d_set_poll_interval(uint32_t us) { assert(us==100);return 0; }
static uint64_t clock_us(void) { return clock_value; }
static struct pin_threads_api threads={.clock_us=clock_us};
const struct pin_threads_api *vq_threads(void) { return &threads; }
static VkResult VKAPI_CALL submit(VkQueue q,uint32_t n,const VkSubmitInfo *s,VkFence f) {
 assert(q==(VkQueue)1 && n==2 && s==(const VkSubmitInfo *)3 && f==(VkFence)4);
 submit_count++; clock_value+=100; return VK_ERROR_DEVICE_LOST;
}
static VkResult VKAPI_CALL wait(VkDevice d,uint32_t n,const VkFence *f,VkBool32 all,uint64_t timeout) {
 assert(d==(VkDevice)5 && n==6 && f==(const VkFence *)7 && all && timeout==8);
 wait_count++; clock_value+=200; return VK_TIMEOUT;
}
PFN_vkQueueSubmit vq_vkQueueSubmit=submit;
PFN_vkWaitForFences vq_vkWaitForFences=wait;
void pinstant_v3d_profile_read(struct pinstant_v3d_profile *p) { memset(p,0,sizeof(*p)); }
void Sys_Printf(const char *fmt,...) {
 char text[2048]; va_list ap; va_start(ap,fmt); vsnprintf(text,sizeof(text),fmt,ap); va_end(ap);
 if(!strncmp(text,"VQPERF",6)) {
  assert(strstr(text,"frames=120 fps=1000.00 simulation=0.700"));
  assert(strstr(text,"submit=0.100 fence=0.200 ms/frame submit_calls=120 fence_calls=120"));
 }
 logs++;
}
int main(void) {
 vq_profile_install();
 /* Startup work is excluded from the first complete sample window. */
 uint64_t start=vq_profile_clock(); clock_value+=999999; vq_profile_add(VQ_SIMULATION,start);
 vq_profile_frame();
 for(unsigned window=0;window<2;window++) {
  for(unsigned frame=0;frame<120;frame++) {
   start=vq_profile_clock(); clock_value+=700; vq_profile_add(VQ_SIMULATION,start);
   assert(vq_vkQueueSubmit((VkQueue)1,2,(const VkSubmitInfo *)3,(VkFence)4)==VK_ERROR_DEVICE_LOST);
   assert(vq_vkWaitForFences((VkDevice)5,6,(const VkFence *)7,1,8)==VK_TIMEOUT);
   vq_profile_frame();
  }
 }
 assert(logs==14 && submit_count==240 && wait_count==240);
 puts("vkQuake profiling PASS: exact sample windows, startup excluded, Vulkan arguments/results preserved");
}
