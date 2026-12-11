"""Summarize the real transfer-tagged Pi samples around an OIT diagnostic."""
from pathlib import Path
import argparse,hashlib,json,re,statistics
ap=argparse.ArgumentParser();ap.add_argument('log',type=Path);ap.add_argument('--out',type=Path,required=True);a=ap.parse_args()
text=''.join(a.log.read_text(errors='replace').splitlines())
start=text.rfind('VKQUAKE_ENGINE native startup:');assert start>=0
text=text[start:];marker=text.index('AUDIT_OIT_OFF')
n=r'([0-9]+(?:\.[0-9]+)?)'
pattern=(r'VQPERF frames=(\d+) fps='+n+r' simulation='+n+r' graphics='+n+
 r' sound=.*?VQGPUWAIT compute='+n+r' graphics='+n+r' ms/frame compute_jobs=(\d+) graphics_jobs=(\d+)'+
 r'VQTRANSFER cl_jobs=(\d+) wait='+n+r' ms/frame \(subset of graphics wait\)')
groups={'oit_1':[],'oit_0':[]}
keys=['frames','fps','simulation_ms','frame_graphics_ms','compute_wait_ms','all_cl_wait_ms','compute_jobs','all_cl_jobs','transfer_cl_jobs','transfer_cl_wait_ms']
for m in re.finditer(pattern,text):
 row=dict(zip(keys,map(float,m.groups())))
 row['nontransfer_cl_wait_ms']=round(row['all_cl_wait_ms']-row['transfer_cl_wait_ms'],3)
 row['nontransfer_cl_jobs']=row['all_cl_jobs']-row['transfer_cl_jobs']
 groups['oit_0' if m.start()>marker else 'oit_1'].append(row)
result={'scope':'Private engine v14, map start at initial spawn, 1920x1080, 100 us poll; only r_oit changed for this diagnostic. This is not a cross-version performance comparison.',
 'source_log_sha256':hashlib.sha256(a.log.read_bytes()).hexdigest(),
 'limits':'Waits include scheduling and polling. Transfer tags are Mesa job.is_transfer; they do not identify individual API calls or hardware-only duration.',
 'discard_first_samples_per_section':2,'sections':{}}
for label,rows in groups.items():
 steady=rows[2:];assert len(steady)>=3,(label,len(rows))
 summary={'raw_samples':rows,'steady_samples':len(steady),
  'fps':round(sum(r['frames'] for r in steady)/sum(r['frames']/r['fps'] for r in steady),3),
  'median_ms_per_frame':{k:round(statistics.median(r[k] for r in steady),3) for k in keys+['nontransfer_cl_wait_ms'] if k.endswith('_ms')},
  'median_jobs_per_frame':{k:round(statistics.median(r[k]/r['frames'] for r in steady),3) for k in ['compute_jobs','all_cl_jobs','transfer_cl_jobs','nontransfer_cl_jobs']}}
 result['sections'][label]=summary
 print(label,summary['fps'],'fps',summary['median_ms_per_frame'],summary['median_jobs_per_frame'])
a.out.write_text(json.dumps(result,indent=2)+'\n')
evidence=[(m.start(),m[0]) for m in re.finditer(pattern,text)]
evidence.append((marker,'AUDIT_OIT_OFF'))
a.out.with_suffix('.log.txt').write_text('Inclusive/overlapping software waits, not hardware timestamps. OIT change is temporary.\n'+'\n'.join(value for _,value in sorted(evidence))+'\n')
