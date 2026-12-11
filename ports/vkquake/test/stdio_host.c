/* SPDX-License-Identifier: GPL-2.0-or-later.
 * Worker file requests are executed by the real main pthread, not a mock
 * callback on the requesting worker. Host libc supplies the backing files.
 */
#include <pthread.h>
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "vq_native_stdio.h"
#include "vq_main_call.h"
#include <pinstant/pin_abi.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static _Thread_local uint32_t index;
static int pending,complete,finished,dispatches;
static int64_t (*callback)(void *),result;
static void *argument;
static const char *directory;
static uint32_t context_index(void){return index;}
static int main_call(int64_t (*fn)(void *),void *arg,int64_t *out){
 assert(index!=0);pthread_mutex_lock(&lock);
 while(pending)pthread_cond_wait(&changed,&lock);
 callback=fn;argument=arg;pending=1;complete=0;
 pthread_cond_broadcast(&changed);
 while(!complete)pthread_cond_wait(&changed,&lock);
 *out=result;pending=0;pthread_cond_broadcast(&changed);
 pthread_mutex_unlock(&lock);return 0;
}
static void *worker(void *arg){
 index=(uintptr_t)arg;char path[512],renamed[512];
 snprintf(path,sizeof(path),"%s/file-%u",directory,index);
 snprintf(renamed,sizeof(renamed),"%s/renamed-%u",directory,index);
 FILE *f=fopen(path,"w+");assert(f);
 assert(!setvbuf(f,NULL,_IONBF,0));
 assert(fprintf(f,"%d %.2f %s\n",123+(int)index,2.5,"native")==16);
 char large[1025];memset(large,'x',1024);large[1024]=0;
 assert(fprintf(f,"%s",large)==1024);assert(!fflush(f));
 assert(ftell(f)==1040);assert(!fseek(f,0,SEEK_SET));
 int value;float number;char word[16];
 assert(fscanf(f,"%d %f %15s",&value,&number,word)==3);
 assert(value==123+(int)index && number==2.5f && !strcmp(word,"native"));
 assert(fgetc(f)=='\n');assert(ungetc('z',f)=='z');assert(fgetc(f)=='z');
 char line[1025];assert(fgets(line,sizeof(line),f)==line);assert(!strcmp(line,large));
 assert(fgetc(f)==EOF && feof(f));clearerr(f);assert(!feof(f));
 struct stat st;assert(!stat(path,&st) && st.st_size==1040);
 assert(!fstat(fileno(f),&st) && st.st_size==1040);
 assert(!fclose(f));assert(!rename(path,renamed));
 f=fopen(renamed,"rb");assert(f);char bytes[8];assert(fread(bytes,2,4,f)==4);
 assert(!memcmp(bytes,index==1?"124 2.50":"125 2.50",8));assert(!fclose(f));
 errno=0;assert(!fopen(path,"rb") && errno==ENOENT);
 assert(!remove(renamed));
 pthread_mutex_lock(&lock);finished++;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&lock);
 return NULL;
}
int main(int argc,char **argv){
 assert(argc==2);directory=argv[1];
 struct pin_threads_api api={.abi_major=PIN_THREADS_ABI,.abi_minor=3,
  .size=sizeof(api),.context_index=context_index,.main_call=main_call};
 assert(!vq_main_init(&api));
 FILE *f=fopen("/dev/null","wb");assert(f);assert(fputs("main",f)>=0);assert(!fclose(f));
 pthread_t workers[2];for(uintptr_t i=1;i<=2;i++)assert(!pthread_create(&workers[i-1],NULL,worker,(void *)i));
 pthread_mutex_lock(&lock);
 while(finished!=2){
  while((!pending || complete) && finished!=2)pthread_cond_wait(&changed,&lock);
  if(finished==2)break;
  errno=ERANGE;result=callback(argument);assert(errno==ERANGE);
  dispatches++;complete=1;pthread_cond_broadcast(&changed);
 }
 pthread_mutex_unlock(&lock);
 for(int i=0;i<2;i++)assert(!pthread_join(workers[i],NULL));
 assert(dispatches>50);
 puts("vkQuake stdio PASS: concurrent worker requests, main dispatch, scans, binary reads, formatted writes, seek, EOF, stat, rename and errno isolation");return 0;
}
