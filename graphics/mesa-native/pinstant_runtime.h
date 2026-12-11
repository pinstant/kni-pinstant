/* SPDX-License-Identifier: MIT */
#ifndef PINSTANT_RUNTIME_H
#define PINSTANT_RUNTIME_H
struct pin_abi;
struct pin_threads_api;
int pinstant_runtime_init(const struct pin_abi *, const struct pin_threads_api *);
#endif
