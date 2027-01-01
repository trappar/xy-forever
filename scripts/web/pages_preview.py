"""preview.yml: match a CI run to an open PR and stage its untrusted static files outside the checkout."""

import hashlib
import json
import os
import re
import stat
import subprocess
from pathlib import Path
from zipfile import ZipFile

MAX_BYTES = 64 << 20


def pull_number(run, pulls):
    # workflow_run.pull_requests can be empty for a fork. Never take a PR number from the artifact.
    for pr in pulls:
        head = pr['head']
        if (
            pr['state'] == 'open'
            and pr['base']['ref'] == 'main'
            and head['repo']
            and head['repo']['id'] == run['head_repository']['id']
            and head['ref'] == run['head_branch']
            and head['sha'] == run['head_sha']
        ):
            return pr['number']
    return None


def unpack(archive, site, sha):
    """Write new regular files only. Wrangler treats _worker.js (file or directory) as code."""
    site.mkdir()
    remaining = MAX_BYTES
    with ZipFile(archive) as z:
        for item in z.infolist():
            parts = item.filename.split('/')
            remaining -= item.file_size
            if (
                remaining < 0
                or not all(re.fullmatch(r'[A-Za-z0-9_-][A-Za-z0-9_.-]*', part) for part in parts)
                or stat.S_IFMT(item.external_attr >> 16) not in (0, stat.S_IFREG)
                or parts[0].lower() in ('functions', 'wrangler.toml', 'wrangler.json', 'wrangler.jsonc')
                or (parts[0].startswith('_') and item.filename != '_headers')
            ):
                raise ValueError('Unexpected file or oversized preview')
            dest = site.joinpath(*parts)
            dest.parent.mkdir(parents=True, exist_ok=True)
            with dest.open('xb') as out:
                out.write(z.read(item))
    pin = json.loads((site / 'canary/release.json').read_bytes())
    image = (site / 'canary/os.ldr').read_bytes()
    if (
        not (site / 'index.html').is_file()
        or pin['channel'] != 'preview'
        or pin['commit'] != sha
        or pin['sha256'] != hashlib.sha256(image).hexdigest()
    ):
        raise ValueError('Preview does not match the CI run')


def api(path, *args):
    return subprocess.check_output(['gh', 'api', 'repos/%s/%s' % (os.environ['GITHUB_REPOSITORY'], path), *args])


def main():
    run = json.loads(Path(os.environ['GITHUB_EVENT_PATH']).read_text())['workflow_run']
    artifacts = json.loads(api('actions/runs/%d/artifacts?name=pages-preview' % run['id']))['artifacts']
    if not artifacts:
        print('CI did not build a preview.')
        return
    (artifact,) = artifacts
    if artifact['name'] != 'pages-preview' or artifact['expired'] or artifact['size_in_bytes'] > MAX_BYTES:
        raise ValueError('Unexpected, expired or oversized artifact')
    head = '%s:%s' % (run['head_repository']['owner']['login'], run['head_branch'])
    pulls = json.loads(api('pulls', '-X', 'GET', '-f', 'head=' + head, '-f', 'base=main', '-f', 'state=open'))
    number = pull_number(run, pulls)
    if not number:
        print('No open pull request at this commit.')
        return
    temp = Path(os.environ['RUNNER_TEMP'])
    archive = temp / 'preview.zip'
    archive.write_bytes(api('actions/artifacts/%d/zip' % artifact['id']))
    unpack(archive, temp / 'site', run['head_sha'])
    with Path(os.environ['GITHUB_OUTPUT']).open('a') as output:
        print('pr=%d' % number, file=output)


if __name__ == '__main__':
    main()
