/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <pinstant/pin.h>
#include "game.h"
#include "port.h"
int vk_start(const int *,int);
void vk_destroy(void);
int pin_main(int argc,char **argv) {
    mines_setup(argc>1?argv[1]:"");
    pin_log("MINES starting native Vulkan game");
    int result=vk_start(gameGetBoard(),gameGetSize());
    if(!result)vk_destroy();
    gameDestroy();
    pin_log("MINES exit %d",result);
    return result;
}
