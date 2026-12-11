/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <pinstant/pin_threads.h>
void pin_pinstant_compat_init(void);
const unsigned short **pin___ctype_b_loc(void);
const int **pin___ctype_toupper_loc(void);
void pin_qsort_r(void *,size_t,size_t,int (*)(const void *,const void *,void *),void *);
ssize_t pin___getdelim(char **,size_t *,int,FILE *);
int pin___asprintf_chk(char **,int,const char *,...);
uint32_t pin___aarch64_cas4_sync(uint32_t,uint32_t,uint32_t *);
uint64_t pin___aarch64_ldadd8_acq_rel(uint64_t,uint64_t *);
uint64_t pin___aarch64_ldadd8_relax(uint64_t,uint64_t *);
const struct pin_threads_api *pinstant_runtime_threads(void) { return NULL; }
void pin_panic(const char *fmt,...) { (void)fmt;abort(); }
void pin_log(const char *fmt,...) { (void)fmt;abort(); }
static int compare(const void *a,const void *b,void *arg) {
    int direction=*(int *)arg,x=*(const int *)a,y=*(const int *)b;
    return direction*((x>y)-(x<y));
}
int main(void) {
    pin_pinstant_compat_init();
    const unsigned short *c=*pin___ctype_b_loc();
    const int *upper=*pin___ctype_toupper_loc();
    assert((c['A']&0x100) && (c['a']&0x200) && (c['9']&0x800));
    assert((c['\t']&0x2000) && !(c['!']&0x400) && c[-1]==0);
    assert(upper['z']=='Z' && upper['A']=='A' && upper[-1]==-1);
    uint32_t seed=123;
    for(size_t n=0;n<256;n++) for(int dir=-1;dir<=1;dir+=2) {
        int data[256];
        for(size_t i=0;i<n;i++) { seed=1664525*seed+1013904223;data[i]=(int)(seed%73); }
        pin_qsort_r(data,n,sizeof(*data),compare,&dir);
        for(size_t i=1;i<n;i++) assert(dir*(data[i]-data[i-1])>=0);
    }
    char *text=NULL;
    assert(pin___asprintf_chk(&text,0,"%s:%d/%x","native",42,255)==12);
    assert(!strcmp(text,"native:42/ff"));free(text);
    FILE *f=tmpfile();assert(f);
    for(int i=0;i<1000;i++) fputc('a',f);
    fputs("\nlast",f);rewind(f);
    size_t capacity=0;text=NULL;
    assert(pin___getdelim(&text,&capacity,'\n',f)==1001 && text[1000]=='\n');
    assert(pin___getdelim(&text,&capacity,'\n',f)==4 && !strcmp(text,"last"));
    assert(pin___getdelim(&text,&capacity,'\n',f)==-1);
    free(text);fclose(f);
    uint32_t word=3;uint64_t wide=UINT64_C(0x100000001);
    assert(pin___aarch64_cas4_sync(2,7,&word)==3 && word==3);
    assert(pin___aarch64_cas4_sync(3,7,&word)==3 && word==7);
    assert(pin___aarch64_ldadd8_acq_rel(5,&wide)==UINT64_C(0x100000001));
    assert(wide==UINT64_C(0x100000006));
    assert(pin___aarch64_ldadd8_relax(7,&wide)==UINT64_C(0x100000006));
    assert(wide==UINT64_C(0x10000000d));
    puts("Native libc adapters PASS: sort, ctype, formats, growing lines, atomics");
}
