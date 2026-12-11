/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "quakedef.h"
#include "vq_native_loading.h"
#include "vq_native_sdl.h"
#include "vq_native_tls.h"
#include <pinstant/pin_vulkan.h>
#include <pinstant/pin.h>
static const struct pin_vk_setup *active_setup;
static int cancelled;
int vq_pipeline_progress(const char *stage,int progress){
 if(!active_setup)return 0;
 pin_vk_setup_progress(active_setup,stage,progress);
 if(pin_vk_setup_cancelled(active_setup)){cancelled=1;return 1;}return 0;
}
static int compile_pipelines(const struct pin_vk_setup *setup,void *unused){
 (void)unused;active_setup=setup;cancelled=0;
 R_CreatePipelines();active_setup=NULL;
 int result=cancelled?PIN_LOADING_CANCELLED:0;
 if(vq_tls_release_current())return PIN_E_IO;
 return result;
}
int vq_create_pipelines(void){
 struct pin_loading_desc d={.size=sizeof(d),.flags=PIN_LOADING_CANCELABLE};
 snprintf(d.title,sizeof(d.title),"Preparing vkQuake");snprintf(d.stage,sizeof(d.stage),"Creating shaders");
 int result=pin_vk_run_setup(&d,compile_pipelines,NULL);vq_check_fatal();
 if(result==PIN_LOADING_CANCELLED)return 1;
 if(result)Sys_Error("OS shader loading job failed (%d)",result);return 0;
}
