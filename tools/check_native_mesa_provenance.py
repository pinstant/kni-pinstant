"""A stale driver build must fail before changing the installed native archive."""
from pathlib import Path
import hashlib,json,subprocess,sys
ROOT=Path(__file__).resolve().parents[1]
archive=ROOT/'pinstant-sdk/lib/aarch64/libpinvulkan.a'
before=hashlib.sha256(archive.read_bytes()).hexdigest()
report=json.loads((ROOT/'build/mesa-aarch64-native-result.json').read_text())
report['patch_sha256']='0'*64
bad=ROOT/'build/native-sdk-stale-test.json'
try:
 bad.write_text(json.dumps(report))
 result=subprocess.run([sys.executable,str(ROOT/'tools/link_native_mesa.py'),'--library','--build-result','build/native-sdk-stale-test.json'],text=True,capture_output=True)
 assert result.returncode and 'Stale Mesa profile:' in result.stdout+result.stderr,result.stdout+result.stderr
 assert hashlib.sha256(archive.read_bytes()).hexdigest()==before
finally:
 bad.unlink(missing_ok=True)
print('Native Mesa provenance PASS: stale inputs rejected, installed archive unchanged')
