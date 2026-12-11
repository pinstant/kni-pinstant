/* SPDX-License-Identifier: MIT */
#include "drm-uapi/v3d_drm.h"
#include <stddef.h>
#include <stdio.h>
int main(void) {
   printf("%zu %zu %zu %zu %zu %zu %zu %lu %lu %lu %lu %lu %lu\n",
      sizeof(drm_handle_t),sizeof(struct drm_v3d_submit_cl),sizeof(struct drm_v3d_submit_tfu),
      sizeof(struct drm_v3d_submit_csd),offsetof(struct drm_v3d_submit_cl,extensions),
      sizeof(struct drm_gem_close),sizeof(struct drm_v3d_create_bo),
      (unsigned long)DRM_IOCTL_V3D_SUBMIT_CL,(unsigned long)DRM_IOCTL_V3D_SUBMIT_TFU,
      (unsigned long)DRM_IOCTL_V3D_SUBMIT_CSD,(unsigned long)DRM_IOCTL_V3D_GET_PARAM,
      (unsigned long)DRM_IOCTL_V3D_CREATE_BO,(unsigned long)DRM_IOCTL_GEM_CLOSE);
}
