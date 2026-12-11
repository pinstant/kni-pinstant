/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VQ_NATIVE_TLS_H
#define VQ_NATIVE_TLS_H
#include <pinstant/pin_threads.h>
int vq_tls_init(const struct pin_threads_api *);
/* Call on main only after joining the worker. */
int vq_tls_retire(uint64_t handle);
/* Setup callbacks managed/joined by the SDK release their own game TLS after
 * their final engine access. They must make no later engine TLS access. */
int vq_tls_release_current(void);
/* Refuses shutdown while worker TLS remains registered. */
int vq_tls_shutdown(void);
#endif
