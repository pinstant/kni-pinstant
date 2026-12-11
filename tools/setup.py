"""Fetch the pinned MIT binary distribution used ONLY by the bootstrap/audit."""
from pathlib import Path
import hashlib,sys,urllib.request,zipfile
ROOT=Path(__file__).resolve().parents[1]
URL='https://github.com/bflattened/bflat/releases/download/v8.0.2/bflat-8.0.2-windows-x64.zip'
SHA='25b03214c6085607ec2ec5fc86139c93e054edd60266296e708f763455961e7e'
if sys.platform!='win32':raise SystemExit('This bootstrap tool pin currently targets Windows x64 hosts.')
out=ROOT/'build/toolchain';out.mkdir(parents=True,exist_ok=True)
archive=out/'bflat.zip'
if not archive.exists():urllib.request.urlretrieve(URL,archive)
if hashlib.sha256(archive.read_bytes()).hexdigest()!=SHA:raise SystemExit('bflat archive hash mismatch')
target=(out/'bflat').resolve()
with zipfile.ZipFile(archive) as z:
    for member in z.namelist():
        if not (target/member).resolve().is_relative_to(target):raise SystemExit('Unsafe archive member')
    z.extractall(target)
print('bflat 8.0.2 binary verified and extracted; this is not a production runtime choice.')
