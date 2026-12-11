"""Export the native Vulkan driver library into a public Pinstant SDK checkout.

    python tools/export_sdk_vulkan.py --sdk <sdk checkout> --version 0.1.0
    python tools/export_sdk_vulkan.py --sdk <sdk checkout> --check

The library is the one `tools/link_native_mesa.py --library` built and
recorded in reports/native-vulkan-sdk.json. This tool refuses to export
unless that record still matches the archive and every source it names.
It writes, under <sdk>/prebuilt/pinvulkan/:

    aarch64/libpinvulkan.a.zst   the static library, zstd compressed
    provenance.json              what it is, what it was built from, its hashes

and makes the Khronos headers and the Mesa notices in the SDK equal to the
pinned Mesa tree's. --check changes nothing and exits 1 on any difference.
No game data is involved. SPDX-License-Identifier: MIT
"""
from pathlib import Path
import argparse, hashlib, json, subprocess, sys
import zstandard

ROOT = Path(__file__).resolve().parents[1]
LEVEL = 19


def sha(data): return hashlib.sha256(data).hexdigest()
def lf(path): return Path(path).read_bytes().replace(b'\r\n', b'\n')


def native_record():
    """reports/native-vulkan-sdk.json, after proving it describes the files on disk."""
    report = json.loads((ROOT / 'reports/native-vulkan-sdk.json').read_text())
    archive = ROOT / 'pinstant-sdk/lib/aarch64/libpinvulkan.a'
    data = archive.read_bytes()
    assert sha(data) == report['library_sha256'], 'libpinvulkan.a is not the archive in reports/native-vulkan-sdk.json; rebuild with tools/link_native_mesa.py --library'
    for name, digest in report['adapter_sources_sha256'].items():
        path = ROOT / name
        assert digest in (sha(path.read_bytes()), sha(lf(path))), 'source changed since the library was built: ' + name
    sys.path.insert(0, str(ROOT / 'tools'))
    from native_mesa_profile import fingerprint
    build = report['mesa_build']
    assert fingerprint(ROOT, build.get('fingerprint_scheme', 'raw-v1')) == build['patch_sha256'], 'Mesa patch/overlay inputs changed since the library was built'
    mesa = subprocess.check_output(['git', '-C', str(ROOT / 'vendor/mesa'), 'rev-parse', 'HEAD'], text=True).strip()
    assert mesa == build['mesa_commit'], 'vendor/mesa is not at the commit the library was built from'
    return report, data


def text_files():
    """(SDK-relative path, source in this repo) for every text file the library ships with."""
    mesa = ROOT / 'vendor/mesa/include'
    files = [('include/vulkan/' + n, mesa / 'vulkan' / n) for n in ('vk_platform.h', 'vulkan_core.h', 'vulkan.h')]
    files += [('include/vk_video/' + p.name, p) for p in sorted((mesa / 'vk_video').glob('*.h'))]
    files += [('runtime/libpinvulkan/MESA-LICENSE.rst', ROOT / 'pinstant-sdk/runtime/libpinvulkan/MESA-LICENSE.rst')]
    files += [('runtime/libpinvulkan/platform.c', ROOT / 'pinstant-sdk/runtime/libpinvulkan/platform.c')]
    files += [('include/pinstant/pin_vulkan.h', ROOT / 'pinstant-sdk/include/pinstant/pin_vulkan.h')]
    return files


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--sdk', type=Path, required=True)
    ap.add_argument('--version', help='driver version recorded in provenance.json (required unless --check)')
    ap.add_argument('--note', help='a sentence recorded in provenance.json, e.g. that these bytes shipped under an earlier version')
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    sdk = a.sdk.resolve()
    assert (sdk / 'tools/pin.py').exists(), 'not an SDK checkout: ' + str(sdk)
    report, data = native_record()
    out = sdk / 'prebuilt/pinvulkan'
    blob = out / 'aarch64/libpinvulkan.a.zst'
    prov_path = out / 'provenance.json'
    problems = []
    if a.check:
        prov = json.loads(prov_path.read_text())
        packed = blob.read_bytes()
        if sha(packed) != prov['library']['zst_sha256']: problems.append('compressed library does not match provenance.json')
        if sha(zstandard.ZstdDecompressor().decompress(packed, max_output_size=1 << 28)) != report['library_sha256']:
            problems.append('shipped library is not the one recorded in reports/native-vulkan-sdk.json')
        if prov['library']['sha256'] != report['library_sha256']: problems.append('provenance.json names another library')
        if prov['mesa']['commit'] != report['mesa_build']['mesa_commit'] or prov['mesa']['patch_sha256'] != report['mesa_build']['patch_sha256']:
            problems.append('provenance.json names another Mesa build')
        for rel, source in text_files():
            if not (sdk / rel).exists() or sha(lf(sdk / rel)) != sha(lf(source)): problems.append('differs from the library\'s source: ' + rel)
        for p in problems: print('FAIL:', p)
        print('SDK Vulkan export check:', 'FAIL' if problems else 'PASS', prov['library']['sha256'][:16], prov.get('version'))
        return 1 if problems else 0
    assert a.version, '--version is required'
    for rel, source in text_files():
        target = sdk / rel
        if not target.exists() or lf(target) != lf(source):
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(lf(source))
            print('updated', rel)
    packed = zstandard.ZstdCompressor(level=LEVEL).compress(data)
    blob.parent.mkdir(parents=True, exist_ok=True)
    blob.write_bytes(packed)
    build = report['mesa_build']
    prov = {
        'what': 'libpinvulkan.a: the Mesa V3DV Vulkan driver and its Pinstant adapters as one static library',
        'version': a.version,
        **({'note': a.note} if a.note else {}),
        'target': 'aarch64-none-elf, cortex-a72 (Raspberry Pi 4 / 400, V3D 4.2)',
        'library': {'file': 'aarch64/libpinvulkan.a.zst', 'compression': 'zstd', 'bytes': len(data), 'sha256': sha(data),
                    'zst_bytes': len(packed), 'zst_sha256': sha(packed), 'installs_to': 'lib/aarch64/libpinvulkan.a'},
        'mesa': {'repository': 'https://gitlab.freedesktop.org/mesa/mesa', 'commit': build['mesa_commit'], 'profile': build['profile'],
                 'patch_sha256': build['patch_sha256'], 'fingerprint_scheme': build.get('fingerprint_scheme', 'raw-v1'),
                 'patch_sha256_covers': 'graphics/mesa-patches/*.patch and the overlay sources listed in tools/native_mesa_profile.py, in order'},
        'built_by': {'repository': 'kni-pinstant (the Pinstant native Vulkan repository)',
                     'commit': subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], text=True).strip(),
                     'sdk_sources_commit': subprocess.check_output(['git', '-C', str(ROOT / 'pinstant-sdk'), 'rev-parse', 'HEAD'], text=True).strip(),
                     'tools': ['tools/build_v3dv.py --profile pinstant-native --arch aarch64 (Mesa objects)', 'tools/link_native_mesa.py --library (archive, headers, notices)',
                               'tools/export_sdk_vulkan.py (this export)'],
                     'record': 'reports/native-vulkan-sdk.json'},
        'sources_sha256': report['adapter_sources_sha256'],
        'sdk_text_files_sha256_lf': {rel: sha(lf(source)) for rel, source in text_files()},
        'licence_notices': 'runtime/libpinvulkan/MESA-LICENSE.rst (Mesa MIT and the other licences of the linked Mesa sources; Khronos headers)',
        'check': 'python tools/export_sdk_vulkan.py --sdk <sdk> --check in the native repository; python tests/tools/test_vulkan_prebuilt.py in the SDK',
    }
    prov_path.write_text(json.dumps(prov, indent=2) + '\n', newline='\n')
    print('exported', blob, len(packed), 'bytes; library', len(data), 'bytes', sha(data))
    return 0


if __name__ == '__main__':
    sys.exit(main())
