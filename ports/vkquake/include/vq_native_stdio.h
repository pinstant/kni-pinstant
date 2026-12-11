/* SPDX-License-Identifier: GPL-2.0-or-later.
 * Included before engine sources, after these real SDK declarations.
 * The implementation is compiled without this macro-redirection header.
 */
#ifndef VQ_NATIVE_STDIO_H
#define VQ_NATIVE_STDIO_H
#include <stdio.h>
#include <sys/stat.h>
#include <stdarg.h>
FILE *vq_fopen(const char *,const char *);
int vq_fclose(FILE *);
size_t vq_fread(void *,size_t,size_t,FILE *);
size_t vq_fwrite(const void *,size_t,size_t,FILE *);
int vq_fseek(FILE *,long,int);
long vq_ftell(FILE *);
int vq_fgetc(FILE *);
int vq_ungetc(int,FILE *);
char *vq_fgets(char *,int,FILE *);
int vq_fputs(const char *,FILE *);
int vq_fputc(int,FILE *);
int vq_fflush(FILE *);
int vq_feof(FILE *);
int vq_ferror(FILE *);
void vq_clearerr(FILE *);
int vq_setvbuf(FILE *,char *,int,size_t);
int vq_fileno(FILE *);
int vq_stat(const char *,struct stat *);
int vq_fstat(int,struct stat *);
int vq_mkdir(const char *,int);
int vq_remove(const char *);
int vq_rename(const char *,const char *);
int vq_fprintf(FILE *,const char *,...);
int vq_vfprintf(FILE *,const char *,va_list);
int vq_fscanf(FILE *,const char *,...);
int vq_same_file(FILE *,FILE *);
#ifndef VQ_STDIO_IMPLEMENTATION
#define fopen vq_fopen
#define fclose vq_fclose
#define fread vq_fread
#define fwrite vq_fwrite
#define fseek vq_fseek
#define fseeko vq_fseek
#define ftell vq_ftell
#define ftello vq_ftell
#define fgetc vq_fgetc
#define getc vq_fgetc
#define ungetc vq_ungetc
#define fgets vq_fgets
#define fputs vq_fputs
#define fputc vq_fputc
#define putc vq_fputc
#define fflush vq_fflush
#define feof vq_feof
#define ferror vq_ferror
#define clearerr vq_clearerr
#define setvbuf vq_setvbuf
#define fileno vq_fileno
#define stat(...) vq_stat(__VA_ARGS__)
#define fstat vq_fstat
#define mkdir vq_mkdir
#define remove vq_remove
#define rename vq_rename
#define fprintf vq_fprintf
#define vfprintf vq_vfprintf
#define fscanf vq_fscanf
#endif
#endif
