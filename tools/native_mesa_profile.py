"""Source inputs shared by Mesa cache keys and native SDK provenance checks."""
import hashlib

FINGERPRINT_SCHEME = 'text-lf-v1'

def fingerprint_files(patches, overlay, scheme=FINGERPRINT_SCHEME):
 if scheme not in ('raw-v1', FINGERPRINT_SCHEME):
  raise ValueError('Unknown native Mesa fingerprint scheme: '+scheme)
 def data(path):
  value=path.read_bytes()
  return value.replace(b'\r\n',b'\n') if scheme==FINGERPRINT_SCHEME else value
 return hashlib.sha256(b''.join(data(p) for p in patches)+
  b''.join(dest.encode()+data(p) for p,dest in overlay)).hexdigest()

def fingerprint(root, scheme=FINGERPRINT_SCHEME):
 return fingerprint_files(*inputs(root),scheme=scheme)

def inputs(root):
 patches=[root/'graphics/mesa-patches'/name for name in [
  '0001-pinstant-port-profile.patch','0002-native-buffer-transport.patch',
  '0003-native-cpu-sync.patch','0004-freestanding-drm-types.patch',
  '0005-native-device.patch','0006-native-submit.patch','0007-native-scanout.patch',
  '0008-native-semaphore-payloads.patch','0009-native-fullscreen-wsi.patch',
  '0010-native-texture-upload.patch','0011-native-compute-queue.patch',
  '0012-native-indirect-compute.patch','0013-native-query-limits.patch',
  '0014-native-batched-submit.patch','0015-native-bin-overlap.patch']]
 overlay=[(root/'graphics/mesa-native'/name,'src/broadcom/pinstant/'+name) for name in
  ['pinstant_v3d.c','pinstant_v3d.h','pinstant_vk_sync.c','pinstant_vk_sync.h','pinstant_drm_types.h']]
 overlay += [(root/'pinstant-sdk/runtime/libpinv3d/platform.c','src/broadcom/pinstant/platform.c')]
 overlay += [(root/'graphics/mesa-native'/name,'src/broadcom/vulkan/'+name) for name in
  ['v3dv_pinstant.c','v3dv_pinstant_wsi.c']]
 overlay += [(p,'src/broadcom/pinstant/sdk/include/pinstant/'+p.name) for p in sorted((root/'pinstant-sdk/include/pinstant').glob('*.h'))]
 return patches,overlay
