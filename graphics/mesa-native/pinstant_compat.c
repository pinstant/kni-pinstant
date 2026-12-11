/* SPDX-License-Identifier: MIT
 * libc ABI adapters for statically linked Mesa objects. Disabled Linux-only
 * features fail explicitly; no Linux dynamic loader or device files exist.
 */
/* These wrappers call the underlying SDK functions. Header fortification
 * would redirect them back into the wrappers and recurse indefinitely. */
#undef _FORTIFY_SOURCE
#define _FORTIFY_SOURCE 0
#define _GNU_SOURCE
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <dlfcn.h>
#include <link.h>
#include <fenv.h>
#include <pinstant/pin.h>
#include <pinstant/pin_threads.h>

uintptr_t __stack_chk_guard=UINT64_C(0x71f03c8a95b6de00);
char *program_invocation_name="pinstant-native-vulkan";
extern const struct pin_threads_api *pinstant_runtime_threads(void);
static void fatal(const char *reason) __attribute__((noreturn));
static int64_t report_fatal(void *reason) {
   pin_log("Mesa runtime fatal: %s",(const char *)reason);
   return 0;
}
static void fatal(const char *reason) {
   const struct pin_threads_api *t=pinstant_runtime_threads();
   if (t && t->current()) {
      // Report through main before fault retirement. Exiting from this
      // callback would violate main_call's lifecycle contract.
      int64_t ignored;t->main_call(report_fatal,(void *)reason,&ignored);
      __builtin_trap(); // worker faults use OS retirement/reset policy
   }
   pin_panic("Mesa runtime: %s",reason);
}
void __assert_fail(const char *expr,const char *file,unsigned line,const char *function) {
   char text[512];snprintf(text,sizeof(text),"assertion %s (%s:%u %s)",expr,file,line,function);fatal(text);
}
void __stack_chk_fail(void) { fatal("stack guard failure"); }
void __chk_fail(void) { fatal("buffer bound failure"); }
void *__memcpy_chk(void *dst,const void *src,size_t n,size_t capacity) {
   if (n>capacity) __chk_fail();
   return memcpy(dst,src,n);
}
int __vsnprintf_chk(char *dst,size_t n,int flag,size_t capacity,const char *fmt,va_list ap) {
   (void)flag;if(n>capacity) __chk_fail();return vsnprintf(dst,n,fmt,ap);
}
int __snprintf_chk(char *dst,size_t n,int flag,size_t capacity,const char *fmt,...) {
   va_list ap;va_start(ap,fmt);int r=__vsnprintf_chk(dst,n,flag,capacity,fmt,ap);va_end(ap);return r;
}
int __sprintf_chk(char *dst,int flag,size_t capacity,const char *fmt,...) {
   (void)flag;va_list ap;va_start(ap,fmt);int r=vsnprintf(dst,capacity,fmt,ap);va_end(ap);
   if (r>=0 && (size_t)r>=capacity) __chk_fail();
   return r;
}
int __vfprintf_chk(FILE *f,int flag,const char *fmt,va_list ap) { (void)flag;return vfprintf(f,fmt,ap); }
int __fprintf_chk(FILE *f,int flag,const char *fmt,...) {
   va_list ap;va_start(ap,fmt);int r=__vfprintf_chk(f,flag,fmt,ap);va_end(ap);return r;
}
int __printf_chk(int flag,const char *fmt,...) {
   (void)flag;va_list ap;va_start(ap,fmt);int r=vprintf(fmt,ap);va_end(ap);return r;
}
int __vasprintf_chk(char **out,int flag,const char *fmt,va_list ap) {
   (void)flag;va_list copy;va_copy(copy,ap);int n=vsnprintf(NULL,0,fmt,copy);va_end(copy);
   if(n<0) return -1;
   char *s=malloc((size_t)n+1);if(!s) { errno=ENOMEM;return -1; }
   int r=vsnprintf(s,(size_t)n+1,fmt,ap);if(r<0) { free(s);return -1; }*out=s;return r;
}
int __asprintf_chk(char **out,int flag,const char *fmt,...) {
   va_list ap;va_start(ap,fmt);int r=__vasprintf_chk(out,flag,fmt,ap);va_end(ap);return r;
}
void __syslog_chk(int priority,int flag,const char *fmt,...) {
   (void)priority;(void)flag;va_list ap;va_start(ap,fmt);char s[1024];vsnprintf(s,sizeof(s),fmt,ap);va_end(ap);
   fprintf(stderr,"%s\n",s);
}
void openlog(const char *ident,int flags,int facility) { (void)ident;(void)flags;(void)facility; }
char *secure_getenv(const char *name) { return getenv(name); } // no elevated-credential mode

static unsigned short ctype_bits[384];
static int uppercase[384];
static const unsigned short *ctype_pointer=ctype_bits+128;
static const int *uppercase_pointer=uppercase+128;
void pinstant_compat_init(void) {
   for(int i=-128;i<256;i++) {
      int c=i<0 ? i+256 : i;
      int upper=c>='A'&&c<='Z',lower=c>='a'&&c<='z',digit=c>='0'&&c<='9';
      int alpha=upper||lower,space=c==' '||(c>='\t'&&c<='\r');
      int graph=c>=33&&c<=126,print=c>=32&&c<=126;
      unsigned bits=(upper?0x100:0)|(lower?0x200:0)|(alpha?0x400:0)|(digit?0x800:0)|
         ((digit||(c>='A'&&c<='F')||(c>='a'&&c<='f'))?0x1000:0)|
         (space?0x2000:0)|(print?0x4000:0)|(graph?0x8000:0)|
         ((c==' '||c=='\t')?1:0)|((c<32||c==127)?2:0)|((graph&&!alpha&&!digit)?4:0)|((alpha||digit)?8:0);
      ctype_bits[i+128]=(unsigned short)bits;uppercase[i+128]=lower ? c-32 : c;
   }
   ctype_bits[127]=0;uppercase[127]=-1;
}
const unsigned short **__ctype_b_loc(void) { return &ctype_pointer; }
const int **__ctype_toupper_loc(void) { return &uppercase_pointer; }

ssize_t __getdelim(char **line,size_t *capacity,int delimiter,FILE *file) {
   if(!line||!capacity||!file) { errno=EINVAL;return -1; }
   if(!*line || !*capacity) {
      char *p=realloc(*line,128);if(!p) return -1;*line=p;*capacity=128;
   }
   size_t count=0;int c;
   while((c=fgetc(file))!=EOF) {
      if(count+1>=*capacity) {
         if(*capacity>SIZE_MAX/2) { errno=ENOMEM;return -1; }
         size_t size=*capacity*2;char *p=realloc(*line,size);if(!p) return -1;*line=p;*capacity=size;
      }
      (*line)[count++]=(char)c;if(c==delimiter) break;
   }
   (*line)[count]=0;return count ? (ssize_t)count : -1;
}
FILE *fopen64(const char *path,const char *mode) { return fopen(path,mode); }
off64_t lseek64(int fd,off64_t offset,int whence) { return lseek(fd,offset,whence); }
int open64(const char *path,int flags,...) {
   mode_t mode=0;
   if(flags&O_CREAT) { va_list ap;va_start(ap,flags);mode=va_arg(ap,unsigned);va_end(ap); }
   return open(path,flags,mode);
}
struct sdk_stat { unsigned long dev,ino;unsigned mode,nlink,uid,gid;long size,blksize,blocks,atime,mtime,ctime; };
extern int sdk_fstat(int,struct sdk_stat *) __asm__("fstat");
int fstat64(int fd,struct stat64 *out) {
   struct sdk_stat s;if(sdk_fstat(fd,&s)) return -1;
   memset(out,0,sizeof(*out));out->st_dev=s.dev;out->st_ino=s.ino;out->st_mode=s.mode;
   out->st_nlink=s.nlink;out->st_size=s.size;out->st_blksize=s.blksize;out->st_blocks=s.blocks;
   out->st_atim.tv_sec=s.atime;out->st_mtim.tv_sec=s.mtime;out->st_ctim.tv_sec=s.ctime;return 0;
}
int fcntl64(int fd,int op,...) { (void)fd;(void)op;errno=ENOTSUP;return -1; }
int ioctl(int fd,unsigned long op,...) { (void)fd;(void)op;errno=ENOTTY;return -1; }
int kill(pid_t pid,int signal) { (void)pid;(void)signal;errno=ENOTSUP;return -1; }
ssize_t readlink(const char *path,char *buf,size_t n) { (void)path;(void)buf;(void)n;errno=ENOENT;return -1; }
char *realpath(const char *path,char *out) { (void)path;(void)out;errno=ENOTSUP;return NULL; }
int mkstemps64(char *pattern,int suffix) { (void)pattern;(void)suffix;errno=ENOTSUP;return -1; }
FILE *open_memstream(char **out,size_t *size) { (void)out;(void)size;errno=ENOTSUP;return NULL; }
int dladdr(const void *addr,Dl_info *info) { (void)addr;(void)info;return 0; }
int dl_iterate_phdr(int (*callback)(struct dl_phdr_info *,size_t,void *),void *arg) {
   (void)callback;(void)arg;return 0; // static native runtime has no dynamic modules
}

static void swap(unsigned char *a,unsigned char *b,size_t size) {
   for(size_t i=0;i<size;i++) { unsigned char x=a[i];a[i]=b[i];b[i]=x; }
}
static void sift(unsigned char *base,size_t root,size_t n,size_t size,
                 int (*compare)(const void *,const void *,void *),void *arg) {
   while(root<n/2) {
      size_t child=root*2+1;
      if(child+1<n && compare(base+child*size,base+(child+1)*size,arg)<0) child++;
      if(compare(base+root*size,base+child*size,arg)>=0) break;
      swap(base+root*size,base+child*size,size);root=child;
   }
}
void qsort_r(void *data,size_t n,size_t size,int (*compare)(const void *,const void *,void *),void *arg) {
   if(n<2 || !size || n>SIZE_MAX/size) return;
   unsigned char *base=data;
   for(size_t i=n/2;i>0;i--) sift(base,i-1,n,size,compare,arg);
   for(size_t end=n-1;end>0;end--) { swap(base,base+end*size,size);sift(base,0,end,size,compare,arg); }
}

#if defined(__aarch64__)
int fegetexcept(void) { uint64_t v;__asm__ volatile("mrs %0, fpcr":"=r"(v));return (v>>8)&FE_ALL_EXCEPT; }
int feholdexcept(fenv_t *env) {
   uint64_t control,status;__asm__ volatile("mrs %0, fpcr; mrs %1, fpsr":"=r"(control),"=r"(status));
   env->__fpcr=(unsigned)control;env->__fpsr=(unsigned)status;
   control&=~((uint64_t)FE_ALL_EXCEPT<<8);status&=~(uint64_t)FE_ALL_EXCEPT;
   __asm__ volatile("msr fpcr, %0; msr fpsr, %1; isb"::"r"(control),"r"(status):"memory");return 0;
}
int fesetenv(const fenv_t *env) {
   uint64_t control=0,status=0;
   if(env!=FE_DFL_ENV) { if(env==FE_NOMASK_ENV) return -1;control=env->__fpcr;status=env->__fpsr; }
   __asm__ volatile("msr fpcr, %0; msr fpsr, %1; isb"::"r"(control),"r"(status):"memory");return 0;
}
#endif
uint32_t __aarch64_cas4_sync(uint32_t old,uint32_t value,uint32_t *ptr) {
   __atomic_compare_exchange_n(ptr,&old,value,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);return old;
}
uint64_t __aarch64_cas8_sync(uint64_t old,uint64_t value,uint64_t *ptr) {
   __atomic_compare_exchange_n(ptr,&old,value,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);return old;
}
uint32_t __aarch64_ldadd4_acq_rel(uint32_t value,uint32_t *ptr) { return __atomic_fetch_add(ptr,value,__ATOMIC_ACQ_REL); }
uint64_t __aarch64_ldadd8_acq_rel(uint64_t value,uint64_t *ptr) { return __atomic_fetch_add(ptr,value,__ATOMIC_ACQ_REL); }
uint64_t __aarch64_ldadd8_rel(uint64_t value,uint64_t *ptr) { return __atomic_fetch_add(ptr,value,__ATOMIC_RELEASE); }
uint64_t __aarch64_ldadd8_relax(uint64_t value,uint64_t *ptr) { return __atomic_fetch_add(ptr,value,__ATOMIC_RELAXED); }
uint32_t __aarch64_swp4_acq_rel(uint32_t value,uint32_t *ptr) { return __atomic_exchange_n(ptr,value,__ATOMIC_ACQ_REL); }
uint32_t __aarch64_cas4_acq(uint32_t old,uint32_t value,uint32_t *ptr) {
   __atomic_compare_exchange_n(ptr,&old,value,0,__ATOMIC_ACQUIRE,__ATOMIC_ACQUIRE);return old;
}
uint32_t __aarch64_cas4_rel(uint32_t old,uint32_t value,uint32_t *ptr) {
   __atomic_compare_exchange_n(ptr,&old,value,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);return old;
}
uint32_t __aarch64_swp4_rel(uint32_t value,uint32_t *ptr) { return __atomic_exchange_n(ptr,value,__ATOMIC_RELEASE); }
