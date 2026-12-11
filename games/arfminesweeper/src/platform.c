/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include "GLFW/glfw3.h"
#include "game.h"
#include "port.h"
#include "mines_shaders.h"
#include "mines_font.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
struct GLFWwindow {int width,height,closed;GLFWmousebuttonfun mouse;};
static struct GLFWwindow window={1280,720,0,NULL};
static unsigned seed=1,frames,frame_limit,selection_x,selection_y,difficulty;
static uint64_t start_time,pause_time,overlay_time,end_time,paused_us,next_move;
static int paused,overlay,started,axis[2],held[4],pointer_enabled,qa;
static int mouse_x=640,mouse_y=360;
static const int sizes[]={9,16,24},mines[]={10,40,99};
static void layout(float *x,float *y,float *tile) {
    float size=(float)gameGetSize();
    float available_w=(float)window.width-376,available_h=(float)window.height-192;
    *tile=(float)(int)((available_w<available_h?available_w:available_h)/size);
    *x=48+(available_w-*tile*size)*.5f;*y=128+(available_h-*tile*size)*.5f;
}
unsigned pinstant_game_seed(void) {return seed++;}
void mines_stage(const char *name) {
    pin_log("MINES loading %s at %llu us",name,(unsigned long long)pin_time_us());
    if(PIN_ABI_HAS(pin_abi(),sys_loading) && pin_abi()->sys_loading)pin_abi()->sys_loading(30000);
}
static void reset(unsigned level) {
    if(level>2)level=0;difficulty=level;
    gameDestroy();if(gameInit(sizes[level],mines[level]))pin_panic("Mines: board allocation failed");
    selection_x=selection_y=0;started=paused=0;start_time=pause_time=paused_us=end_time=0;
    pin_log("MINES new field %dx%d mines %d",sizes[level],sizes[level],mines[level]);
    if(qa) {
        const int *b=gameGetBoard();int n=gameGetSize();
        for(int i=0;i<n*n;i++)if(!CHECK_MINE(b[i])){pin_log("MINES_TEST safe %d %d",i%n,i/n);break;}
    }
}
void mines_setup(const char *args) {
    const char *p=strstr(args,"seed=");
    seed=p?(unsigned)strtoul(p+5,NULL,10):(unsigned)(pin_time_us()^UINT32_C(0xa91345f7));
    p=strstr(args,"test_frames=");if(p)frame_limit=(unsigned)strtoul(p+12,NULL,10);
    qa=strstr(args,"test=1")!=NULL;reset(0);
}
static void pause_toggle(void) {
    if(!started || gameGetState()!=STATE_GOING)return;
    if(!paused){paused=1;pause_time=pin_time_us();}
    else {paused=0;paused_us+=pin_time_us()-pause_time;}
}
static void act(int flag) {
    if(paused || overlay || gameGetState()!=STATE_GOING)return;
    if(!started && !flag){started=1;start_time=pin_time_us();}
    int x=(int)selection_x,y=(int)selection_y;
    if(flag)gameFlagCell(x,y);else gameClearCell(x,y);
    if(gameGetState()!=STATE_GOING)end_time=pin_time_us();
    pin_log("MINES %s %d %d state %d",flag?"flag":"reveal",x,y,gameGetState());
}
void mines_mouse(int button,int action) {
    if(action!=GLFW_RELEASE)return;
    float x,y,t;layout(&x,&y,&t);
    int ix=(int)(((float)mouse_x-x)/t),iy=(int)(((float)mouse_y-y)/t),n=gameGetSize();
    if(mouse_x<x || mouse_y<y || ix<0 || iy<0 || ix>=n || iy>=n)return;
    selection_x=(unsigned)ix;selection_y=(unsigned)iy;act(button==GLFW_MOUSE_BUTTON_RIGHT);
}
static void move(int dx,int dy) {
    int n=gameGetSize();int x=(int)selection_x+dx,y=(int)selection_y+dy;
    if(x<0)x=0;if(x>=n)x=n-1;if(y<0)y=0;if(y>=n)y=n-1;
    selection_x=(unsigned)x;selection_y=(unsigned)y;
}
static void button(unsigned code,int down,int pad) {
    int d=-1;
    if(pad) {
        if(code==PIN_PAD_LEFT)d=0;if(code==PIN_PAD_RIGHT)d=1;if(code==PIN_PAD_UP)d=2;if(code==PIN_PAD_DOWN)d=3;
        if(down) {
            if(code==PIN_PAD_A)act(0);if(code==PIN_PAD_B)act(1);
            if(code==PIN_PAD_X)reset(difficulty);if(code==PIN_PAD_Y)reset((difficulty+1)%3);
            if(code==PIN_PAD_START)pause_toggle();if(code==PIN_PAD_BACK)window.closed=1;
        }
    } else {
        if(code==80)d=0;if(code==79)d=1;if(code==82)d=2;if(code==81)d=3;
        if(down) {
            if(code==40)act(0);if(code==44)act(1);if(code==21)reset(difficulty);
            if(code==19)pause_toggle();if(code>=30 && code<=32)reset(code-30);
            if(code==41)window.closed=1;
        }
    }
    if(d>=0) {
        held[d]=down;
        if(down){move(d==0?-1:d==1?1:0,d==2?-1:d==3?1:0);next_move=pin_time_us()+240000;}
    }
}
int glfwInit(void) {
    mines_load_vulkan();
    if(PIN_ABI_HAS(pin_abi(),pointer_show) && !pin_abi()->pointer_show(PIN_POINTER_ON))pointer_enabled=1;
    return 1;
}
void glfwWindowHint(int a,int b){(void)a;(void)b;}
GLFWwindow *glfwCreateWindow(int w,int h,const char *title,void *monitor,void *share) {
    (void)title;(void)monitor;(void)share;window.width=w;window.height=h;return &window;
}
void glfwSetMouseButtonCallback(GLFWwindow *w,GLFWmousebuttonfun callback){w->mouse=callback;}
void glfwGetCursorPos(GLFWwindow *w,double *x,double *y){(void)w;*x=mouse_x;*y=mouse_y;}
void glfwGetFramebufferSize(GLFWwindow *w,int *width,int *height){*width=w->width;*height=w->height;}
const char **glfwGetRequiredInstanceExtensions(uint32_t *count) {
    static const char *extensions[]={VK_KHR_SURFACE_EXTENSION_NAME};*count=1;return extensions;
}
VkResult glfwCreateWindowSurface(VkInstance i,GLFWwindow *w,const VkAllocationCallbacks *a,VkSurfaceKHR *out) {
    (void)a;return pin_vk_create_surface(i,(uint32_t)w->width,(uint32_t)w->height,out);
}
void glfwPollEvents(void) {
    struct pin_event events[32];int count;
    while((count=pin_abi()->event_poll(events,32))>0)for(int i=0;i<count;i++) {
        struct pin_event *e=&events[i];
        if(e->type==PIN_EV_QUIT_REQUEST)window.closed=1;
        if(e->type==PIN_EV_KEY_DOWN && !e->value)button(e->code,1,0);
        if(e->type==PIN_EV_KEY_UP)button(e->code,0,0);
        if(e->type==PIN_EV_PAD_BUTTON)button(e->code,e->value!=0,1);
        if(e->type==PIN_EV_PAD_AXIS && e->code<2)axis[e->code]=e->value;
        if(e->type==PIN_EV_PAUSED){overlay=1;overlay_time=pin_time_us();}
        if(e->type==PIN_EV_RESUMED){if(overlay && started && !paused)paused_us+=pin_time_us()-overlay_time;overlay=0;memset(held,0,sizeof(held));memset(axis,0,sizeof(axis));}
        if(e->type==PIN_EV_MOUSE_MOVE) {
            struct pin_pointer_state pointer;
            if(pointer_enabled && !pin_abi()->pointer_get(&pointer)) {
                struct pin_display_info display={.size=sizeof(display)};
                if(!pin_abi()->display_info(&display) && display.width && display.height) {
                    mouse_x=pointer.x*window.width/(int)display.width;mouse_y=pointer.y*window.height/(int)display.height;
                }
            } else {mouse_x+=e->value;mouse_y+=e->value2;}
            float x,y,t;layout(&x,&y,&t);int ix=(int)(((float)mouse_x-x)/t),iy=(int)(((float)mouse_y-y)/t);
            if(mouse_x>=x && mouse_y>=y && ix>=0 && iy>=0 && ix<gameGetSize() && iy<gameGetSize()){selection_x=(unsigned)ix;selection_y=(unsigned)iy;}
        }
        if(e->type==PIN_EV_MOUSE_BUTTON && !e->value && e->code<2 && window.mouse)window.mouse(&window,e->code,GLFW_RELEASE,0);
    }
    uint64_t now=pin_time_us();
    int dx=held[1]-held[0],dy=held[3]-held[2];
    if(!dx)dx=axis[0]>14000?1:axis[0]<-14000?-1:0;
    if(!dy)dy=axis[1]>14000?1:axis[1]<-14000?-1:0;
    if((dx || dy) && now>=next_move){move(dx,dy);next_move=now+130000;}
}
int glfwWindowShouldClose(GLFWwindow *w){return w->closed;}
void glfwDestroyWindow(GLFWwindow *w){(void)w;}
void glfwTerminate(void){if(pointer_enabled)pin_abi()->pointer_show(PIN_POINTER_OFF);}
void mines_before_frame(struct mines_push *p,void *mapped) {
    const int *board=gameGetBoard();unsigned size=(unsigned)gameGetSize();uint32_t *gpu=mapped;
    memcpy(gpu+1024,mines_font,sizeof(mines_font));
    for(unsigned y=0;y<size;y++)for(unsigned x=0;x<size;x++)gpu[y*size+x]=(uint32_t)board[y*size+x]|((uint32_t)gameGetSurroundingMines((int)x,(int)y)<<8);
    uint64_t end=end_time?end_time:paused?pause_time:overlay?overlay_time:pin_time_us();
    uint32_t seconds=started?(uint32_t)((end-start_time-paused_us)/1000000):0;
    *p=(struct mines_push){(float)window.width,(float)window.height,size,(uint32_t)gameGetState(),selection_y*size+selection_x,gameGetFlagsLeft(),seconds,(uint32_t)(paused || overlay)};
}
void mines_after_frame(void) {
    if(!frames && PIN_ABI_HAS(pin_abi(),sys_loading) && pin_abi()->sys_loading)pin_abi()->sys_loading(0);
    frames++;if(frames==1 || !(frames%120))pin_log("MINES frame %u state %d flags %d",frames,gameGetState(),gameGetFlagsLeft());
    if(frame_limit && frames>=frame_limit)window.closed=1;
}
size_t mines_shader(const char *path,char **out) {
    const void *data;size_t size;
    if(strstr(path,"vs.spv")){data=mines_vert_spv;size=sizeof(mines_vert_spv);}else{data=mines_frag_spv;size=sizeof(mines_frag_spv);}
    *out=malloc(size);if(!*out)pin_panic("Mines shader allocation");memcpy(*out,data,size);return size;
}
