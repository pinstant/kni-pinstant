"""Cache/provenance keys must survive text checkouts but reject source changes."""
from pathlib import Path
from tempfile import TemporaryDirectory
from native_mesa_profile import fingerprint_files
with TemporaryDirectory() as tmp:
 p=Path(tmp)/'patch';o=Path(tmp)/'overlay'
 p.write_bytes(b'first\nsecond\n');o.write_bytes(b'int value;\n')
 files=([p],[(o,'dest/file.c')])
 lf=fingerprint_files(*files)
 raw=fingerprint_files(*files,scheme='raw-v1')
 assert lf==raw
 p.write_bytes(b'first\r\nsecond\r\n');o.write_bytes(b'int value;\r\n')
 assert fingerprint_files(*files)==lf
 assert fingerprint_files(*files,scheme='raw-v1')!=raw
 o.write_bytes(b'int changed;\r\n')
 assert fingerprint_files(*files)!=lf
 o.write_bytes(b'int value;\r\n')
 assert fingerprint_files([p],[(o,'other/file.c')])!=lf
 try:fingerprint_files(*files,scheme='unknown')
 except ValueError:pass
 else:raise AssertionError('Unknown schemes must fail closed')
print('Native fingerprint PASS: LF/CRLF equivalent; changed source/destination and unknown schemes rejected; legacy raw keys retained')
