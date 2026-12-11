"""Compare the actual native V3D 4.2 register definitions with Linux headers.

Supply downloaded Linux v3d_regs.h and v3d_mmu.c; never compile kernel MMIO.
"""
from pathlib import Path
import argparse,hashlib,json,re,subprocess,sys,tempfile
ap=argparse.ArgumentParser();ap.add_argument('--native',type=Path,required=True);ap.add_argument('--linux',type=Path,required=True);ap.add_argument('--linux-mmu',type=Path,required=True);ap.add_argument('--out',type=Path,required=True);a=ap.parse_args()
prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def linux(path):return subprocess.check_output(prefix+['wslpath','-u',str(path)],text=True).strip() if prefix else str(path)
native=a.native.read_text();reference=a.linux.read_text();mmu=a.linux_mmu.read_text()
objects=re.findall(r'^#\s*define\s+(\w+)\s+([^\n]+)',native,re.M)
linux_objects=set(re.findall(r'^#\s*define\s+(\w+)\s+[^\n]+',reference+'\n'+mmu,re.M))
linux_funcs=set(re.findall(r'^#\s*define\s+(\w+)\(',reference,re.M))
pairs=[]
for name,value in objects:
 if name in ['V3D_REGS_H','BIT']:continue
 candidate=name if name.startswith('V3D_') else 'V3D_'+name
 if candidate in linux_objects:
  expected=candidate
  if name.startswith('L2TCACTL_FLM_'):expected+=' << V3D_L2TCACTL_FLM_SHIFT'
 elif candidate in linux_funcs:expected=candidate+'(42)'
 else:continue
 pairs.append((name,name,expected))
for value in ['0','0xfff','0x12345678','0xffffffff']:
 pairs.append(('CSD_completed_'+value,'CSD_STATUS_COMPLETED('+value+')','V3D_GET_FIELD('+value+',V3D_CSD_STATUS_NUM_COMPLETED)'))
for field in ['VPM_SIZE','NSEM','NTMU','QUPS','NSLC','REV']:
 pairs.append(('IDENT1_'+field,'IDENT1_'+field+'(0x12345678)','V3D_GET_FIELD(0x12345678,V3D_IDENT1_'+field+')'))
with tempfile.TemporaryDirectory() as tmp:
 work=Path(tmp);(work/'linux').mkdir()
 (work/'linux/bitops.h').write_text('#include <stdint.h>\n#define BIT(n) (1u<<(n))\n#define GENMASK(h,l) ((UINT32_MAX<<(l))&(UINT32_MAX>>(31-(h))))\n')
 for kind,header,index in [('native',native,1),('linux',reference+'\n'+'\n'.join(re.findall(r'^#define V3D_PTE_[^\n]+',mmu,re.M)),2)]:
  # Native helper BIT and Linux fake bitops are isolated in separate executables.
  (work/(kind+'.h')).write_text(header)
  c=work/(kind+'.c');exe=work/('check-'+kind)
  c.write_text('#include <stdio.h>\n#include <stdint.h>\ntypedef uint32_t u32;\n#include "'+kind+'.h"\nint main(void){\n'+
   '\n'.join('printf("'+p[0]+' %llu\\n",(unsigned long long)('+p[index]+'));' for p in pairs)+'\n}\n')
  subprocess.run(prefix+['cc','-std=c11','-Wall','-Wextra','-Werror','-I'+linux(work),linux(c),'-o',linux(exe)],check=True)
  result=subprocess.check_output(prefix+[linux(exe)],text=True)
  if kind=='native':actual=result
  else:expected=result
 assert actual==expected,'Register mismatch:\n'+actual+'\nLinux:\n'+expected
report={'result':'PASS','scope':'V3D 4.2 register/bit encodings only; no hardware execution or complete driver validation',
 'checks':len(pairs),'values':dict(line.split() for line in actual.splitlines()),
 'source_sha256':{name:hashlib.sha256(path.read_bytes()).hexdigest() for name,path in [('native',a.native),('linux_regs',a.linux),('linux_mmu',a.linux_mmu)]}}
a.out.write_text(json.dumps(report,indent=2)+'\n');print('V3D 4.2 register parity PASS:',len(pairs),'register/bit/field checks')
