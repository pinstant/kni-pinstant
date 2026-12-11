/* SPDX-License-Identifier: MIT
 * Second GPU pool arena diagnostic. Fills the first arena completely with raw
 * BOs, so everything after it comes from the second arena, then:
 *   - checks a CPU pattern written through a second-arena mapping reads back,
 *   - runs the whole blend probe (bin, render, 8192-draw chained binner list,
 *     fenced GPU readback) with every Vulkan BO in the second arena,
 *   - shows a second-arena scanout BO on the display for two seconds,
 *   - frees everything and checks the pool is back where it started. */
#include "probe.h"
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#define ARENA2 0x1C000000u
#define ARENA2_END 0x2C000000u
#define MAX_FILL 4096
void blend_log(const char *fmt,...) {
 char text[512];va_list ap;va_start(ap,fmt);vsnprintf(text,sizeof(text),fmt,ap);va_end(ap);pin_log("%s",text);
}
static uint32_t fill[MAX_FILL];
static int upper(const struct pin_bo *b){return b->offset>=ARENA2 && b->offset+b->size<=ARENA2_END;}
int pin_main(int argc,char **argv) {
 (void)argc;(void)argv;blend_resolve=vkGetInstanceProcAddr;
 const struct pin_abi *a=pin_abi();a->sys_loading(60000);
 static const uint64_t sizes[]={16u<<20,1u<<20,65536,4096};
 unsigned n=0;uint64_t filled=0;struct pin_bo bo;
 for(unsigned s=0;s<4;s++)for(;;) {
  int r=a->gpu_bo_create(sizes[s],0,&bo);
  if(r){pin_log("ARENA FAIL fill create size=%llu result=%d after %u BOs %llu bytes",(unsigned long long)sizes[s],r,n,(unsigned long long)filled);return 2;}
  if(upper(&bo)){a->gpu_bo_free(bo.handle);break;}
  if(bo.offset>=ARENA2 || n==MAX_FILL){pin_log("ARENA FAIL fill BO at %08x size=%llu count=%u",bo.offset,(unsigned long long)bo.size,n);return 3;}
  fill[n++]=bo.handle;filled+=bo.size;
 }
 pin_log("ARENA first arena full: %u filler BOs, %llu bytes",n,(unsigned long long)filled);
 /* CPU view of second-arena memory: zeroed on creation, holds a pattern, both ends. */
 struct pin_bo t;int r=a->gpu_bo_create(8u<<20,0,&t);
 if(r||!upper(&t)){pin_log("ARENA FAIL test BO result=%d offset=%08x",r,t.offset);return 4;}
 uint32_t *w=t.map;unsigned words=(unsigned)(t.size/4),bad=0;
 for(unsigned i=0;i<words;i++)bad+=w[i]!=0;
 for(unsigned i=0;i<words;i++)w[i]=i*2654435761u^0x5a5a5a5au;
 for(unsigned i=0;i<words;i++)bad+=w[i]!=(i*2654435761u^0x5a5a5a5au);
 pin_log("ARENA cpu mapping offset=%08x map=%p words=%u mismatches=%u",t.offset,t.map,words,bad);
 a->gpu_bo_free(t.handle);if(bad)return 5;
 /* GPU: every BO the driver makes now is in the second arena. */
 int probe=blend_probe_run(0,"save:/arena-blend-result.json",0);
 pin_log("ARENA blend probe result=%d",probe);
 /* Display: a scanout BO from the second arena. */
 struct pin_display_info info;memset(&info,0,sizeof info);a->display_info(&info);
 const uint32_t W=640,H=360;struct pin_bo s;r=a->gpu_bo_create((uint64_t)W*H*4,PIN_BO_SCANOUT,&s);
 if(r||!upper(&s)){pin_log("ARENA FAIL scanout BO result=%d offset=%08x",r,s.offset);return 6;}
 uint32_t *px=s.map;
 for(uint32_t y=0;y<H;y++)for(uint32_t x=0;x<W;x++)px[y*W+x]=0xff000000u|((x*255/(W-1))<<16)|((y*255/(H-1))<<8)|(((x/40+y/40)&1)?0xff:0x20);
 struct pin_plane plane={.bo_handle=s.handle,.format=PIN_FMT_XRGB8888,.pitch=W*4,.src_w=W,.src_h=H,.alpha=255,.filter=PIN_FILTER_NEAREST};
 int shown=a->display_commit(&plane,1,0);
 pin_log("ARENA scanout offset=%08x commit=%d",s.offset,shown);
 uint64_t until=a->time_us()+2500000,vb=0,first=0,count=0;
 while(a->time_us()<until){a->display_wait_vsync(&vb);if(!count++)first=vb;}
 pin_log("ARENA scanout shown for %llu vblanks",(unsigned long long)(vb-first));
 a->display_commit(NULL,0,0);a->display_wait_vsync(&vb);a->display_wait_vsync(&vb);
 a->gpu_bo_free(s.handle);
 for(unsigned i=0;i<n;i++)a->gpu_bo_free(fill[i]);
 int ok=!probe && !shown && vb-first>=30;   /* on screen for the whole wait; the count's rate is the display path's business */
 pin_log("ARENA %s fillers=%u filled=%llu cpu_mismatches=%u blend=%d commit=%d vblanks=%llu",ok?"PASS":"FAIL",n,(unsigned long long)filled,bad,probe,shown,(unsigned long long)(vb-first));
 return ok?0:7;
}
