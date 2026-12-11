"""Verify both Quake engine archives and their shared private data-only game."""
from pathlib import Path, PurePosixPath
import hashlib
import json
import tarfile
import zstandard

ROOT = Path(__file__).resolve().parents[1]


def read_package(path):
    files = {}
    with path.open('rb') as raw, zstandard.ZstdDecompressor().stream_reader(raw) as stream:
        with tarfile.open(fileobj=stream, mode='r|') as archive:
            for member in archive:
                name = PurePosixPath(member.name)
                assert member.isfile() and not name.is_absolute() and '..' not in name.parts
                assert member.name not in files, 'Duplicate package member'
                files[member.name] = archive.extractfile(member).read()
    manifest = json.loads(files.pop('manifest.json'))
    declared = {entry['path']: entry for entry in manifest['files']}
    assert len(declared) == len(manifest['files']) and set(declared) == set(files)
    for name, data in files.items():
        assert declared[name]['size'] == len(data)
        assert declared[name]['sha256'] == hashlib.sha256(data).hexdigest()
    return manifest, files


config = json.loads((ROOT / 'ports/vkquake/package.json').read_text())['manifest']
paths = [ROOT / 'pinstant-sdk/ports/quake/dist/org.pinstant.engine.glquake-1.tar.zst',
         ROOT / f'build/vkquake-engine/dist/org.pinstant.engine.vkquake-{config["version"]}.tar.zst']
engines = []
for path in paths:
    manifest, files = read_package(path)
    assert manifest['type'] == 'engine' and manifest['category'] == 'Engines'
    assert manifest['provides'] == [{'format': 'quake-pak', 'name': 'Quake', 'kind': 'runtime',
                                   'extensions': ['.pak'], 'format_api': 1}]
    assert not any(PurePosixPath(name).suffix.lower() == '.pak' for name in files)
    entry = files[manifest['entry']]
    assert entry[:6] == b'\x7fELF\x02\x01' and int.from_bytes(entry[18:20], 'little') == 183
    engines.append({'id': manifest['id'], 'version': manifest['version'], 'format': 'quake-pak',
        'format_api': 1, 'no_game_PAKs': True, 'ELF_sha256': hashlib.sha256(entry).hexdigest(),
        'package_sha256': hashlib.sha256(path.read_bytes()).hexdigest()})

manifest, files = read_package(ROOT / 'build/vkquake-engine/dist/org.pinstant.quake-shareware-test-1.tar.zst')
assert manifest['type'] == 'game' and manifest['requires']['format'] == 'quake-pak'
assert 'entry' not in manifest and 'sdk_api' not in manifest and manifest['content'] == ['id1/pak0.pak']
assert not any(PurePosixPath(name).suffix.lower() in {'.exe', '.elf', '.dll', '.com', '.bat'} for name in files)
assert hashlib.md5(files['id1/pak0.pak']).hexdigest() == '5906e5998fc3d896ddaf5e6a62e03abb'
assert 'id1/SHAREWARE-LICENSE.txt' in files
report = {'scope': 'Archive contents and hashes; not gameplay or public redistribution acceptance',
    'engines': engines, 'private_game': {'id': manifest['id'], 'format': 'quake-pak',
    'content': manifest['content'], 'no_executables': True, 'PAK_md5': '5906e5998fc3d896ddaf5e6a62e03abb'},
    'public_game_migration': 'pending engine acceptance and original-archive installation/extraction route',
    'store_published': False}
(ROOT / 'reports/quake-engine-contract.json').write_text(json.dumps(report, indent=2) + '\n')
print('Quake engine package contract PASS: two engines, one data-only game; archive hashes verified')
