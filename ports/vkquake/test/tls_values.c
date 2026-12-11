/* SPDX-License-Identifier: GPL-2.0-or-later. Compiled with -femulated-tls. */
#include <stdint.h>
#include <stddef.h>
static _Thread_local uint64_t initialized=UINT64_C(0x123456789abcdef0);
static _Thread_local _Alignas(64) unsigned char buffer[257]={1,2,3};
static _Thread_local unsigned zero;
int vq_tls_values(unsigned value,int first) {
 if((uintptr_t)buffer&63)return -1;
 if(first && (initialized!=UINT64_C(0x123456789abcdef0)||buffer[0]!=1||buffer[1]!=2||buffer[2]!=3||buffer[256]||zero))return -2;
 if(!first && (initialized!=value || buffer[256]!=(unsigned char)value || zero!=value))return -3;
 initialized=value;buffer[256]=value;zero=value;return 0;
}
