"""Summarize labelled on-device samples; timings overlap and include waits."""
from pathlib import Path
import argparse,json,re,statistics
ap=argparse.ArgumentParser();ap.add_argument('log',type=Path);ap.add_argument('--out',type=Path,required=True);args=ap.parse_args()
# The OS text console wraps long log messages, including in the middle of keys.
text=''.join(args.log.read_text(errors='replace').splitlines())
markers=list(re.finditer(r'PERF_POLL_(1000_RECHECK|1000|100|50)_BEGIN',text))
number=r'([0-9]+(?:\.[0-9]+)?)'
pattern=(r'VQPERF frames=(\d+) fps='+number+r' simulation='+number+r' graphics='+number+r' sound='+number+
 r' acquire='+number+r' present='+number+r' submit='+number+r' fence='+number+
 r' ms/frame submit_calls=\d+ fence_calls=\d+VQTRANSPORT csd_main='+number+
 r' cl_worker='+number+r' wait_worker='+number+r' other_main='+number+
 r' ms/frame csd_calls=\d+VQGPUWAIT compute='+number+r' graphics='+number+
 r' ms/frame compute_jobs=(\d+) graphics_jobs=(\d+)')
keys=['frames','fps','simulation_ms','graphics_ms','sound_ms','acquire_ms','present_ms','submit_ms','fence_ms',
 'csd_main_ms','cl_worker_ms','wait_worker_ms','other_main_ms','compute_wait_ms','graphics_wait_ms','compute_jobs','graphics_jobs']
groups={m[1]:[] for m in markers}
for m in re.finditer(pattern,text):
 prior=[marker for marker in markers if marker.start()<m.start()]
 if not prior:continue
 values=[float(v) for v in m.groups()];row=dict(zip(keys,values))
 for key in ['frames','compute_jobs','graphics_jobs']:row[key]=int(row[key])
 groups[prior[-1][1]].append(row)
result={'scope':'Same engine/kernel/map/view/visual settings at 1920x1080; only completion poll interval changes.',
 'timing_limits':'Inclusive API wall times and cooperative worker waits; overlapping categories, not GPU hardware timestamps.',
 'discard_first_samples_per_section':2,'sections':{}}
for label,rows in groups.items():
 steady=rows[2:]
 data={'raw_samples':rows,'steady_samples':len(steady)}
 if steady:
  data['fps']=round(sum(r['frames'] for r in steady)/sum(r['frames']/r['fps'] for r in steady),3)
  data['fps_range']=[min(r['fps'] for r in steady),max(r['fps'] for r in steady)]
  data['median_ms_per_frame']={k:round(statistics.median(r[k] for r in steady),3) for k in keys if k.endswith('_ms')}
 result['sections'][label]=data
base=result['sections'].get('1000',{}).get('fps');tuned=result['sections'].get('100',{}).get('fps')
if base and tuned:result['fps_improvement_percent']=round((tuned/base-1)*100,2)
args.out.write_text(json.dumps(result,indent=2)+'\n')
for label,data in result['sections'].items():print(label,'us:',data.get('fps'),'fps;',data['steady_samples'],'steady samples')
