/* SPDX-License-Identifier: GPL-2.0-or-later.
 * The SDL2 subset used by pinned vkQuake, backed by native SDK services.
 * No desktop SDL library, display server, shared object loader or audio thread.
 */
#include "vq_native_sdl.h"
#include "vq_main_call.h"
#include "vq_native_stdio.h"
#include "vq_engine_vk.h"
#include <SDL_vulkan.h>
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
struct SDL_Window {int width,height;Uint32 flags;VkInstance instance;VkSurfaceKHR surface;};
struct SDL_Cursor {int unused;};
struct _SDL_Joystick {int slot;};
struct _SDL_GameController {struct _SDL_Joystick joystick;};
static _Thread_local char error_text[160];
static SDL_EventFilter event_filter;
static void *filter_data;
static SDL_Event pending_text;
static int text_active,mouse_x,mouse_y;
static Uint32 mouse_buttons;
static SDL_AudioSpec audio_spec;
static unsigned char *audio_raw;
static int16_t *audio_pcm;
static uint32_t audio_pending,audio_offset;
static int audio_open,audio_paused=1,audio_locked;
int vq_sdl_error(const char *s){snprintf(error_text,sizeof(error_text),"%s",s);return -1;}
const char *SDL_GetError(void){return error_text;}
void SDL_GetVersion(SDL_version *v){if(v)SDL_VERSION(v);}
int SDL_Init(Uint32 flags){(void)flags;return 0;}
int SDL_GetCPUCount(void){struct pin_sys_info s={.size=sizeof(s)};return !pin_abi()->sys_info(&s) && s.cpu_count?s.cpu_count:1;}
int SDL_InitSubSystem(Uint32 flags){(void)flags;return 0;}
void SDL_QuitSubSystem(Uint32 flags){if(flags&SDL_INIT_AUDIO)SDL_CloseAudio();}
void SDL_Quit(void){SDL_CloseAudio();}
void SDL_free(void *p){free(p);}
void SDL_Delay(Uint32 ms){
 const struct pin_threads_api *t=vq_threads();uint64_t end=t->clock_us()+(uint64_t)ms*1000;
 if(!t->context_index()){pin_sleep_us((uint64_t)ms*1000);return;}
 do {t->yield();}while(t->clock_us()<end);
}
static void display_mode(SDL_DisplayMode *m){struct pin_display_info d={.size=sizeof(d)};memset(m,0,sizeof(*m));
 if(pin_abi()->display_info(&d)){d.width=1920;d.height=1080;d.refresh_mhz=60000;}
 m->format=SDL_PIXELFORMAT_ARGB8888;m->w=d.width;m->h=d.height;m->refresh_rate=(d.refresh_mhz+500)/1000;
}
int SDL_GetDesktopDisplayMode(int index,SDL_DisplayMode *m){if(index || !m)return vq_sdl_error("Invalid display");display_mode(m);return 0;}
int SDL_GetCurrentDisplayMode(int i,SDL_DisplayMode *m){return SDL_GetDesktopDisplayMode(i,m);}
int SDL_GetNumDisplayModes(int i){return i?-1:1;}
int SDL_GetDisplayMode(int d,int i,SDL_DisplayMode *m){if(i)return vq_sdl_error("Invalid display mode");return SDL_GetDesktopDisplayMode(d,m);}
const char *SDL_GetCurrentVideoDriver(void){return "Pinstant Vulkan";}
SDL_Window *SDL_CreateWindow(const char *title,int x,int y,int w,int h,Uint32 flags){
 (void)title;(void)x;(void)y;if(w<1 || h<1){vq_sdl_error("Invalid window size");return NULL;}
 SDL_Window *p=calloc(1,sizeof(*p));if(!p)return NULL;p->width=w;p->height=h;
 p->flags=flags|SDL_WINDOW_SHOWN|SDL_WINDOW_INPUT_FOCUS|SDL_WINDOW_MOUSE_FOCUS;mouse_x=w/2;mouse_y=h/2;return p;
}
void SDL_DestroyWindow(SDL_Window *w){free(w);}
void SDL_GetWindowSize(SDL_Window *w,int *x,int *y){if(x)*x=w?w->width:0;if(y)*y=w?w->height:0;}
void SDL_Vulkan_GetDrawableSize(SDL_Window *w,int *x,int *y){SDL_GetWindowSize(w,x,y);}
Uint32 SDL_GetWindowFlags(SDL_Window *w){return w?w->flags:0;}
Uint32 SDL_GetWindowPixelFormat(SDL_Window *w){(void)w;return SDL_PIXELFORMAT_ARGB8888;}
int SDL_GetWindowDisplayIndex(SDL_Window *w){return w?0:-1;}
void SDL_ShowWindow(SDL_Window *w){if(w)w->flags|=SDL_WINDOW_SHOWN;}
void SDL_RaiseWindow(SDL_Window *w){(void)w;}
void SDL_SetWindowBordered(SDL_Window *w,SDL_bool b){(void)w;(void)b;}
void SDL_SetWindowPosition(SDL_Window *w,int x,int y){(void)w;(void)x;(void)y;}
void SDL_SetWindowSize(SDL_Window *w,int x,int y){if(w && x>0 && y>0){w->width=x;w->height=y;if(w->surface && pin_vk_resize_surface(w->instance,w->surface,x,y)!=VK_SUCCESS)vq_sdl_error("Surface resize failed");}}
int SDL_SetWindowFullscreen(SDL_Window *w,Uint32 flags){if(!w)return -1;w->flags=(w->flags&~SDL_WINDOW_FULLSCREEN_DESKTOP)|(flags&SDL_WINDOW_FULLSCREEN_DESKTOP);return 0;}
int SDL_SetWindowDisplayMode(SDL_Window *w,const SDL_DisplayMode *m){if(!w)return -1;if(m)SDL_SetWindowSize(w,m->w,m->h);return 0;}
int SDL_Vulkan_LoadLibrary(const char *path){if(path)return vq_sdl_error("Native Vulkan uses the static SDK driver");const char *missing=vq_vk_load_globals();return missing?vq_sdl_error(missing):0;}
void *SDL_Vulkan_GetVkGetInstanceProcAddr(void){return (void *)vkGetInstanceProcAddr;}
SDL_bool SDL_Vulkan_GetInstanceExtensions(SDL_Window *w,unsigned *count,const char **names){
 (void)w;if(!count)return SDL_FALSE;if(!names){*count=1;return SDL_TRUE;}if(*count<1){*count=1;vq_sdl_error("Extension buffer too small");return SDL_FALSE;}
 names[0]=VK_KHR_SURFACE_EXTENSION_NAME;*count=1;return SDL_TRUE;
}
SDL_bool SDL_Vulkan_CreateSurface(SDL_Window *w,VkInstance i,VkSurfaceKHR *s){if(!w || !s)return SDL_FALSE;
 if(pin_vk_create_surface(i,w->width,w->height,s)!=VK_SUCCESS){vq_sdl_error("Native Vulkan surface creation failed");return SDL_FALSE;}w->instance=i;w->surface=*s;return SDL_TRUE;}
SDL_Cursor *SDL_CreateSystemCursor(SDL_SystemCursor id){(void)id;return calloc(1,sizeof(SDL_Cursor));}
void SDL_FreeCursor(SDL_Cursor *p){free(p);}
void SDL_SetCursor(SDL_Cursor *p){(void)p;}
int SDL_SetRelativeMouseMode(SDL_bool on){(void)on;return 0;}
Uint32 SDL_GetMouseState(int *x,int *y){if(x)*x=mouse_x;if(y)*y=mouse_y;return mouse_buttons;}
void SDL_StartTextInput(void){text_active=1;}
void SDL_StopTextInput(void){text_active=0;pending_text.type=0;}
void SDL_SetEventFilter(SDL_EventFilter fn,void *data){event_filter=fn;filter_data=data;}
SDL_bool SDL_GetEventFilter(SDL_EventFilter *fn,void **data){if(fn)*fn=event_filter;if(data)*data=filter_data;return event_filter?SDL_TRUE:SDL_FALSE;}
static int connected(int slot){struct pin_pad_state s={0};return slot>=0 && slot<PIN_PAD_SLOTS && !pin_pad_get(slot,&s) && s.kind;}
static int slot_for_index(int index){for(int s=0;s<PIN_PAD_SLOTS;s++)if(connected(s) && index--==0)return s;return -1;}
static SDL_Keycode keycode(unsigned hid){int c=pin_key_to_ascii(hid,0);if(hid==PIN_KEY_ENTER)return SDLK_RETURN;return c?c:SDL_SCANCODE_TO_KEYCODE(hid);}
int SDL_PollEvent(SDL_Event *e){
 if(!e)return 0;vq_audio_pump();
 if(pending_text.type){*e=pending_text;pending_text.type=0;return 1;}
 struct pin_event p;
 while(pin_input_poll(&p)){
  memset(e,0,sizeof(*e));e->common.timestamp=p.time_us/1000;
  switch(p.type){
  case PIN_EV_KEY_DOWN:case PIN_EV_KEY_UP:
   if(p.code>=SDL_NUM_SCANCODES)continue;e->type=p.type==PIN_EV_KEY_DOWN?SDL_KEYDOWN:SDL_KEYUP;
   e->key.state=p.type==PIN_EV_KEY_DOWN?SDL_PRESSED:SDL_RELEASED;e->key.repeat=p.value!=0;
   e->key.keysym.scancode=(SDL_Scancode)p.code;e->key.keysym.sym=keycode(p.code);
   e->key.keysym.mod=((p.mods&PIN_MOD_SHIFT)?KMOD_SHIFT:0)|((p.mods&PIN_MOD_CTRL)?KMOD_CTRL:0)|((p.mods&PIN_MOD_ALT)?KMOD_ALT:0)|((p.mods&PIN_MOD_GUI)?KMOD_GUI:0);
   if(text_active && p.type==PIN_EV_KEY_DOWN && !(p.mods&(PIN_MOD_CTRL|PIN_MOD_ALT|PIN_MOD_GUI))){int c=pin_key_to_ascii(p.code,!!(p.mods&PIN_MOD_SHIFT));if(c>=32 && c<127){pending_text.type=SDL_TEXTINPUT;pending_text.text.text[0]=c;pending_text.text.text[1]=0;}}
   break;
  case PIN_EV_MOUSE_MOVE:
   mouse_x+=p.value;mouse_y+=p.value2;e->type=SDL_MOUSEMOTION;e->motion.x=mouse_x;e->motion.y=mouse_y;e->motion.xrel=p.value;e->motion.yrel=p.value2;break;
  case PIN_EV_MOUSE_BUTTON:{static const int map[]={SDL_BUTTON_LEFT,SDL_BUTTON_RIGHT,SDL_BUTTON_MIDDLE,SDL_BUTTON_X1,SDL_BUTTON_X2};if(p.code>=SDL_arraysize(map))continue;int b=map[p.code];if(p.value)mouse_buttons|=SDL_BUTTON(b);else mouse_buttons&=~SDL_BUTTON(b);
   e->type=p.value?SDL_MOUSEBUTTONDOWN:SDL_MOUSEBUTTONUP;e->button.button=b;e->button.state=p.value?SDL_PRESSED:SDL_RELEASED;e->button.x=mouse_x;e->button.y=mouse_y;break;}
  case PIN_EV_MOUSE_WHEEL:e->type=SDL_MOUSEWHEEL;e->wheel.y=p.value;e->wheel.x=p.value2;break;
  case PIN_EV_DEVICE_ADDED:case PIN_EV_DEVICE_REMOVED:
   if(p.device<1 || p.device>PIN_PAD_SLOTS)continue;e->type=p.type==PIN_EV_DEVICE_ADDED?SDL_CONTROLLERDEVICEADDED:SDL_CONTROLLERDEVICEREMOVED;
   if(p.type==PIN_EV_DEVICE_REMOVED)e->cdevice.which=100+p.device-1;
   else {int dense=0;for(int s=0;s<p.device-1;s++)if(connected(s))dense++;e->cdevice.which=dense;}break;
  case PIN_EV_PAUSED:case PIN_EV_RESUMED:vq_clock_lifecycle(p.type==PIN_EV_PAUSED,p.time_us);e->type=SDL_WINDOWEVENT;e->window.event=p.type==PIN_EV_PAUSED?SDL_WINDOWEVENT_FOCUS_LOST:SDL_WINDOWEVENT_FOCUS_GAINED;break;
  case PIN_EV_QUIT_REQUEST:case PIN_EV_CARD_REMOVED:e->type=SDL_QUIT;break;
  default:continue;
  }
  if(!event_filter || event_filter(filter_data,e))return 1;
 }
 pin_yield();vq_check_fatal();return 0;
}
const char *SDL_GetScancodeName(SDL_Scancode s){static char text[32];int c=pin_key_to_ascii(s,0);if(c>=32){text[0]=c;text[1]=0;}else snprintf(text,sizeof(text),"Key %u",(unsigned)s);return text;}
const char *SDL_GetKeyName(SDL_Keycode k){static char text[32];if(k>=32 && k<127){text[0]=k;text[1]=0;}else snprintf(text,sizeof(text),"Key %u",(unsigned)k);return text;}
int SDL_NumJoysticks(void){int n=0;for(int s=0;s<PIN_PAD_SLOTS;s++)if(connected(s))n++;return n;}
SDL_bool SDL_IsGameController(int i){return slot_for_index(i)>=0?SDL_TRUE:SDL_FALSE;}
const char *SDL_GameControllerNameForIndex(int i){return slot_for_index(i)>=0?"Pinstant controller":NULL;}
const char *SDL_JoystickNameForIndex(int i){return SDL_GameControllerNameForIndex(i);}
SDL_GameController *SDL_GameControllerOpen(int i){int s=slot_for_index(i);if(s<0)return NULL;SDL_GameController *p=malloc(sizeof(*p));if(p)p->joystick.slot=s;return p;}
void SDL_GameControllerClose(SDL_GameController *p){free(p);}
SDL_Joystick *SDL_GameControllerGetJoystick(SDL_GameController *p){return p?&p->joystick:NULL;}
SDL_JoystickID SDL_JoystickInstanceID(SDL_Joystick *p){return p?100+p->slot:-1;}
Sint16 SDL_GameControllerGetAxis(SDL_GameController *p,SDL_GameControllerAxis axis){struct pin_pad_state s={0};return p && axis>=0 && axis<PIN_PAD_AXES && !pin_pad_get(p->joystick.slot,&s)?s.axis[axis]:0;}
Uint8 SDL_GameControllerGetButton(SDL_GameController *p,SDL_GameControllerButton b){
 static const int map[]={PIN_PAD_A,PIN_PAD_B,PIN_PAD_X,PIN_PAD_Y,PIN_PAD_BACK,-1,PIN_PAD_START,PIN_PAD_LS,PIN_PAD_RS,PIN_PAD_LB,PIN_PAD_RB,PIN_PAD_UP,PIN_PAD_DOWN,PIN_PAD_LEFT,PIN_PAD_RIGHT,PIN_PAD_MISC};
 struct pin_pad_state s={0};return p && b>=0 && (unsigned)b<SDL_arraysize(map) && map[b]>=0 && !pin_pad_get(p->joystick.slot,&s)?!!(s.buttons&(1u<<map[b])):0;
}
SDL_bool SDL_GameControllerHasRumble(SDL_GameController *p){(void)p;return SDL_FALSE;}
int SDL_GameControllerRumble(SDL_GameController *p,Uint16 a,Uint16 b,Uint32 ms){(void)p;(void)a;(void)b;(void)ms;return vq_sdl_error("Rumble unavailable in native SDK");}
SDL_bool SDL_GameControllerHasSensor(SDL_GameController *p,SDL_SensorType t){(void)p;(void)t;return SDL_FALSE;}
int SDL_GameControllerSetSensorEnabled(SDL_GameController *p,SDL_SensorType t,SDL_bool on){(void)p;(void)t;(void)on;return vq_sdl_error("Controller sensors unavailable");}
int SDL_GameControllerAddMappingsFromRW(SDL_RWops *rw,int close){if(rw && close)SDL_RWclose(rw);return 0; /* Kernel already normalizes controller layouts. */}
char *SDL_GetPrefPath(const char *org,const char *app){(void)org;(void)app;return strdup("./");}
SDL_Locale *SDL_GetPreferredLocales(void){SDL_Locale *p=calloc(2,sizeof(*p));if(p){p[0].language="en";p[0].country="GB";}return p;}
int SDL_SetClipboardText(const char *s){(void)s;return vq_sdl_error("Clipboard unavailable");}
void SDL_UnloadObject(void *p){(void)p;}
static FILE *rw_file(SDL_RWops *rw){return rw?rw->hidden.unknown.data1:NULL;}
Sint64 SDL_RWsize(SDL_RWops *rw){FILE *f=rw_file(rw);if(!f)return -1;long old=ftell(f);if(old<0 || fseek(f,0,SEEK_END))return -1;long n=ftell(f);if(fseek(f,old,SEEK_SET))return -1;return n;}
Sint64 SDL_RWseek(SDL_RWops *rw,Sint64 off,int how){FILE *f=rw_file(rw);return f && !fseek(f,(long)off,how)?ftell(f):-1;}
size_t SDL_RWread(SDL_RWops *rw,void *p,size_t s,size_t n){FILE *f=rw_file(rw);return f?fread(p,s,n,f):0;}
int SDL_RWclose(SDL_RWops *rw){if(!rw)return -1;int rc=fclose(rw_file(rw));free(rw);return rc;}
SDL_RWops *SDL_RWFromFile(const char *path,const char *mode){FILE *f=fopen(path,mode);if(!f)return NULL;SDL_RWops *p=calloc(1,sizeof(*p));if(!p){fclose(f);return NULL;}p->type=SDL_RWOPS_UNKNOWN;p->hidden.unknown.data1=f;p->size=SDL_RWsize;p->seek=SDL_RWseek;p->read=SDL_RWread;p->close=SDL_RWclose;return p;}
int SDL_OpenAudio(SDL_AudioSpec *want,SDL_AudioSpec *got){
 if(!want || !want->callback || want->freq<4000 || want->freq>192000 || (want->channels!=1 && want->channels!=2) || !want->samples || (want->format!=AUDIO_S16SYS && want->format!=AUDIO_U8))return vq_sdl_error("Unsupported native audio format");
 SDL_CloseAudio();struct pin_audio_config c={.rate=want->freq,.channels=want->channels,.format=PIN_AUDIO_S16,.buffer_frames=16384};
 if(pin_abi()->audio_open(&c) || c.rate!=(unsigned)want->freq || c.channels!=want->channels){pin_abi()->audio_close();return vq_sdl_error("Native PCM device unavailable");}
 audio_open=1;audio_spec=(SDL_AudioSpec){.freq=want->freq,.format=want->format,.channels=want->channels,.samples=want->samples,.callback=want->callback,.userdata=want->userdata,.silence=want->format==AUDIO_U8?128:0};
 size_t samples=(size_t)want->samples*want->channels;audio_spec.size=samples*(want->format==AUDIO_U8?1:2);
 audio_raw=malloc(samples*(want->format==AUDIO_U8?1:2));audio_pcm=malloc(samples*2);
 if(!audio_raw || !audio_pcm){SDL_CloseAudio();return vq_sdl_error("Audio allocation failed");}
 audio_open=1;audio_paused=1;if(got)*got=audio_spec;return 0;
}
void SDL_CloseAudio(void){if(audio_open || audio_raw || audio_pcm)pin_abi()->audio_close();audio_open=0;free(audio_raw);free(audio_pcm);audio_raw=NULL;audio_pcm=NULL;audio_pending=audio_offset=0;audio_locked=0;}
void SDL_PauseAudio(int pause){audio_paused=!!pause;}
void SDL_LockAudio(void){audio_locked++;}
void SDL_UnlockAudio(void){if(audio_locked)audio_locked--;}
const char *SDL_GetCurrentAudioDriver(void){return "Pinstant PCM";}
const char *SDL_GetAudioDeviceName(int i,int capture){return i==0 && !capture?"HDMI":NULL;}
void vq_audio_pump(void){
 if(!audio_open || audio_paused || audio_locked || pin_paused())return;
 // Callbacks run on main. Keep enough PCM queued to bridge a slow render
 // frame, but bound refill work and retain unwritten samples on backpressure.
 const int target=audio_spec.freq*3/20;
 for(unsigned batch=0;batch<8;batch++){
  int queued=pin_abi()->audio_queued();if(queued<0 || queued>=target)return;
  if(!audio_pending){unsigned count=audio_spec.samples*audio_spec.channels;
   memset(audio_raw,audio_spec.format==AUDIO_U8?128:0,count*(audio_spec.format==AUDIO_U8?1:2));
   audio_spec.callback(audio_spec.userdata,audio_raw,count*(audio_spec.format==AUDIO_U8?1:2));
   if(audio_spec.format==AUDIO_U8)for(unsigned i=0;i<count;i++)audio_pcm[i]=((int)audio_raw[i]-128)*256;
   else memcpy(audio_pcm,audio_raw,count*2);audio_pending=audio_spec.samples;audio_offset=0;
  }
  int n=pin_abi()->audio_write(audio_pcm+audio_offset*audio_spec.channels,audio_pending);
  if(n<=0 || (unsigned)n>audio_pending)return;
  audio_pending-=n;audio_offset+=n;
 }
}
