/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "quakedef.h"
#include "vq_native_stdio.h"
#include "vq_native_sdl.h"
#include "vq_native_tls.h"
#include "vq_main_call.h"
#include <pinstant/pin.h>
#include <errno.h>
qboolean isDedicated;
static int64_t print_main(void *s){pin_log_str(PIN_LOG_INFO,s);return 0;}
void Sys_Printf(const char *fmt,...){char text[2048];va_list ap;va_start(ap,fmt);vsnprintf(text,sizeof(text),fmt,ap);va_end(ap);int64_t ignored;vq_main_invoke(print_main,text,&ignored);}
// A worker fatal cannot exit from a main-call callback. Publish the message,
// then leave that worker at its next cooperative checkpoint. The main loop or
// synchronization wait observes this flag and performs the fatal OS exit.
static char fatal_message[2048];
static uint32_t fatal_pending;
static int64_t record_fatal(void *s){if(!__atomic_load_n(&fatal_pending,__ATOMIC_ACQUIRE)){snprintf(fatal_message,sizeof(fatal_message),"%s",(char *)s);__atomic_store_n(&fatal_pending,1,__ATOMIC_RELEASE);}return 0;}
void vq_check_fatal(void){if(!vq_threads()->context_index() && __atomic_load_n(&fatal_pending,__ATOMIC_ACQUIRE))pin_panic("vkQuake: %s",fatal_message);}
void Sys_Error(const char *fmt,...){char text[2048];va_list ap;va_start(ap,fmt);vsnprintf(text,sizeof(text),fmt,ap);va_end(ap);
 if(!vq_threads()->context_index())pin_panic("vkQuake: %s",text);
 int64_t ignored;vq_main_invoke(record_fatal,text,&ignored);vq_threads()->exit(1);for(;;)vq_threads()->yield();
}
extern void vq_stop_tasks(void);
void Sys_Quit(void){
 if(vq_start_workers())Sys_Error("Cannot start workers for shutdown");
 Host_Shutdown();vq_stop_tasks();
 if(vq_join_workers())Sys_Error("Worker shutdown failed");
 SDL_Quit();if(vq_tls_shutdown())pin_panic("vkQuake TLS shutdown failed");
 pin_log("VKQUAKE_ENGINE clean exit: workers joined, TLS retired");pin_exit(0);
}
static uint64_t clock_base,clock_pause,clock_paused;
static uint32_t clock_sequence;
void vq_clock_lifecycle(int paused,uint64_t time){
 __atomic_add_fetch(&clock_sequence,1,__ATOMIC_ACQ_REL);
 if(paused && !clock_pause)__atomic_store_n(&clock_pause,time,__ATOMIC_RELAXED);
 else if(!paused && clock_pause){__atomic_add_fetch(&clock_paused,time-clock_pause,__ATOMIC_RELAXED);__atomic_store_n(&clock_pause,0,__ATOMIC_RELAXED);}
 __atomic_add_fetch(&clock_sequence,1,__ATOMIC_RELEASE);
}
void Sys_Init(void){clock_base=vq_threads()->clock_us();Sys_FileInit();host_parms->basedir=".";host_parms->userdir=host_parms->basedir;}
double Sys_DoubleTime(void){
 uint32_t before,after;uint64_t now,pause,total;
 do {before=__atomic_load_n(&clock_sequence,__ATOMIC_ACQUIRE);if(before&1)continue;
  now=vq_threads()->clock_us();pause=__atomic_load_n(&clock_pause,__ATOMIC_RELAXED);total=__atomic_load_n(&clock_paused,__ATOMIC_RELAXED);
  after=__atomic_load_n(&clock_sequence,__ATOMIC_ACQUIRE);
 }while((before&1) || before!=after);
 return (double)((pause?pause:now)-clock_base-total)/1000000.0;
}
const char *Sys_ConsoleInput(void){return NULL;}
void Sys_Sleep(unsigned long ms){SDL_Delay(ms);}
void Sys_SendKeyEvents(void){vq_check_fatal();IN_Commands();IN_SendKeyEvents();}
qboolean Sys_IsStartedFromMapEditor(void){return false;}
bool Sys_PinCurrentThread(int core){(void)core;return false;}
bool Sys_IsInDebugger(void){return false;}
void Sys_DebugBreak(void){}
const char *Sys_StackTrace(void){return q_strdup("Native stack trace unavailable");}
qboolean Sys_Explore(const char *path){(void)path;return false;}
qboolean Sys_GetSteamDir(char *p,size_t n){(void)p;(void)n;return false;}
qboolean Sys_GetGOGQuakeDir(char *p,size_t n){(void)p;(void)n;return false;}
qboolean Sys_GetGOGQuakeEnhancedDir(char *p,size_t n){(void)p;(void)n;return false;}
qboolean Sys_GetEGSManifestDir(char *p,size_t n){(void)p;(void)n;return false;}
const char *Sys_GetEGSLauncherData(void){return NULL;}
qboolean Sys_GetNightdiveUserDir(char *p,size_t n,const char *steam){(void)p;(void)n;(void)steam;return false;}
FILE *Sys_fopen(const char *p,const char *mode){return vq_fopen(p,mode); /* SDK creates parent save folders. */}
int Sys_fseek(FILE *f,qfileofs_t off,int how){return vq_fseek(f,(long)off,how);}
qfileofs_t Sys_ftell(FILE *f){return vq_ftell(f);}
qboolean Sys_SameFile(FILE *a,FILE *b){return vq_same_file(a,b); /* config opens occur without intervening writes */}
int Sys_remove(const char *p){return vq_remove(p);}
int Sys_rename(const char *a,const char *b){return vq_rename(a,b);}
void Sys_mkdir(const char *p){if(vq_mkdir(p,0777) && errno!=EEXIST)Sys_Error("mkdir %s: %s",p,strerror(errno));}
int Sys_FileType(const char *p){struct stat s;if(vq_stat(p,&s))return FS_ENT_NONE;return S_ISDIR(s.st_mode)?FS_ENT_DIRECTORY:S_ISREG(s.st_mode)?FS_ENT_FILE:FS_ENT_NONE;}
void PL_SetWindowIcon(void){} /* OS supplies package artwork. */
void PL_VID_Shutdown(void){}
char *PL_GetClipboardData(void){return NULL;}

struct native_find {findfile_t base;struct native_find *next;};
struct find_request {const char *dir,*ext;};
void Sys_FindClose(findfile_t *f){struct native_find *p=(void *)f;while(p){struct native_find *next=p->next;free(p);p=next;}}
findfile_t *Sys_FindNext(findfile_t *f){if(!f)return NULL;struct native_find *p=(void *)f,*next=p->next;free(p);return next?&next->base:NULL;}
static int64_t find_main(void *arg){
 struct find_request *r=arg;struct native_find *head=NULL,**tail=&head;
 const char *dir=r->dir;int single=-1;
 if(!strncmp(dir,"game:",5)){single=PIN_ROOT_GAME;dir+=5;}else if(!strncmp(dir,"save:",5)){single=PIN_ROOT_SAVE;dir+=5;}
 while(*dir=='/' || (dir[0]=='.' && dir[1]=='/'))dir+=*dir=='/'?1:2;
 if(!strcmp(dir,"."))dir="";
 for(int pass=0;pass<(single<0?2:1);pass++){
  unsigned root=single>=0?(unsigned)single:pass?PIN_ROOT_GAME:PIN_ROOT_SAVE;
  int fd=pin_abi()->fs_open(root,dir,PIN_O_READ|PIN_O_DIRECTORY);if(fd<0)continue;
  struct pin_dirent entry;int rc;
  while((rc=pin_abi()->fs_readdir(fd,&entry))>0){
   if(!strcmp(entry.name,".") || !strcmp(entry.name,".."))continue;
   if(r->ext && *r->ext){const char *dot=strrchr(entry.name,'.');if(!dot || q_strcasecmp(dot+1,r->ext))continue;}
   int duplicate=0;for(struct native_find *p=head;p;p=p->next)if(!q_strcasecmp(p->base.name,entry.name)){duplicate=1;break;}
   if(duplicate)continue;
   struct native_find *p=calloc(1,sizeof(*p));if(!p){pin_abi()->fs_close(fd);Sys_FindClose(head?&head->base:NULL);return 0;}
   snprintf(p->base.name,sizeof(p->base.name),"%s",entry.name);p->base.attribs=entry.type==PIN_FT_DIR?FA_DIRECTORY:0;*tail=p;tail=&p->next;
  }
  pin_abi()->fs_close(fd);
 }
 return (intptr_t)head;
}
findfile_t *Sys_FindFirst(const char *dir,const char *ext){struct find_request r={dir,ext};int64_t result=0;if(vq_main_invoke(find_main,&r,&result))return NULL;return (findfile_t *)(intptr_t)result;}
