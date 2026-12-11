// SPDX-License-Identifier: MIT
// Capability queries only. Does not submit a GPU job or claim Vulkan support.
#include <pinstant/pin.h>
#include <pinstant/pin_v3d_platform.h>
void probe_graphics_capabilities(void) {
    static const struct { unsigned id; const char *name; } params[] = {
        {PIN_V3D_PARAM_UP,"gpu_up"},
        {PIN_V3D_PARAM_SUPPORTS_TFU,"tfu"},
        {PIN_V3D_PARAM_SUPPORTS_CSD,"compute"},
        {PIN_V3D_PARAM_SUPPORTS_CACHE_FLUSH,"cache_flush"},
        {PIN_V3D_PARAM_SUPPORTS_MULTISYNC_EXT,"multisync"},
        {PIN_V3D_PARAM_SUPPORTS_CPU_QUEUE,"cpu_queue"},
        {PIN_V3D_PARAM_POOL_SIZE,"pool_bytes"}
    };
    const struct pin_abi *api=pin_abi();
    for(unsigned i=0;i<sizeof(params)/sizeof(params[0]);++i){
        uint64_t value=0;int result=api->gpu_get_param(params[i].id,&value);
        pin_log("GRAPHICS CAPS %s result=%d value=%llu",params[i].name,result,(unsigned long long)value);
    }
    pin_log("GRAPHICS CAPS: Vulkan driver NOT implemented; queries are declarations, not dispatch validation");
    struct pinv3d_context context;
    int ready=pinv3d_open(&context,api);
    pin_log("V3D PLATFORM open=%d (native helper only, not Vulkan)",ready);
}
