/* SPDX-License-Identifier: MIT
 * Linux-compatible DRM wire types and ioctl numbers only. No Linux services.
 */
#ifndef PINSTANT_DRM_TYPES_H
#define PINSTANT_DRM_TYPES_H
#include <stdint.h>
#include <stddef.h>
typedef int8_t __s8;
typedef uint8_t __u8;
typedef int16_t __s16;
typedef uint16_t __u16;
typedef int32_t __s32;
typedef uint32_t __u32;
typedef int64_t __s64;
typedef uint64_t __u64;
typedef size_t __kernel_size_t;
typedef unsigned int drm_handle_t;
#define _IOC(dir,type,nr,size) (((unsigned long)(dir)<<30) | ((unsigned long)(size)<<16) | ((unsigned long)(type)<<8) | (nr))
#define _IO(type,nr) _IOC(0,type,nr,0)
#define _IOR(type,nr,arg) _IOC(2,type,nr,sizeof(arg))
#define _IOW(type,nr,arg) _IOC(1,type,nr,sizeof(arg))
#define _IOWR(type,nr,arg) _IOC(3,type,nr,sizeof(arg))
#endif
