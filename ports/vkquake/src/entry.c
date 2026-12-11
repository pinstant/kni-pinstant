/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>
#include <pinstant/pin_thread_libc.h>
#include "vq_main_call.h"
#include "vq_native_tls.h"
#include <string.h>
#include <stddef.h>
extern int vq_game_main(int,char **);
int pin_main(int argc,char **argv){
 (void)argc;(void)argv;
 const struct pin_engine_launch *game=pin_engine_launch();
 if(!game){pin_log("vkQuake is an engine. Open a Quake game from the library.");return 0;}
 if(!game->format || strcmp(game->format,"quake-pak") || game->format_api!=1 ||
    !game->content_count || !game->content || strcmp(game->content[0],"id1/pak0.pak"))pin_panic("vkQuake needs quake-pak API 1, with id1/pak0.pak as its first content file");
 const struct pin_threads_api *threads=(const void *)pin_boot_info()->get_abi(PIN_THREADS_ABI,sizeof(*threads));
 if(!threads)threads=(const void *)pin_boot_info()->get_abi(PIN_THREADS_ABI,offsetof(struct pin_threads_api,gpu_submit_csd));
 if(!threads)threads=(const void *)pin_boot_info()->get_abi(PIN_THREADS_ABI,offsetof(struct pin_threads_api,gpu_wait));
 if(vq_main_init(threads) || vq_tls_init(threads) || pin_thread_libc_init(threads))pin_panic("vkQuake requires native PTH1 workers and main-call support");
 char *args[]={"vkQuake","-basedir",".","-width","1920","-height","1080","-fullscreen",NULL};
 pin_log("VKQUAKE_ENGINE native startup: game %s, data %s",game->game_id,game->content[0]);
 return vq_game_main(8,args);
}
