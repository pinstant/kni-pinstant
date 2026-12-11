/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VQ_ERRNO_H
#define VQ_ERRNO_H
#include_next <errno.h>
#ifndef EFAULT
#define EFAULT 14
#endif
#endif
