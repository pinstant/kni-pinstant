"""Exercise the actual patched Mesa submit body with delayed GPU fences."""
from pathlib import Path
import json
import hashlib
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
prefix = ['wsl', '-d', 'Ubuntu', '--exec'] if sys.platform == 'win32' else []
report = json.loads((ROOT/'build/mesa-aarch64-native-result.json').read_text())
from native_mesa_profile import fingerprint
current = fingerprint(ROOT,report.get('fingerprint_scheme','raw-v1'))
assert report['patch_sha256'] == current, 'Rebuild the current native profile before testing'
source = report['driver'].split('/aarch64/')[0]+'/source/src/broadcom/vulkan/v3dv_queue.c'
text = subprocess.check_output(prefix+['cat', source], text=True)
start = text.index('#if defined(PINSTANT_NATIVE_V3D)', text.index('v3dv_queue_driver_submit('))
body = text[start+len('#if defined(PINSTANT_NATIVE_V3D)'):text.index('#else', start)]
assert 'pinstant_v3d_wait_batch' in body, 'Build the current batched native profile first'
def function(source, name, result):
    start = source.index('\n'+name+'(')+1
    opening = source.index('{', start)
    depth = 1
    end = opening+1
    while depth:
        depth += (source[end] == '{')-(source[end] == '}')
        end += 1
    return 'static '+result+' '+source[start:end]+'\n'

cmd_source = subprocess.check_output(prefix+['cat', source.replace('v3dv_queue.c', 'v3dv_cmd_buffer.c')], text=True)
helpers = function(cmd_source, 'v3dv_job_apply_barrier_state', 'bool')
helpers += function(cmd_source, 'v3dv_merge_barrier_state', 'void')
helpers += function(text, 'queue_apply_barrier_state', 'void')
stub = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin_abi.h>
typedef int VkResult;
#define VK_SUCCESS 0
#define VK_ERROR_OUT_OF_HOST_MEMORY -1
#define VK_ERROR_FEATURE_NOT_PRESENT -8
#define VK_ERROR_DEVICE_LOST -4
#define container_of(p,t,m) ((t*)((char*)(p)-offsetof(t,m)))
enum {V3DV_JOB_TYPE_GPU_CL,V3DV_JOB_TYPE_GPU_CSD,V3DV_JOB_TYPE_GPU_TFU,V3DV_JOB_TYPE_GPU_CL_INCOMPLETE,V3DV_JOB_TYPE_CPU_CSD_INDIRECT};
enum {V3DV_BARRIER_GRAPHICS_BIT=1,V3DV_BARRIER_COMPUTE_BIT=2,V3DV_BARRIER_TRANSFER_BIT=4};
struct v3dv_barrier_state {
 uint8_t dst_mask,src_mask_graphics,src_mask_transfer,src_mask_compute;
 uint64_t bcl_buffer_access,bcl_image_access;
};
struct fake_list {void *first;struct v3dv_job **items;unsigned count;};
#define list_for_each_entry(t,j,h,m) for(unsigned ix=0;ix<(h)->count;ix++) for(t *j=(h)->items[ix];j;j=NULL)
#define list_first_entry(h,t,m) ((t*)((h)->first))
struct set_entry {void *key;};
struct fake_set {struct set_entry entries[1];unsigned count;};
#define set_foreach(s,e) for(struct set_entry *e=(s)->entries;e<(s)->entries+(s)->count;e++)
struct v3dv_bo {uint32_t offset,size,handle;};
struct v3dv_cl {struct fake_list bo_list;struct v3dv_bo *bo;uint32_t offset;};
static uint32_t v3dv_cl_offset(struct v3dv_cl *c){return c->offset;}
struct v3dv_job {
 unsigned type,suspending,resuming,perf,bo_count,is_transfer,tmu_dirty_rcl,serialize,needs_bcl_sync;
 struct fake_set *bos;struct v3dv_cl bcl,rcl;
 struct v3dv_bo *tile_alloc,*tile_state;
 struct pin_v3d_submit_tfu tfu;
 struct {struct pin_v3d_submit_csd submit;} csd;
 struct {struct {struct v3dv_job *csd_job;} csd_indirect;} cpu;
};
static bool v3dv_job_type_is_gpu(struct v3dv_job *j){return j->type<V3DV_JOB_TYPE_CPU_CSD_INDIRECT;}
struct vk_command_buffer {int unused;};
struct v3dv_cmd_buffer {struct vk_command_buffer vk;struct fake_list jobs;struct {struct v3dv_barrier_state barrier;} state;};
struct vk_device {int unused;};
struct v3dv_device {struct vk_device vk;void *native_sync_domain;};
struct vk_queue {int unused;};
struct v3dv_queue {struct vk_queue vk;struct v3dv_device *device;struct v3dv_barrier_state pending_barrier;};
struct pinstant_vk_sync_payload {int unused;};
struct vk_queue_submit {unsigned signal_count,wait_count,command_buffer_count;void *waits;
 struct pinstant_vk_sync_payload **pinstant_signals;struct vk_command_buffer **command_buffers;};
static char events[64];static unsigned pos,issued,done,fail_submit,fail_wait,lost;
static unsigned overlap_cap,cl_flags[16],cl_count;
static int pinstant_v3d_bin_overlap(void){return overlap_cap;}
static void event(char c){assert(pos<sizeof(events)-1);events[pos++]=c;events[pos]=0;}
static int64_t gpu_submit(void){event('s');if(fail_submit==issued+1)return -7;return ++issued;}
static int64_t pinstant_v3d_submit_cl_tagged(const struct pin_v3d_submit_cl *c,int transfer){assert(cl_count<16);cl_flags[cl_count++]=c->flags;(void)transfer;return gpu_submit();}
static int64_t pinstant_v3d_submit_csd(const struct pin_v3d_submit_csd *c){(void)c;return gpu_submit();}
static int64_t pinstant_v3d_submit_tfu(const struct pin_v3d_submit_tfu *c){(void)c;return gpu_submit();}
static int pinstant_v3d_wait_batch(int64_t fence,uint64_t timeout){
 assert(fence>0 && (unsigned)fence<=issued && timeout==UINT64_MAX);event('w');
 if(fail_wait)return -1;done=(unsigned)fence;return 0;
}
static int vk_sync_wait_many(struct vk_device *d,unsigned n,void *waits,unsigned flags,uint64_t timeout){
 (void)d;(void)n;(void)waits;(void)flags;assert(timeout==UINT64_MAX);event('d');return 0;
}
#define VK_SYNC_WAIT_COMPLETE 1
static void job_add_device_address_bos(struct v3dv_job *j,struct v3dv_queue *q){assert(j && q);}
static int pinstant_vk_dispatch_indirect(struct v3dv_queue *q,struct v3dv_job *j){
 assert(q && j && done==issued);event('i');return 0;
}
static int pinstant_vk_sync_payload_signal(struct pinstant_vk_sync_payload *p){assert(p && done==issued);event('g');return 0;}
static void pinstant_vk_sync_domain_lost(void *domain){assert(domain);lost++;}
static void reset(void){pos=issued=done=fail_submit=fail_wait=lost=cl_count=0;events[0]=0;}
'''
test = r'''
int main(void){
 struct v3dv_device d={.native_sync_domain=(void*)1};struct v3dv_queue q={.device=&d};
 struct v3dv_bo bo={.offset=4096,.size=4096};struct fake_set bos={0};
 struct v3dv_job jobs[4]={0};struct v3dv_job *items[4];
 for(unsigned i=0;i<4;i++){
  items[i]=&jobs[i];jobs[i].bos=&bos;jobs[i].bcl.bo_list.first=&bo;
  jobs[i].bcl.bo=jobs[i].rcl.bo=jobs[i].tile_alloc=jobs[i].tile_state=&bo;
 }
 jobs[0].type=V3DV_JOB_TYPE_GPU_CL;jobs[1].type=V3DV_JOB_TYPE_GPU_CSD;
 jobs[2].type=V3DV_JOB_TYPE_CPU_CSD_INDIRECT;jobs[2].cpu.csd_indirect.csd_job=&jobs[1];
 jobs[3].type=V3DV_JOB_TYPE_GPU_CL;
 struct v3dv_cmd_buffer cmd={.jobs={.items=items,.count=4}};struct vk_command_buffer *commands[]={&cmd.vk};
 struct pinstant_vk_sync_payload signal={0},*signals[]={&signal};
 struct vk_queue_submit s={.signal_count=1,.pinstant_signals=signals,.command_buffer_count=1,.command_buffers=commands};
 reset();assert(run(&q.vk,&s)==VK_SUCCESS && !strcmp(events,"dsswiswg") && !lost);
 reset();fail_wait=1;assert(run(&q.vk,&s)==VK_ERROR_DEVICE_LOST && !strcmp(events,"dssw") && lost==1);
 reset();fail_submit=2;assert(run(&q.vk,&s)==VK_ERROR_DEVICE_LOST && !strcmp(events,"dss") && lost==1);
 reset();jobs[0].perf=1;assert(run(&q.vk,&s)==VK_ERROR_FEATURE_NOT_PRESENT && !strcmp(events,"d") && lost==1);jobs[0].perf=0;
 reset();s.command_buffer_count=0;assert(!run(&q.vk,&s) && !strcmp(events,"dg"));
 s.command_buffer_count=1;cmd.jobs.count=1;
 reset();overlap_cap=0;assert(!run(&q.vk,&s) && cl_count==1 && cl_flags[0]==0);
 reset();overlap_cap=1;assert(!run(&q.vk,&s) && cl_flags[0]==PIN_V3D_SUBMIT_CL_BIN_INDEPENDENT);
 reset();jobs[0].needs_bcl_sync=1;assert(!run(&q.vk,&s) && cl_flags[0]==0);jobs[0].needs_bcl_sync=0;
 /* A trailing geometry dependency must survive to the next submission. */
 cmd.state.barrier=(struct v3dv_barrier_state){.dst_mask=V3DV_BARRIER_GRAPHICS_BIT,.src_mask_graphics=V3DV_BARRIER_COMPUTE_BIT,.bcl_buffer_access=1};
 reset();assert(!run(&q.vk,&s) && cl_flags[0]==PIN_V3D_SUBMIT_CL_BIN_INDEPENDENT);
 assert(q.pending_barrier.dst_mask==V3DV_BARRIER_GRAPHICS_BIT);
 memset(&cmd.state.barrier,0,sizeof(cmd.state.barrier));
 reset();assert(!run(&q.vk,&s) && cl_flags[0]==0 && jobs[0].needs_bcl_sync);
 assert(!q.pending_barrier.dst_mask && !q.pending_barrier.bcl_buffer_access);
 /* Fragment dependencies retain render ordering without blocking independent binning. */
 jobs[0].needs_bcl_sync=jobs[0].serialize=0;
 q.pending_barrier=(struct v3dv_barrier_state){.dst_mask=V3DV_BARRIER_GRAPHICS_BIT,.src_mask_graphics=V3DV_BARRIER_GRAPHICS_BIT};
 reset();assert(!run(&q.vk,&s) && cl_flags[0]==PIN_V3D_SUBMIT_CL_BIN_INDEPENDENT && jobs[0].serialize);
 /* A geometry barrier between command buffers is consumed before flag selection. */
 jobs[0].needs_bcl_sync=jobs[0].serialize=0;
 struct v3dv_cmd_buffer empty={0};
 empty.state.barrier=(struct v3dv_barrier_state){.dst_mask=V3DV_BARRIER_GRAPHICS_BIT,.src_mask_graphics=V3DV_BARRIER_GRAPHICS_BIT,.bcl_image_access=1};
 struct vk_command_buffer *pair[]={&empty.vk,&cmd.vk};s.command_buffer_count=2;s.command_buffers=pair;
 reset();assert(!run(&q.vk,&s) && cl_flags[0]==0 && jobs[0].needs_bcl_sync);
 puts("Native Mesa submit PASS: actual submit/barrier helpers, legacy capability, BIN dependency propagation, ordered fences, CPU indirect and failure paths");
}
'''
fixture = ROOT/'build/native-submit-fixture.c'
fixture.write_text(stub+'\n'+helpers+'\nstatic int run(struct vk_queue *vk_queue, struct vk_queue_submit *submit){'+body+'}\n'+test)
def linux(p):
    return subprocess.check_output(prefix+['wslpath', '-u', str(p)], text=True).strip() if prefix else str(p)
exe = '/tmp/pinstant-native-submit-test'
subprocess.run(prefix+['cc', '-std=c11', '-O1', '-g', '-fno-pie', '-no-pie', '-Wall', '-Wextra', '-Werror',
    '-Wno-misleading-indentation', '-fsanitize=address,undefined', '-I'+linux(ROOT/'pinstant-sdk/include'), linux(fixture), '-o', exe], check=True)
subprocess.run(prefix+[exe], check=True)
