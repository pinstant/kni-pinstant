"""Run actual MRT GPU readback through the desktop Vulkan loader."""
from pathlib import Path
import json,subprocess,sys
ROOT=Path(__file__).resolve().parents[1];p=ROOT/'games/vulkan-blend-probe';out=ROOT/'build/blend';out.mkdir(parents=True,exist_ok=True)
subprocess.run([sys.executable,str(ROOT/'tools/build_blend_probe.py'),'--prepare-only'],check=True)
exe=out/('host.exe' if sys.platform=='win32' else 'host')
subprocess.run(['clang','-std=c11','-D_CRT_SECURE_NO_WARNINGS','-O2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-Wno-missing-braces','-I'+str(ROOT/'pinstant-sdk/include'),'-I'+str(p/'src'),str(ROOT/'graphics/host/blend_test.c'),str(p/'src/probe.c'),str(p/'src/blend_vk.c'),'-o',str(exe),* ([] if sys.platform=='win32' else ['-ldl'])],check=True)
r=subprocess.run([str(exe)],cwd=ROOT,text=True,capture_output=True,timeout=90);(out/'host.log').write_text(r.stdout+'\n'+r.stderr);print(r.stdout);print(r.stderr);r.check_returncode()
report=json.loads((out/'host-result.json').read_text());assert report['result']=='PASS' and report['pixels_checked']==40960 and report['validation_errors']==0
negative=subprocess.run([str(exe),'--same-blend'],cwd=ROOT,text=True,capture_output=True,timeout=90)
(out/'host-negative.log').write_text(negative.stdout+'\n'+negative.stderr)
control=json.loads((out/'host-negative.json').read_text());assert negative.returncode==1 and control['result']=='FAIL' and control['channel_mismatches']>0 and control['guard_errors']==0 and control['validation_errors']==0
report['negative_control']={'same_blend_on_both_targets':'rejected','channel_mismatches':control['channel_mismatches'],'validation_errors':control['validation_errors']}
report['scope']='Desktop Vulkan GPU execution; Pi native readback is separate.'
(ROOT/'reports/vulkan-blend-host.json').write_text(json.dumps(report,indent=2)+'\n')
