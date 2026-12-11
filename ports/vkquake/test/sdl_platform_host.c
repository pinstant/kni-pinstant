/* SPDX-License-Identifier: GPL-2.0-or-later. Native SDL adapter over a fake OS.
 * Verifies translation, queue accounting and surface requests, not GPU output.
 */
#include "vq_native_sdl.h"
#include "vq_main_call.h"
#include <SDL_vulkan.h>
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
static struct pin_event events[32];
static unsigned head,tail,yields;
static struct pin_pad_state pads[PIN_PAD_SLOTS];
static int paused,audio_frames,audio_closes,callbacks,opened;
static int16_t written[262144];
static int write_limit=2,write_budget=-1;
static unsigned written_samples;
static unsigned surface_w,surface_h;
static uint32_t context_index(void){return 0;}
static uint64_t current(void){return 0;}
static uint64_t clock_us(void){return 1000000;}
static int yield(void){yields++;return 0;}
static int main_call(int64_t (*fn)(void *),void *arg,int64_t *out){(void)fn;(void)arg;(void)out;abort();}
static int display_info(struct pin_display_info *d){d->width=1920;d->height=1080;d->refresh_mhz=60000;return 0;}
static int sys_info(struct pin_sys_info *s){s->cpu_count=3;return 0;}
static int open_audio(struct pin_audio_config *c){assert(c->rate==22050 && c->channels==2 && c->format==PIN_AUDIO_S16);opened=1;return 0;}
static int write_audio(const void *p,uint32_t n){assert(opened);if(!write_budget)return 0;if(n>(unsigned)write_limit)n=write_limit;if(write_budget>0 && n>(unsigned)write_budget)n=write_budget;if(write_budget>0)write_budget-=n;assert(written_samples+n*2<=SDL_arraysize(written));memcpy(written+written_samples,p,n*4);written_samples+=n*2;audio_frames+=n;return n;}
static int queued_audio(void){return audio_frames;}
static int close_audio(void){audio_closes++;opened=0;return 0;}
static const struct pin_abi api={.sys_info=sys_info,.display_info=display_info,.audio_open=open_audio,.audio_write=write_audio,.audio_queued=queued_audio,.audio_close=close_audio};
const struct pin_abi *__pin_abi=&api;
int pin_input_poll(struct pin_event *p){if(tail==head)return 0;*p=events[tail++];return 1;}
int pin_paused(void){return paused;}
void pin_yield(void){yields++;}
void pin_sleep_us(uint64_t us){(void)us;}
int pin_pad_get(int slot,struct pin_pad_state *s){if(slot<0 || slot>=PIN_PAD_SLOTS)return -1;*s=pads[slot];return 0;}
int pin_key_to_ascii(int hid,int shift){if(hid==PIN_KEY_A)return shift?'A':'a';if(hid==PIN_KEY_SPACE)return ' ';return 0;}
void vq_check_fatal(void){}
void vq_clock_lifecycle(int on,uint64_t at){(void)on;assert(at==1234000);}
const char *vq_vk_load_globals(void){return NULL;}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i,const char *name){(void)i;(void)name;return NULL;}
VkResult pin_vk_create_surface(VkInstance i,uint32_t w,uint32_t h,VkSurfaceKHR *s){assert(i==(VkInstance)(uintptr_t)1);surface_w=w;surface_h=h;*s=(VkSurfaceKHR)(uintptr_t)2;return VK_SUCCESS;}
VkResult pin_vk_resize_surface(VkInstance i,VkSurfaceKHR s,uint32_t w,uint32_t h){assert(i==(VkInstance)(uintptr_t)1 && s==(VkSurfaceKHR)(uintptr_t)2);surface_w=w;surface_h=h;return VK_SUCCESS;}
static void add(unsigned type,unsigned code,int value,int value2,unsigned device,unsigned mods){assert(head<SDL_arraysize(events));events[head++]=(struct pin_event){.type=type,.code=code,.value=value,.value2=value2,.device=device,.mods=mods,.time_us=1234000};}
static void callback(void *arg,Uint8 *p,int bytes){assert(arg==(void *)3 && bytes==8);static const Uint8 data[]={0,128,255,127,64,192,1,254};memcpy(p,data,8);callbacks++;}
static void stream_callback(void *arg,Uint8 *p,int bytes){assert(arg==(void *)3 && bytes==4096);memset(p,0,bytes);callbacks++;}
static int filter(void *arg,SDL_Event *e){assert(arg==(void *)4);return e->type!=SDL_MOUSEMOTION;}
int main(void){
 struct pin_threads_api threads={.abi_major=PIN_THREADS_ABI,.abi_minor=3,.size=sizeof(threads),.current=current,.context_index=context_index,.clock_us=clock_us,.yield=yield,.main_call=main_call};assert(!vq_main_init(&threads));
 assert(SDL_GetCPUCount()==3);SDL_DisplayMode mode;assert(!SDL_GetDesktopDisplayMode(0,&mode) && mode.w==1920 && mode.h==1080 && mode.refresh_rate==60);assert(SDL_GetDesktopDisplayMode(1,&mode)==-1);
 SDL_Window *w=SDL_CreateWindow("test",0,0,1280,720,SDL_WINDOW_VULKAN);assert(w);unsigned n=0;assert(SDL_Vulkan_GetInstanceExtensions(w,&n,NULL) && n==1);const char *names[1];assert(SDL_Vulkan_GetInstanceExtensions(w,&n,names) && !strcmp(names[0],VK_KHR_SURFACE_EXTENSION_NAME));
 VkSurfaceKHR surface;assert(SDL_Vulkan_CreateSurface(w,(VkInstance)(uintptr_t)1,&surface));assert(surface_w==1280 && surface_h==720);SDL_SetWindowSize(w,1920,1080);assert(surface_w==1920 && surface_h==1080);SDL_DestroyWindow(w);
 SDL_StartTextInput();add(PIN_EV_KEY_DOWN,PIN_KEY_A,0,0,0,PIN_MOD_SHIFT);add(PIN_EV_KEY_UP,PIN_KEY_A,0,0,0,0);SDL_Event e;
 assert(SDL_PollEvent(&e) && e.type==SDL_KEYDOWN && e.key.keysym.scancode==SDL_SCANCODE_A && e.key.keysym.sym=='a' && (e.key.keysym.mod&KMOD_SHIFT));
 assert(SDL_PollEvent(&e) && e.type==SDL_TEXTINPUT && !strcmp(e.text.text,"A"));assert(SDL_PollEvent(&e) && e.type==SDL_KEYUP);
 add(PIN_EV_MOUSE_BUTTON,1,1,0,0,0);assert(SDL_PollEvent(&e) && e.type==SDL_MOUSEBUTTONDOWN && e.button.button==SDL_BUTTON_RIGHT);assert(SDL_GetMouseState(NULL,NULL)&SDL_BUTTON_RMASK);
 add(PIN_EV_MOUSE_MOVE,0,5,-7,0,0);add(PIN_EV_MOUSE_WHEEL,0,2,-1,0,0);SDL_SetEventFilter(filter,(void *)4);assert(SDL_PollEvent(&e) && e.type==SDL_MOUSEWHEEL && e.wheel.y==2 && e.wheel.x==-1);SDL_SetEventFilter(NULL,NULL);
 add(PIN_EV_PAUSED,0,0,0,0,0);assert(SDL_PollEvent(&e) && e.type==SDL_WINDOWEVENT && e.window.event==SDL_WINDOWEVENT_FOCUS_LOST);add(PIN_EV_RESUMED,0,0,0,0,0);assert(SDL_PollEvent(&e) && e.window.event==SDL_WINDOWEVENT_FOCUS_GAINED);
 pads[2].kind=PIN_PAD_KIND_XBOXONE;pads[2].axis[PIN_PAD_AXIS_RX]=-12345;pads[2].buttons=(1u<<PIN_PAD_A)|(1u<<PIN_PAD_RB);assert(SDL_NumJoysticks()==1);SDL_GameController *pad=SDL_GameControllerOpen(0);assert(pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad))==102);assert(SDL_GameControllerGetAxis(pad,SDL_CONTROLLER_AXIS_RIGHTX)==-12345);assert(SDL_GameControllerGetButton(pad,SDL_CONTROLLER_BUTTON_A) && SDL_GameControllerGetButton(pad,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER));assert(!SDL_GameControllerGetButton(pad,SDL_CONTROLLER_BUTTON_GUIDE));assert(!SDL_GameControllerHasRumble(pad));SDL_GameControllerClose(pad);
 SDL_AudioSpec want={.freq=22050,.format=AUDIO_U8,.channels=2,.samples=4,.callback=callback,.userdata=(void *)3},got;
 assert(!SDL_OpenAudio(&want,&got) && got.silence==128 && got.size==8);SDL_PauseAudio(0);SDL_LockAudio();vq_audio_pump();assert(!callbacks);SDL_UnlockAudio();write_budget=2;vq_audio_pump();assert(callbacks==1 && written_samples==4);vq_audio_pump();assert(callbacks==1 && written_samples==4);write_budget=2;vq_audio_pump();assert(callbacks==2 && written_samples==8);
 const int16_t expected[]={-32768,0,32512,-256,-16384,16384,-32512,32256};assert(!memcmp(written,expected,sizeof(expected)));
 audio_frames=22050;vq_audio_pump();assert(callbacks==2);audio_frames=0;paused=1;vq_audio_pump();assert(callbacks==2);paused=0;SDL_PauseAudio(1);vq_audio_pump();assert(callbacks==2);SDL_CloseAudio();assert(audio_closes==1 && !opened);
 // A 100 ms render cadence must not starve a 1024-frame stream. Refill is
 // bounded and high-water calls do not generate more callbacks.
 want.format=AUDIO_S16SYS;want.samples=1024;want.callback=stream_callback;
 audio_frames=0;written_samples=0;write_limit=1024;write_budget=-1;callbacks=0;
 assert(!SDL_OpenAudio(&want,&got));SDL_PauseAudio(0);vq_audio_pump();assert(callbacks==4 && audio_frames==4096);
 for(unsigned frame=0;frame<20;frame++){
  assert(audio_frames>2205);audio_frames-=2205;int before=callbacks;vq_audio_pump();
  assert(audio_frames>=22050*3/20 && callbacks-before<=8);
  before=callbacks;vq_audio_pump();assert(callbacks==before);
 }
 SDL_CloseAudio();assert(audio_closes==2 && !opened);
 puts("vkQuake SDL platform PASS: native modes/surface resize, key/text/mouse translation, controller slot mapping, focus, U8 PCM conversion and partial audio writes");return 0;
}
