"""Pin inspected Mesa mirror files and enumerate the actual DRM surface."""
from pathlib import Path
import urllib.request,json,hashlib,re
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'build/mesa-audit';OUT.mkdir(exist_ok=True)
repo='chaotic-cx/mesa-mirror'
req=urllib.request.Request(f'https://api.github.com/repos/{repo}/commits/main',headers={'User-Agent':'Pinstant-V3DV-audit'})
commit=json.load(urllib.request.urlopen(req))['sha']
files=['src/broadcom/vulkan/v3dv_device.c','src/broadcom/vulkan/v3dv_queue.c','src/broadcom/vulkan/v3dv_bo.c','src/broadcom/vulkan/v3dv_wsi.c','src/broadcom/vulkan/meson.build']
records=[];all_text=''
for path in files:
    url=f'https://raw.githubusercontent.com/{repo}/{commit}/{path}'
    data=urllib.request.urlopen(url).read();(OUT/Path(path).name).write_bytes(data);s=data.decode();all_text+='\n'+s
    records.append({'path':path,'url':url,'sha256':hashlib.sha256(data).hexdigest()})
report={'scope':'Source inspection only; Mesa/V3DV has NOT been built for Pinstant','official_upstream':'https://gitlab.freedesktop.org/mesa/mesa','inspected_mirror':repo,'commit':commit,'files':records,'drm_ioctl_tokens':sorted(set(re.findall(r'DRM_IOCTL_[A-Z0-9_]+',all_text))),'synchronization_helpers':sorted(set(re.findall(r'\b(?:drmSyncobj\w+|vk_drm_syncobj_\w+|vk_sync_\w+)\b',all_text))),'platform_headers':sorted(set(re.findall(r'#include <([^>]+)>',all_text)))}
(OUT/'report.json').write_text(json.dumps(report,indent=2)+'\n')
print('Inspected Mesa mirror commit:',commit)
print('DRM ioctl tokens:',', '.join(report['drm_ioctl_tokens']))
print('Synchronization helpers:',', '.join(report['synchronization_helpers']))
print('Report:',OUT/'report.json')
