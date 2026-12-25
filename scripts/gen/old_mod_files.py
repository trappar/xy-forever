"""The mod files old Open-XY installs left in content/, as sizes and checksums:
clients/python/src/xy_forever/old_mod_files.json, which the website reads too.

Before Open-XY loaded mods from .xymod files, its site and its sdk.py copied each mod's screen, presets and samples
into /yaffs2/content/ and never removed them (docs/storage/old-mod-files.md). This lists what every release tag
and every state of its main branch published, by running each one's own code over the mods it pinned:

- its site (builder/core.mjs buildAssets), once in colour and once in grayscale, and
- its command line (tooling prepare_assets), which also installs a sampler's own samples.

    uv run python scripts/gen/old_mod_files.py OPEN_XY_CLONE [--work DIR] [--jobs N]

OPEN_XY_CLONE has upstream/main and the tags fetched. The mods' own repositories are cloned into --work (a temporary
folder by default) from GitHub. It needs node. Nothing of the files but size and checksum is kept."""

import argparse
import collections
import concurrent.futures
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'clients/python/src/xy_forever/old_mod_files.json'
CATALOG = 'content/op1_factory.json'  # the OS's own file, extended: put back by the content switch, never listed

# Runs in a checkout of one Open-XY version, with its own modules.
CHILD = r"""
import base64, hashlib, inspect, json, sys
from pathlib import Path
sys.path.insert(0, '.')
from tooling import native as N, screen
from tooling.pipeline import config
from tooling.adapters import catalog_entry
try: from tooling.adapters import aux_preset_files
except ImportError: aux_preset_files = lambda m: {}
try: from tooling.native import prepare_assets, page_artwork
except ImportError:
    from tooling.native import prepare_assets
    page_artwork = None
from tooling.browser_kit import __dict__ as K
work = Path(sys.argv[1])
profile = config()
factory = Path('profiles/opxy-1.2.1/content/op1_factory.json')
catalog = (factory if factory.is_file() else Path(sys.argv[2])).read_bytes()
found, failed, records = [], {}, []
pins = json.loads((work / 'pins.json').read_text())
def native(entries, owner, beside=()):
    machines = N.configuration(entries)[1]
    for path, data in prepare_assets(catalog, profile, machines).items():
        if path != 'content/op1_factory.json' and path not in beside:
            found.append([owner, path, len(data), hashlib.sha256(data).hexdigest()])
    return machines
for pin in pins:
    try:
        if pin['kind'] == 'extension':  # with a sampler beside it: some need one, and the first versions need a mod
            other = [{'path': next(p['root'] for p in pins if p['kind'] == 'sample')}]
            beside = prepare_assets(catalog, profile, N.configuration(other)[1])
            native(other + [{'extension': pin['root']}], pin['id'], beside)
            continue
        m = native([{'path': pin['root']}], pin['id'])[0]
        r = dict(id=m.id, name=m.name, kind=m.kind, prefix=m.prefix, catalog=catalog_entry(m), identity=m.identity,
                 presetDefaults=getattr(m, 'preset_defaults', {}), features=[])
        # What the site knows of a mod (its kit.json), as this version's browser_kit.machine_entry writes it.
        if 'service_users' in dir(K.get('native')):
            r['features'] = sorted(set(K['native'].service_users([m])) - {m.kind, 'extension'})
        if 'machine_role' in K: r['role'] = K['machine_role'](m)
        aux = aux_preset_files(m)
        if aux: r['auxPresets'] = {path: data.decode() for path, data in aux.items()}
        presets = None if aux else K['kit_presets'](m) if 'kit_presets' in K else m.presets
        if presets: r['presets'] = presets
        resources = m.definition['resources']
        if m.kind == 'synth' and 'synth_shift' in K and K['synth_shift'](m.definition): r['shiftRow'] = True
        if m.display != 'stock':
            r['artwork'] = (page_artwork(m) if page_artwork else (m.root / 'panel.svg.fragment').read_bytes()).decode()
            r['asset'] = m.native_name + '.svg'
            if getattr(m, 'grayscale', None):
                r['grayscaleArtwork'] = (m.root / m.grayscale).read_text(encoding='utf-8')
                if getattr(m, 'grayscale_include', None): r['grayscaleCode'] = True
            if resources.get('display', {}).get('fullCanvas'): r['fullCanvas'] = 1
        records.append(r)
    except Exception as error:
        failed[pin['id']] = type(error).__name__ + ': ' + str(error)[:300]
(work / 'kit.json').write_text(json.dumps(dict(profile=profile, machines=records, extensions=[],
    screenTemplate=screen.template().decode(), stockCatalog=base64.b64encode(catalog).decode())))
(work / 'native.json').write_text(json.dumps([found, failed]))
"""
SITE = r"""
import {createHash} from 'node:crypto';
import {readFileSync, writeFileSync} from 'node:fs';
const [core, work] = process.argv.slice(1);
const {buildAssets} = await import(core);
const kit = JSON.parse(readFileSync(work + '/kit.json')), catalog = new Uint8Array(Buffer.from(kit.stockCatalog, 'base64'));
const found = [], failed = {};
for (const m of kit.machines) for (const graphics of ['colorful', 'grayscale']) {
  try {
    const files = await buildAssets({...kit, machines: [m]}, [m.id], catalog, {[m.id]: m.identity}, {graphics}, []);
    for (const [path, data] of Object.entries(files)) if (path !== 'content/op1_factory.json')
      found.push([m.id, path, data.length, createHash('sha256').update(data).digest('hex')]);
  } catch (error) { failed[m.id + ' ' + graphics] = String(error.message).slice(0, 300); }
}
writeFileSync(work + '/site.json', JSON.stringify([found, failed]));
"""


def git(repo, *arguments, **options):
    return subprocess.run(['git', '-C', str(repo), *arguments], check=True, capture_output=True, **options).stdout


def extract(repo, commit, folder, path='.'):
    if not folder.exists():
        folder.mkdir(parents=True)
        tree = git(repo, 'archive', commit, *([] if path == '.' else [path]))
        subprocess.run(['tar', '-x', '-C', str(folder)], input=tree, check=True)
    return folder


def pins(clone, ref):
    """Every published mod of one Open-XY version: its kind (synth, sample, extension...), ID and source."""
    names = git(clone, 'ls-tree', '-r', '--name-only', ref, 'catalog', text=True).split()
    entries = []
    for kind in ('machines', 'extensions'):
        if f'catalog/{kind}.json' in names:
            value = json.loads(git(clone, 'show', f'{ref}:catalog/{kind}.json'))
            entries += value.get(kind, value.get('machines', []))
        entries += [json.loads(git(clone, 'show', f'{ref}:{n}')) for n in names if n.startswith(f'catalog/{kind}/')]
    return [
        (e['kind'], e['id'], e['repository'], e['commit'], e['path']) for e in entries if e['status'] == 'published'
    ]


def versions(clone):
    """The release tags, then every other state of upstream/main whose mods or tooling differ."""
    tags = git(clone, 'tag', '-l', 'v*', '--sort=v:refname', text=True).split()
    first = git(clone, 'merge-base', tags[0], 'upstream/main', text=True).strip()
    main = git(
        clone,
        'log',
        '--first-parent',
        '--reverse',
        '--format=%H',
        f'{first}..upstream/main',
        '--',
        'catalog',
        'tooling',
        'builder/core.mjs',
        'sdk/browser',
        'profiles',
        text=True,
    ).split()
    return tags, main


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('clone', type=Path)
    parser.add_argument('--work', type=Path)
    parser.add_argument('--jobs', type=int, default=6)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory() as temporary:
        work = (options.work or Path(temporary)).resolve()
        run(options.clone, work, options.jobs)


def run(clone, work, jobs):
    tags, main_states = versions(clone)
    refs = tags + main_states
    by_ref = {ref: pins(clone, ref) for ref in refs}

    def cloned(repository):
        folder = work / 'repos' / (repository.removeprefix('https://github.com/').replace('/', '__') + '.git')
        if not folder.exists():
            subprocess.run(['git', 'clone', '-q', '--bare', repository, str(folder)], check=True)
        return folder

    def source(pin):
        _, _, repository, commit, path = pin
        repo = work / 'repos' / (repository.removeprefix('https://github.com/').replace('/', '__') + '.git')
        return extract(repo, commit, work / 'mods' / f'{repo.stem}-{commit[:12]}' / path.replace('/', '_'), path) / path

    def version(ref):
        sdk, own = extract(clone, ref, work / 'sdk' / ref), work / 'out' / ref
        own.mkdir(parents=True, exist_ok=True)
        listed = [dict(kind=pin[0], id=pin[1], root=str(source(pin).resolve())) for pin in by_ref[ref]]
        (own / 'pins.json').write_text(json.dumps(listed))
        for command in (
            [sys.executable, '-c', CHILD, str(own), str(work / 'op1_factory.json')],
            ['node', '--input-type=module', '-e', SITE, str(sdk / 'builder/core.mjs'), str(own)],
        ):
            done = subprocess.run(command, cwd=sdk, capture_output=True, text=True)
            if done.returncode:
                raise SystemExit(f'{ref}: {done.stderr[-2000:]}')
        native, site = (json.loads((own / name).read_text()) for name in ('native.json', 'site.json'))
        return ref, native[0] + site[0], {**native[1], **site[1]}

    factory = git(clone, 'show', 'upstream/main:profiles/opxy-1.2.1/content/op1_factory.json')
    (work / 'op1_factory.json').write_bytes(factory)
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        list(pool.map(cloned, sorted({pin[2] for listed in by_ref.values() for pin in listed})))
        for pin in sorted({pin for listed in by_ref.values() for pin in listed}):
            source(pin)
        results = list(pool.map(version, refs))
    stock = json.loads(git(clone, 'show', 'upstream/main:profiles/opxy-1.2.1.json'))['stock_content']
    files, mods = collections.defaultdict(set), set()
    for ref, found, failed in results:
        for name, why in failed.items():
            print(f'{ref} {name}: {why}', file=sys.stderr)
        for owner, path, size, digest in found:
            folder, name = path.split('/')[1:3]
            if name.lower() in {n.lower() for n in stock.get(folder, [])}:
                raise SystemExit(f'{ref} {owner}: {path} is a stock name')
            files[path.removeprefix('content/')].add((size, 'sha256:' + digest[:32]))
            mods.add(owner)
    document = {
        'comment': 'Generated by scripts/gen/old_mod_files.py: path in content/, then [bytes, SHA-256, first 128 bits]',
        'versions': tags,
        'main': main_states[-1][:12],
        'mods': len(mods),
        'files': {path: [list(v) for v in sorted(files[path])] for path in sorted(files)},
    }
    OUT.write_text(
        json.dumps(document, separators=(',', ':')).replace('"files":{', '"files":{\n').replace(']],"', ']],\n"')
        + '\n',
        encoding='utf-8',
    )
    print(
        f'{len(refs)} versions, {len(mods)} mods, {len(files)} paths, {sum(map(len, files.values()))} files, '
        f'{OUT.stat().st_size} bytes'
    )


if __name__ == '__main__':
    main()
