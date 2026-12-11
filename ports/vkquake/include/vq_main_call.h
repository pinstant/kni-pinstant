/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VQ_MAIN_CALL_H
#define VQ_MAIN_CALL_H
#include <pinstant/pin_threads.h>
int vq_main_init(const struct pin_threads_api *);
int vq_main_invoke(int64_t (*)(void *),void *,int64_t *);
const struct pin_threads_api *vq_threads(void);
#endif
