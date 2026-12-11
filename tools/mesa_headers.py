"""Prepare pinned DRM structures with the tracked freestanding type branch."""
from pathlib import Path
def prepare(root: Path, out: Path):
    dest = out / 'drm-uapi'
    dest.mkdir(parents=True, exist_ok=True)
    for name in ['drm.h', 'drm_mode.h', 'v3d_drm.h']:
        source = (root / 'vendor/mesa/include/drm-uapi' / name).read_text()
        if name == 'drm.h':
            anchor = '#if   defined(__linux__)'
            assert source.count(anchor) == 1
            source = source.replace(anchor, '#if defined(PINSTANT_NATIVE_FREESTANDING)\n\n'
                                    '#include "pinstant_drm_types.h"\n\n#elif defined(__linux__)')
        (dest / name).write_text(source)
    return out
