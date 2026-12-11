/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MINES_PORT_H
#define MINES_PORT_H
#include <stdint.h>
#include <stddef.h>
struct mines_push {float width,height;uint32_t size,state,cursor;int32_t flags;uint32_t seconds,paused;};
void mines_setup(const char *args);
void mines_stage(const char *name);
void mines_before_frame(struct mines_push *,void *mapped);
void mines_after_frame(void);
void mines_mouse(int button,int action);
unsigned pinstant_game_seed(void);
size_t mines_shader(const char *path,char **out);
#endif
