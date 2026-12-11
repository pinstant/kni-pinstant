/* SPDX-License-Identifier: MIT
 * Visible check that the display (HVS) scans out of the second GPU pool
 * arena. Fills the first arena with raw BOs, then shows two 1280x720
 * scanout BOs from the second arena, flipped every frame:
 *   top:    eight colour bars, left to right
 *           white, yellow, cyan, green, magenta, red, blue, black
 *   bottom: dark blue band with an orange seconds counter on the left and a
 *           white square that bounces left and right
 * Ends on any key or pad button, or after ten minutes. */
#include <pinstant/pin.h>
#include <string.h>
#define ARENA2 0x1C000000u
#define ARENA2_END 0x2C000000u
#define W 1280u
#define H 720u
#define BARS_H 432u
#define MAX_FILL 4096
static uint32_t fill[MAX_FILL];
static int upper(const struct pin_bo *b){return b->offset>=ARENA2 && b->offset+b->size<=ARENA2_END;}
static void rect(uint32_t *px,int x,int y,int w,int h,uint32_t c){
 for(int j=y;j<y+h;j++){if(j<0||j>=(int)H)continue;for(int i=x;i<x+w;i++)if(i>=0&&i<(int)W)px[j*W+i]=c;}
}
/* seven-segment digit, 96x176 cell, 16 px strokes */
static void digit(uint32_t *px,int x,int y,int d,uint32_t c){
 static const uint8_t seg[10]={0x3f,0x06,0x5b,0x4f,0x66,0x6d,0x7d,0x07,0x7f,0x6f};
 uint8_t s=seg[d%10];
 if(s&1)rect(px,x+16,y,64,16,c);          /* a top */
 if(s&2)rect(px,x+80,y+16,16,64,c);       /* b upper right */
 if(s&4)rect(px,x+80,y+96,16,64,c);       /* c lower right */
 if(s&8)rect(px,x+16,y+160,64,16,c);      /* d bottom */
 if(s&16)rect(px,x,y+96,16,64,c);         /* e lower left */
 if(s&32)rect(px,x,y+16,16,64,c);         /* f upper left */
 if(s&64)rect(px,x+16,y+80,64,16,c);      /* g middle */
}
static void bars(uint32_t *px){
 static const uint32_t c[8]={0xffffffff,0xffffff00,0xff00ffff,0xff00ff00,0xffff00ff,0xffff0000,0xff0000ff,0xff000000};
 for(int i=0;i<8;i++)rect(px,i*(int)(W/8),0,W/8,BARS_H,c[i]);
}
static void band(uint32_t *px,unsigned seconds,int square_x){
 rect(px,0,BARS_H,W,H-BARS_H,0xff001040);
 rect(px,0,BARS_H,W,8,0xffffffff);
 for(int i=0;i<3;i++){unsigned p=i==0?100:i==1?10:1;digit(px,48+i*128,BARS_H+56,(seconds/p)%10,0xffff8000);}
 rect(px,square_x,BARS_H+96,96,96,0xffffffff);
}
int pin_main(int argc,char **argv) {
 (void)argc;(void)argv;
 const struct pin_abi *a=pin_abi();a->sys_loading(30000);
 static const uint64_t sizes[]={16u<<20,1u<<20,65536,4096};
 unsigned n=0;uint64_t filled=0;struct pin_bo bo;
 for(unsigned s=0;s<4;s++)for(;;) {
  int r=a->gpu_bo_create(sizes[s],0,&bo);
  if(r){pin_log("ARENADISPLAY FAIL fill create result=%d after %u BOs",r,n);return 2;}
  if(upper(&bo)){a->gpu_bo_free(bo.handle);break;}
  if(bo.offset>=ARENA2 || n==MAX_FILL){pin_log("ARENADISPLAY FAIL fill BO at %08x",bo.offset);return 3;}
  fill[n++]=bo.handle;filled+=bo.size;
 }
 struct pin_bo fb[2];
 for(int i=0;i<2;i++){
  int r=a->gpu_bo_create((uint64_t)W*H*4,PIN_BO_SCANOUT,&fb[i]);
  if(r||!upper(&fb[i])){pin_log("ARENADISPLAY FAIL scanout BO %d result=%d offset=%08x",i,r,fb[i].offset);return 4;}
  bars(fb[i].map);band(fb[i].map,0,400);
 }
 pin_log("ARENADISPLAY first arena full (%u fillers, %llu bytes); scanout offsets=%08x,%08x size=%ux%u",n,(unsigned long long)filled,fb[0].offset,fb[1].offset,W,H);
 uint64_t start=a->time_us(),vb=0,frames=0,last_log=0;int reason=0,commit_errors=0;
 while(!reason){
  uint64_t t=a->time_us()-start;unsigned seconds=(unsigned)(t/1000000);
  if(seconds>=600){reason=2;break;}
  struct pin_event ev[16];int k;
  while((k=a->event_poll(ev,16))>0)for(int i=0;i<k;i++){
   if(ev[i].type==PIN_EV_KEY_DOWN || (ev[i].type==PIN_EV_PAD_BUTTON && ev[i].value) || ev[i].type==PIN_EV_MOUSE_BUTTON)reason=1;
   if(ev[i].type==PIN_EV_QUIT_REQUEST)reason=3;
  }
  /* the square crosses the 1184 px of travel in four seconds, then returns */
  unsigned phase=(unsigned)(t/1000%8000);int x=phase<4000?(int)(phase*1184/4000):(int)((8000-phase)*1184/4000);
  struct pin_bo *b=&fb[frames&1];
  band(b->map,seconds,x);
  struct pin_plane plane={.bo_handle=b->handle,.format=PIN_FMT_XRGB8888,.pitch=W*4,.src_w=W,.src_h=H,.alpha=255,.filter=PIN_FILTER_NEAREST};
  if(a->display_commit(&plane,1,0))commit_errors++;
  a->display_wait_vsync(&vb);frames++;
  if(seconds>=last_log+30){last_log=seconds;pin_log("ARENADISPLAY running %u s frames=%llu commit_errors=%d scanout=%08x",seconds,(unsigned long long)frames,commit_errors,b->offset);}
 }
 unsigned seconds=(unsigned)((a->time_us()-start)/1000000);
 a->display_commit(NULL,0,0);a->display_wait_vsync(&vb);a->display_wait_vsync(&vb);
 for(int i=0;i<2;i++)a->gpu_bo_free(fb[i].handle);
 for(unsigned i=0;i<n;i++)a->gpu_bo_free(fill[i]);
 pin_log("ARENADISPLAY END reason=%s seconds=%u frames=%llu commit_errors=%d",reason==1?"input":reason==2?"timeout":"quit",seconds,(unsigned long long)frames,commit_errors);
 return commit_errors?5:0;
}
