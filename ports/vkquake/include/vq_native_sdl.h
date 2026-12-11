/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VQ_NATIVE_SDL_H
#define VQ_NATIVE_SDL_H
#include <SDL.h>
int vq_start_workers(void);
int vq_join_workers(void);
int vq_sdl_error(const char *);
void vq_audio_pump(void);
void vq_check_fatal(void);
void vq_clock_lifecycle(int paused,uint64_t event_time_us);
#endif
