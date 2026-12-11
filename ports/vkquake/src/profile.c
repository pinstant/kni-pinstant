/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "quakedef.h"
#include "vq_main_call.h"
#include "vq_profile.h"
#include "pinstant_v3d.h"
static uint64_t totals[VQ_PROFILE_COUNT], counts[VQ_PROFILE_COUNT];
static cvar_t gpu_poll_us={"vk_gpu_poll_us","100",CVAR_ARCHIVE};
uint64_t vq_profile_clock(void) { return vq_threads()->clock_us(); }
void vq_profile_add(enum vq_profile_stage stage, uint64_t start) {
 uint64_t elapsed=vq_profile_clock()-start;
 __atomic_add_fetch(&totals[stage],elapsed,__ATOMIC_RELAXED);
 __atomic_add_fetch(&counts[stage],1,__ATOMIC_RELAXED);
}
static PFN_vkQueueSubmit original_submit;
static PFN_vkWaitForFences original_wait;
static VkResult VKAPI_CALL timed_submit(VkQueue q,uint32_t n,const VkSubmitInfo *s,VkFence f) {
 uint64_t start=vq_profile_clock(); VkResult r=original_submit(q,n,s,f); vq_profile_add(VQ_SUBMIT,start); return r;
}
static VkResult VKAPI_CALL timed_wait(VkDevice d,uint32_t n,const VkFence *f,VkBool32 all,uint64_t timeout) {
 uint64_t start=vq_profile_clock(); VkResult r=original_wait(d,n,f,all,timeout); vq_profile_add(VQ_FENCE,start); return r;
}
void vq_profile_install(void) {
 Cvar_RegisterVariable(&gpu_poll_us);
 /* Installed before any renderer workers start. Preserve all Vulkan results. */
 original_submit=vq_vkQueueSubmit; vq_vkQueueSubmit=timed_submit;
 original_wait=vq_vkWaitForFences; vq_vkWaitForFences=timed_wait;
}
void vq_profile_frame(void) {
 pinstant_v3d_set_poll_interval((uint32_t)CLAMP(50,gpu_poll_us.value,1000));
 static uint64_t previous[VQ_PROFILE_COUNT], previous_count[VQ_PROFILE_COUNT], last;
 static struct pinstant_v3d_profile old;
 static unsigned frames;
 uint64_t now=vq_profile_clock();
 if(!last) {
  last=now;
  for(unsigned i=0;i<VQ_PROFILE_COUNT;i++) {
   previous[i]=__atomic_load_n(&totals[i],__ATOMIC_RELAXED);
   previous_count[i]=__atomic_load_n(&counts[i],__ATOMIC_RELAXED);
  }
  pinstant_v3d_profile_read(&old); return;
 }
 if(++frames<120) return;
 double ms[VQ_PROFILE_COUNT]; uint64_t calls[VQ_PROFILE_COUNT];
 for(unsigned i=0;i<VQ_PROFILE_COUNT;i++) {
  uint64_t total=__atomic_load_n(&totals[i],__ATOMIC_RELAXED), count=__atomic_load_n(&counts[i],__ATOMIC_RELAXED);
  ms[i]=(double)(total-previous[i])/frames/1000.0; calls[i]=count-previous_count[i];
  previous[i]=total; previous_count[i]=count;
 }
 struct pinstant_v3d_profile p; pinstant_v3d_profile_read(&p);
 Sys_Printf("VQPERF frames=%u fps=%.2f simulation=%.3f graphics=%.3f sound=%.3f acquire=%.3f present=%.3f submit=%.3f fence=%.3f ms/frame submit_calls=%llu fence_calls=%llu\n",
  frames,(double)frames*1000000/(now-last),ms[0],ms[1],ms[2],ms[3],ms[4],ms[5],ms[6],(unsigned long long)calls[VQ_SUBMIT],(unsigned long long)calls[VQ_FENCE]);
 Sys_Printf("VQTRANSPORT csd_main=%.3f cl_worker=%.3f wait_worker=%.3f other_main=%.3f ms/frame csd_calls=%llu\n",
  (double)(p.csd_main_us-old.csd_main_us)/frames/1000,(double)(p.cl_worker_us-old.cl_worker_us)/frames/1000,
  (double)(p.wait_worker_us-old.wait_worker_us)/frames/1000,(double)(p.other_main_us-old.other_main_us)/frames/1000,
  (unsigned long long)(p.csd_main_calls-old.csd_main_calls));
 Sys_Printf("VQGPUWAIT compute=%.3f graphics=%.3f ms/frame compute_jobs=%llu graphics_jobs=%llu\n",
  (double)(p.csd_wait_us-old.csd_wait_us)/frames/1000,(double)(p.cl_wait_us-old.cl_wait_us)/frames/1000,
  (unsigned long long)(p.csd_wait_calls-old.csd_wait_calls),(unsigned long long)(p.cl_wait_calls-old.cl_wait_calls));
 Sys_Printf("VQTRANSFER cl_jobs=%llu wait=%.3f ms/frame (subset of graphics wait)\n",
  (unsigned long long)(p.cl_transfer_wait_calls-old.cl_transfer_wait_calls),
  (double)(p.cl_transfer_wait_us-old.cl_transfer_wait_us)/frames/1000);
 Sys_Printf("VQBATCH waits=%llu wait=%.3f ms/frame (ordered batch, not individual GPU stage time)\n",
  (unsigned long long)(p.batch_wait_calls-old.batch_wait_calls),
  (double)(p.batch_wait_us-old.batch_wait_us)/frames/1000);
 Sys_Printf("VQEVENT worker_fence_waits=%llu (OS completion wakeups)\n",
  (unsigned long long)(p.event_wait_calls-old.event_wait_calls));
 Sys_Printf("VQCSD worker=%.3f ms/frame calls=%llu (worker admission, including backpressure)\n",
  (double)(p.csd_worker_us-old.csd_worker_us)/frames/1000,
  (unsigned long long)(p.csd_worker_calls-old.csd_worker_calls));
 old=p; last=vq_profile_clock(); frames=0;
}
