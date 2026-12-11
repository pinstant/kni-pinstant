/* SPDX-License-Identifier: GPL-2.0-or-later. All FILE operations execute on main. */
#define VQ_STDIO_IMPLEMENTATION
#include "vq_native_stdio.h"
#include "vq_main_call.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>

struct scan_request {FILE *file;const char *format;va_list args;int error;};
static int64_t scan(void *arg) {
 struct scan_request *r=arg;int saved=errno;errno=r->error;
 int result=vfscanf(r->file,r->format,r->args);r->error=errno;errno=saved;return result;
}
int vq_fscanf(FILE *f,const char *fmt,...) {
 struct scan_request r={.file=f,.format=fmt,.error=errno};
 va_start(r.args,fmt);int64_t result=EOF;
 int rc=vq_main_invoke(scan,&r,&result);va_end(r.args);
 errno=rc?EIO:r.error;return rc?EOF:(int)result;
}
enum operation {OPEN,CLOSE,READ,WRITE,SEEK,TELL,GETC,UNGET,GETS,PUTS,PUTC,FLUSH,EOF_QUERY,ERROR_QUERY,CLEAR,BUFFER,FILENO,STAT,FSTAT,MKDIR,REMOVE,RENAME,SAME};
struct request {enum operation op;FILE *file;const char *path,*other;void *data;size_t size,count;long offset;int value,error;};
static int64_t perform(void *arg) {
 struct request *r=arg;int saved=errno;errno=r->error;int64_t result=-1;
 switch(r->op){
 case OPEN:result=(intptr_t)fopen(r->path,r->other);break;
 case CLOSE:result=fclose(r->file);break;
 case READ:result=fread(r->data,r->size,r->count,r->file);break;
 case WRITE:result=fwrite(r->data,r->size,r->count,r->file);break;
 case SEEK:result=fseek(r->file,r->offset,r->value);break;
 case TELL:result=ftell(r->file);break;
 case GETC:result=fgetc(r->file);break;
 case UNGET:result=ungetc(r->value,r->file);break;
 case GETS:result=(intptr_t)fgets(r->data,r->value,r->file);break;
 case PUTS:result=fputs(r->path,r->file);break;
 case PUTC:result=fputc(r->value,r->file);break;
 case FLUSH:result=fflush(r->file);break;
 case EOF_QUERY:result=feof(r->file);break;
 case ERROR_QUERY:result=ferror(r->file);break;
 case CLEAR:clearerr(r->file);result=0;break;
 case BUFFER:result=setvbuf(r->file,r->data,r->value,r->size);break;
 case FILENO:result=fileno(r->file);break;
 case STAT:result=stat(r->path,r->data);break;
 case FSTAT:result=fstat(r->value,r->data);break;
 case MKDIR:result=mkdir(r->path,r->value);break;
 case REMOVE:result=remove(r->path);break;
 case RENAME:result=rename(r->path,r->other);break;
 case SAME:
#ifdef PINSTANT_NATIVE
  result=pin_file_same_path(r->file,r->data);
#else
  {struct stat a,b;result=!fstat(fileno(r->file),&a) && !fstat(fileno(r->data),&b) && a.st_dev==b.st_dev && a.st_ino==b.st_ino;}
#endif
  break;
 }
 r->error=errno;errno=saved;return result;
}
static int64_t call(struct request r) {r.error=errno;int64_t result;int rc=vq_main_invoke(perform,&r,&result);if(rc){errno=EIO;return -1;}errno=r.error;return result;}
FILE *vq_fopen(const char *path,const char *mode){int64_t r=call((struct request){.op=OPEN,.path=path,.other=mode});return r==-1?NULL:(FILE *)(intptr_t)r;}
int vq_same_file(FILE *a,FILE *b){return call((struct request){.op=SAME,.file=a,.data=b})==1;}
int vq_fclose(FILE *f){return call((struct request){.op=CLOSE,.file=f});}
size_t vq_fread(void *p,size_t s,size_t n,FILE *f){int64_t r=call((struct request){.op=READ,.file=f,.data=p,.size=s,.count=n});return r<0?0:(size_t)r;}
size_t vq_fwrite(const void *p,size_t s,size_t n,FILE *f){int64_t r=call((struct request){.op=WRITE,.file=f,.data=(void *)p,.size=s,.count=n});return r<0?0:(size_t)r;}
int vq_fseek(FILE *f,long off,int how){return call((struct request){.op=SEEK,.file=f,.offset=off,.value=how});}
long vq_ftell(FILE *f){return call((struct request){.op=TELL,.file=f});}
int vq_fgetc(FILE *f){return call((struct request){.op=GETC,.file=f});}
int vq_ungetc(int c,FILE *f){return call((struct request){.op=UNGET,.file=f,.value=c});}
char *vq_fgets(char *p,int n,FILE *f){int64_t r=call((struct request){.op=GETS,.file=f,.data=p,.value=n});return r==-1?NULL:(char *)(intptr_t)r;}
int vq_fputs(const char *p,FILE *f){return call((struct request){.op=PUTS,.file=f,.path=p});}
int vq_fputc(int c,FILE *f){return call((struct request){.op=PUTC,.file=f,.value=c});}
int vq_fflush(FILE *f){return call((struct request){.op=FLUSH,.file=f});}
int vq_feof(FILE *f){return call((struct request){.op=EOF_QUERY,.file=f});}
int vq_ferror(FILE *f){return call((struct request){.op=ERROR_QUERY,.file=f});}
void vq_clearerr(FILE *f){call((struct request){.op=CLEAR,.file=f});}
int vq_setvbuf(FILE *f,char *p,int mode,size_t n){return call((struct request){.op=BUFFER,.file=f,.data=p,.value=mode,.size=n});}
int vq_fileno(FILE *f){return call((struct request){.op=FILENO,.file=f});}
int vq_stat(const char *p,struct stat *s){return call((struct request){.op=STAT,.path=p,.data=s});}
int vq_fstat(int fd,struct stat *s){return call((struct request){.op=FSTAT,.value=fd,.data=s});}
int vq_mkdir(const char *p,int mode){return call((struct request){.op=MKDIR,.path=p,.value=mode});}
int vq_remove(const char *p){return call((struct request){.op=REMOVE,.path=p});}
int vq_rename(const char *p,const char *to){return call((struct request){.op=RENAME,.path=p,.other=to});}
int vq_vfprintf(FILE *f,const char *fmt,va_list ap){va_list copy;va_copy(copy,ap);int size=vsnprintf(NULL,0,fmt,copy);va_end(copy);if(size<0)return -1;char local[512],*text=(size_t)size<sizeof(local)?local:malloc((size_t)size+1);if(!text){errno=ENOMEM;return -1;}vsnprintf(text,(size_t)size+1,fmt,ap);size_t written=vq_fwrite(text,1,size,f);if(text!=local)free(text);return written==(size_t)size?size:-1;}
int vq_fprintf(FILE *f,const char *fmt,...){va_list ap;va_start(ap,fmt);int r=vq_vfprintf(f,fmt,ap);va_end(ap);return r;}
