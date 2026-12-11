/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VQ_PROFILE_H
#define VQ_PROFILE_H
#include <stdint.h>
enum vq_profile_stage { VQ_SIMULATION, VQ_GRAPHICS, VQ_SOUND, VQ_ACQUIRE, VQ_PRESENT, VQ_SUBMIT, VQ_FENCE, VQ_PROFILE_COUNT };
uint64_t vq_profile_clock(void);
void vq_profile_add(enum vq_profile_stage, uint64_t start);
void vq_profile_frame(void);
void vq_profile_install(void);
#endif
