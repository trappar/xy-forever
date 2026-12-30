"""`xyf dev`: a full firmware image, booted once by default. For --persist see dev_persist.py.

Any os.ldr the device would boot from its library: usually Open-XY's own build (`python sdk.py build --stock-os STOCK
--out BUILD` writes BUILD/candidate/os.ldr and BUILD/candidate/content/: the catalog it extends and the machines' new
files), or any other image. Here:

  check  on the computer, before anything is sent, what the device checks of a library image when it boots one
         (file_boot.cpp admit; native/ldr.cpp inspect): an LDR stream within the staging buffer, every write inside
         the cold policy's allowed RAM and outside its protected ranges (target/boot/cold.cpp), entry 0x11a00000 on a
         stored instruction. The manifest's CRC-32 and SHA-256 are computed from the bytes sent
  which  "Open-XY build on 1.2.1" when the image is exactly Open-XY's assembly of the stock 1.2.1 image (Open-XY's
         tooling/firmware.py `assemble`, inverted: the stock records plus one module record at the profile's module
         base, every byte outside the profile's edit intervals the stock image's), "not Open-XY" when it is not, and
         "can't tell" without the stock os.ldr (`xyf stock-os`) or Open-XY's profile (--sdk) to compare with
  kind   one rule for every firmware added to the library, here and on the website (clients/ts/src/firmware.ts): an
         Open-XY build is kind open-xy and may ship content/; any other image is kind custom and boots as given (no
         content, packs or mods; target/records/store.hpp kind_custom). An image that is not Open-XY, or that xyf can't
         tell, is refused with content/
  push   one package transaction (package_store: staged, read back, published by one rename) of library entry
         xyf-dev. With content: os.ldr, content/... and a manifest marking it an assembled set (generation,
         needs_os, profile), so the content switch installs exactly its content/ files over the official set; its
         content retained as blobs. Without: a plain firmware entry: an Open-XY build is booted with the official
         content, a user image on whatever content/ holds. Replaced on every push; top-level files that did not change
         are moved over on the device, not sent
  boot   menu.converge mode 2 (device_jobs.py): for an Open-XY build, the base's content set first when it has none (the
         job for an OP-XY that never saved mods; [content], once) and the content switch; then the boot once; nothing
         saved changes, and the next plain power-on converges back to the saved setup

Every entry goes through the device's own checks too (the content switch's rules, the boot's admission)."""

import json
import stat
from pathlib import Path

from . import device_jobs, native_json, package_records, package_store
from .common import Refused, sha256_hex
from .device_client import SLOTS, current_state
from .ldr import parse_ldr, validate_memory
from .usb_proto_ids import MAX_FIRMWARE, MAX_LIBRARY, S_NOT_FOUND, TRANSPORT
from .xyf_entry import firmware_fields

STOCK_SHA256 = TRANSPORT['stock_os_ldr_sha256'][0]  # OS 1.2.1 (protocol/v1.json)
STOCK_BYTES = 2373336
PROFILE = 'opxy-1.2.1'  # Open-XY's profile of it: profiles/opxy-1.2.1.json in an Open-XY checkout
ENTRY = 'xyf-dev'
NAME = 'Development build (xyf)'
ENTRY_POINT = 0x11A00000
MAX_IMAGE = MAX_FIRMWARE  # the largest os.ldr a tool adds to the library (below file boot's read limit)
LIBRARY_MAX = MAX_LIBRARY  # library entries: a new one is refused at this many
# target/boot/cold_policy.inc (allowed, protected_ranges) in the product build (XYF_STACK_END: xyf_build.WIDE_STACK_END)
ALLOWED = ((0x08000000, 0x08040000), (0x11800000, 0x11C00000), (0x80000000, 0x90000000))
PROTECTED = (
    (0x0803E0C0, 0x0803E142),
    (0x11803000, 0x11804000),
    (0x8803D000, 0x8803D02A),
    (0x88A346A6, 0x88A3481C),
    (0x88A34AEC, 0x88A34D6C),
    (0x8A000000, 0x8A800000),
    (0x8AB00000, 0x8AB8C000),
    (0x8B000000, 0x8B800000),
)
OPEN_XY, OTHER, UNKNOWN = 'Open-XY build on 1.2.1', 'not Open-XY', "can't tell"  # which()
KIND_OPEN_XY, KIND_CUSTOM = 'open-xy', 'custom'  # manifest.json kind of an added firmware: entry_kind()
AS_GIVEN = 'boots as given: no content, packs or mods'
CONTENT_STATE = package_store.ROOT + '/content-state.json'


# -- on the computer --------------------------------------------------------------------------------------
def candidate(folder):
    """The candidate folder of an `sdk.py build` output folder (or any folder holding os.ldr)."""
    folder = Path(folder)
    for found in (folder / 'candidate', folder):
        if (found / 'os.ldr').is_file():
            return found
    raise Refused(
        '%s holds no candidate/os.ldr or os.ldr: give the folder `sdk.py build --out FOLDER` wrote, or an os.ldr'
        % folder
    )


def check_sdk_build(folder, image, content):
    """Check the bytes we will upload, not a second read of a possibly changing build directory.

    Open-XY tooling/native.py (a92299c) lists candidate files in manifest.json and writes verification.json
    after rebuilding. The local records detect incomplete or mixed builds, not the origin of an image.
    """

    def unique(pairs):
        fields = dict(pairs)
        if len(fields) != len(pairs):
            raise ValueError('duplicate field')
        return fields

    def record(name):
        try:
            data = json.loads((folder / name).read_bytes(), object_pairs_hook=unique)
            if not isinstance(data, dict):
                raise ValueError('expected an object')
            return data
        except (OSError, ValueError, RecursionError) as error:
            raise Refused('incomplete Open-XY build: cannot read %s (%s)' % (name, error)) from None

    manifest, verified = record('manifest.json'), record('verification.json')
    image_sha = sha256_hex(image)
    files = manifest.get('files')
    target = manifest.get('target')
    if (
        type(manifest.get('schema')) is not int
        or manifest['schema'] != 1
        or not isinstance(files, dict)
        or not isinstance(target, str)
        or not target
        or verified.get('target') != target
        or verified.get('fresh_source_rebuild_matches') is not True
        or verified.get('original_entry_preserved') is not True
        or verified.get('os_sha256') != image_sha
    ):
        raise Refused('Open-XY verification does not match this build')
    expected = {'candidate/os.ldr': image_sha}
    expected.update(('candidate/content/' + name, sha256_hex(data)) for name, data in content.items())
    if {key: digest for key, digest in files.items() if key.startswith('candidate/')} != expected:
        raise Refused('Open-XY manifest does not match the candidate image and content')


def sdk_build_lists(folder, image, content):
    """True when folder is an `sdk.py build` output whose manifest.json, for stock OS 1.2.1, lists exactly this image and
    content. A build with full memory or fast memory moves and adds boot records, so it can't be compared with stock record
    by record (open_xy_build); its own list says what it is, as build.json does for a builder ZIP (open_xy_zip)."""
    folder = Path(folder)
    if folder.is_file():
        return False
    try:
        manifest = json.loads((folder / 'manifest.json').read_bytes())
    except (OSError, ValueError, RecursionError):
        return False
    if not isinstance(manifest, dict) or manifest.get('schema') != 1 or manifest.get('target') != PROFILE:
        return False
    files = manifest.get('files')
    expected = {'candidate/os.ldr': sha256_hex(image)}
    expected.update(('candidate/content/' + name, sha256_hex(data)) for name, data in content.items())
    return isinstance(files, dict) and {k: v for k, v in files.items() if k.startswith('candidate/')} == expected


def refuse_chained_folder(path):
    """One shortcut has two visible ends. A second can hide an intermediate SDK candidate and its records."""

    def linked(directory):
        info = directory.lstat()
        return stat.S_ISLNK(info.st_mode) or getattr(info, 'st_reparse_tag', None) == getattr(
            stat, 'IO_REPARSE_TAG_MOUNT_POINT', -1
        )

    if linked(path) and linked(path.parent / path.readlink()):
        raise Refused('chained directory links: pass the build folder directly for --persist')


def read_build(folder, *, persist=False, watch=False):
    """(os.ldr bytes, {path under content/: bytes}) of a build's candidate folder, or of an os.ldr file (no content)."""
    supplied = Path(folder).absolute()
    folder = supplied.resolve(strict=True) if persist else supplied
    if not (watch and persist) and folder.is_file():
        return folder.read_bytes(), {}
    found = candidate(folder)
    if watch and persist and found == folder:
        raise Refused('the watched build no longer holds candidate/os.ldr')
    builds = []
    if persist:
        refuse_chained_folder(supplied)
        if found != folder:
            refuse_chained_folder(found)
            builds.append(folder)
        # Both latest -> BUILD/candidate and BUILD/candidate -> elsewhere belong to BUILD.
        # If one build links into another, the same upload must agree with both sets of records.
        found = found.resolve(strict=True)
        for path in (supplied, found):
            if path == path.parent / 'candidate' and any(
                (path.parent / name).exists() for name in ('analysis', 'manifest.json', 'verification.json')
            ):
                parent = path.parent.resolve(strict=True)
                if parent not in builds:
                    builds.append(parent)
    content = found / 'content'
    others = sorted(p.name for p in found.iterdir() if p.name not in ('os.ldr', 'content'))
    if others:
        raise Refused('%s holds files xyf dev does not know: %s' % (found, ', '.join(others)))
    files = {}
    if content.is_dir():
        files = {p.relative_to(content).as_posix(): p.read_bytes() for p in sorted(content.rglob('*')) if p.is_file()}
    image = (found / 'os.ldr').read_bytes()
    for build in builds:
        check_sdk_build(build, image, files)
    return image, files


def read_profile(sdk):
    """Open-XY's profile of stock OS 1.2.1 from an Open-XY checkout."""
    path = Path(sdk) / 'profiles' / (PROFILE + '.json')
    try:
        profile = json.loads(path.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        raise Refused('no Open-XY profile at %s: run xyf from your Open-XY checkout or give --sdk DIR' % path) from None
    if profile.get('stock_sha256') != STOCK_SHA256:
        raise Refused('%s is not the profile of stock OS 1.2.1' % path)
    return profile


def read_stock(path):
    """The stock OS 1.2.1 os.ldr at path, checked by size and SHA-256."""
    try:
        stock = Path(path).read_bytes()
    except OSError:
        raise Refused('no stock OS 1.2.1 at %s: run `xyf stock-os` (it copies it from your OP-XY)' % path) from None
    if len(stock) != STOCK_BYTES or sha256_hex(stock) != STOCK_SHA256:
        raise Refused('%s is not the stock OS 1.2.1 os.ldr (size or SHA-256 differs)' % path)
    return stock


def check_image(image):
    """Refused unless the device would admit image from its library (file_boot.cpp admit, native/ldr.cpp inspect)."""
    if not 32 <= len(image) <= MAX_IMAGE:
        raise Refused('the os.ldr is %d bytes: XY Forever boots 32 to %d' % (len(image), MAX_IMAGE))
    try:
        records = parse_ldr(image)
    except ValueError as error:
        raise Refused('the os.ldr is not an OS image (%s)' % error) from None
    if records[-1].target != ENTRY_POINT:
        raise Refused(
            'the os.ldr starts at %#x: XY Forever boots images that start at %#x' % (records[-1].target, ENTRY_POINT)
        )
    try:
        validate_memory(records, ALLOWED, PROTECTED)
    except ValueError as error:
        raise Refused('the os.ldr writes where XY Forever never loads an image (%s)' % error) from None


def open_xy_build(image, stock, profile):
    """True when image is exactly Open-XY's assembly of stock: the stock records with the profile's edits, plus one
    module record at the profile's module base before FINAL, and nothing else changed."""
    blocks, records = parse_ldr(stock), parse_ldr(image)
    if len(blocks) != profile['stock_records'] or len(records) != len(blocks) + 1:
        return False
    at, module = blocks[-1].offset, records[-2]
    if (
        module.offset != at
        or module.flags != 4
        or module.target != profile['module_base']
        or not 0 < module.count <= profile['reserved_bytes']
        or len(image) != len(stock) + 16 + module.count
    ):
        return False
    restored = bytearray(image[:at] + image[at + 16 + module.count :])
    restored[:16] = stock[:16]
    for patch in profile['patches']:
        offset = int(patch['file_offset'], 16)
        restored[offset : offset + patch['length']] = bytes.fromhex(patch['before'])
    return restored == stock


def which(image, stock_path, sdk):
    """OPEN_XY when image is Open-XY's build on the stock image at stock_path with sdk's profile, OTHER when it is not,
    UNKNOWN when either is not there to compare with."""
    try:
        stock, profile = read_stock(stock_path), read_profile(sdk)
    except Refused:
        return UNKNOWN
    return OPEN_XY if open_xy_build(image, stock, profile) else OTHER


def entry_kind(image, content, stock_path, sdk, folder=None):
    """The manifest kind of an added firmware: KIND_OPEN_XY for an Open-XY build, else KIND_CUSTOM (it boots as given),
    or Refused for content/ shipped with an image that is not Open-XY or that can't be told. folder: the build folder
    given, whose own list tells a build that the comparison with stock can't (sdk_build_lists)."""
    found = which(image, stock_path, sdk)
    if found == OPEN_XY or (folder is not None and sdk_build_lists(folder, image, content)):
        return KIND_OPEN_XY
    if content and found == OTHER:
        raise Refused(
            'the os.ldr is not an Open-XY build on stock OS 1.2.1, so it boots as given: remove content/ from the build'
        )
    if content:
        raise Refused(
            "xyf can't tell whether the os.ldr is an Open-XY build, and only one may ship content/: run `xyf stock-os` "
            'and give --sdk DIR (your Open-XY checkout), or remove content/'
        )
    return KIND_CUSTOM


def entry_files(image, content, kind, needs_os=None, *, slot=None, loader=None, name=None):
    """The library entry: os.ldr, content/..., manifest.json and files.sha256. kind is the manifest's (entry_kind):
    only an Open-XY build carries content. With content, an assembled set (its content/ files go over the official
    set), or with slot the content the save installs; without, a plain firmware entry. loader: whether it loads mods from
    files (yes: XY Forever starts it on its own set of them, dev_mods.py; None: not known). Its manifest is the one
    the website writes for the same image and name (clients/ts/src/firmware.ts firmwareFiles). name: the name shown
    (xyf dev --name), in the place of the entry's own."""
    if kind not in (KIND_OPEN_XY, KIND_CUSTOM):
        raise ValueError('kind must be open-xy or custom')
    if content and kind != KIND_OPEN_XY:
        raise Refused('only an Open-XY build ships content/: this one boots as given')
    digest = sha256_hex(image)
    files = {'os.ldr': image, **{'content/' + rel: data for rel, data in content.items()}}
    fields = firmware_fields(name or NAME, digest[:12], kind, image)
    if slot:
        # A standalone base with its own content can be picked again from Firmware.
        fields.update(name=name or slot_name(slot), source='xyf-persist')
        if content:
            fields.update(content='development')
    elif content:
        fields.update(needs_os=needs_os or STOCK_SHA256, generation='dev-' + digest[:12], profile=PROFILE)
    if loader is not None:
        fields.update(loader='yes' if loader else 'no')
    files[package_records.NATIVE] = package_records.document(fields)
    try:
        files['files.sha256'] = package_store.list_text(files)
        package_store.validate(files)
    except ValueError as error:  # a path the package rules refuse (ListError, StoreError)
        raise Refused('the build cannot be a library entry: %s' % error) from None
    return files


def slot_name(slot):
    """A --persist slot's name, Development A/B/C (the website keeps these names for xyf: firmware.ts)."""
    return 'Development ' + slot[-1].upper()


# -- on the OP-XY -----------------------------------------------------------------------------------------
def stock_entries(dev, needs_os=None):
    """The library entries whose os.ldr is needs_os (by their manifest's sha256; no assembled set), or Refused."""
    code, names = package_store.library(dev)
    if code:
        raise Refused('the library could not be read (%s)' % device_jobs.plain(code))
    found = []
    for name in names:
        if name == ENTRY:
            continue
        code, data = dev.read_all('%s/%s/%s' % (package_store.LIBRARY, name, package_records.NATIVE), limit=4096)
        if code:
            continue
        try:
            fields = package_records.parse(data)
        except ValueError:
            continue
        if (
            fields.get('sha256') == (needs_os or STOCK_SHA256)
            and 'generation' not in fields
            and 'content' not in fields
        ):
            found.append(name)
    if not found:
        raise Refused("the OP-XY's library has no stock OS 1.2.1 (XY Forever adds it on its first start)")
    return found


def preflight(dev, needs_os=None, kind=KIND_OPEN_XY):
    """Refused when xyf-dev is the OP-XY's default. True when the boot once starts with the content set's job: an
    Open-XY build, the official content and no stock OS 1.2.1 entry with a content list (an OP-XY that never saved
    mods). A user image boots on whatever content is there: never."""
    slots = {}
    for path in SLOTS:
        code, body = dev.read_file(path)
        slots[path] = body if code == 0 else None
    state = current_state(slots)
    if state and state[2].get('default') == ENTRY:
        raise Refused('%s is the startup firmware on the OP-XY: pick another startup firmware first' % ENTRY)
    code, folders = package_store.library(dev)
    if code and code != S_NOT_FOUND:
        raise Refused('the library could not be read (%s)' % device_jobs.plain(code))
    if ENTRY not in folders and len(folders) >= LIBRARY_MAX:
        # A new entry past this many: the menu's library scan (target/boot/library.cpp) would drop another one.
        raise Refused('your OP-XY has %d firmwares, as many as it holds: delete one on its Firmware page' % LIBRARY_MAX)
    if kind != KIND_OPEN_XY:
        return False
    code, head = dev.read_file(CONTENT_STATE, 0, 256)
    if code == 0 and (native_json.content_state_head(head) or {}).get('state') != 'official':
        return False
    return not any(
        dev.read_file('%s/%s/content.sha256' % (package_store.LIBRARY, b), 0, 16)[0] == 0
        for b in stock_entries(dev, needs_os)
    )


def push(dev, files, detail=lambda line: None):
    """One package transaction: the content retained as blobs, then the entry published. The phase's note."""
    target = '%s/%s' % (package_store.LIBRARY, ENTRY)
    with package_store.Session(dev) as session:
        keep, removed = session.replace(target, files, keep_unchanged=True)
    sent = [rel for rel in files if rel not in keep]
    detail('%s: sent %s; kept %d; blobs collected %d' % (ENTRY, ', '.join(sorted(sent)), len(keep), removed))
    image = 'os.ldr unchanged' if 'os.ldr' in keep else 'os.ldr %d KB' % (len(files['os.ldr']) // 1024)
    total = sum(1 for rel in files if rel.startswith('content/'))
    changed = sum(1 for rel in sent if rel.startswith('content/'))
    kind = package_records.parse(files[package_records.NATIVE]).get('kind')
    if total:
        content = '%d of %d content files sent' % (changed, total)
    else:
        content = 'the official content' if kind == KIND_OPEN_XY else AS_GIVEN
    return 'pushed %s: %s, %s, %s' % (ENTRY, kind, image, content)


def start(dev):
    """menu.converge mode 2 of the entry: None, or the phase's refusal note."""
    code, _ = package_store.unless_busy(dev, lambda: device_jobs.converge(dev, device_jobs.ONCE, ENTRY))
    return 'refused: %s' % device_jobs.plain(code) if code else None


def content(dev, detail=lambda line: None, poll=0.25):
    """The boot once's first job, the base's content set: (True, note) once it is done, else (False, why)."""
    refused = start(dev)
    if refused:
        return False, refused
    seen, done = None, (True, 'recorded the 1.2.1 content (once)')
    while True:
        try:
            code, f = device_jobs.converge(dev, device_jobs.REPORT)
        except (OSError, TimeoutError):  # USB went away: past the content set, the menu closed to start the boot
            return done
        if code:
            return False, device_jobs.plain(code)
        if f['state'] == device_jobs.ENDED:
            return False, 'the OP-XY stayed in its menu: %s' % (f['reason'] or 'no reason given')
        if f['state'] == device_jobs.BOOTING or (seen and f['job'] != seen):
            return done
        if f['job']:
            code, j = device_jobs.job_status(dev, f['job'])
            if not code and j['detail'].startswith('content '):
                if j['phase'] == device_jobs.DONE:
                    return done
                seen = f['job']
                detail('job %d (content set): %s' % (f['job'], device_jobs.describe(j)))
        device_jobs.transport.pause(dev.t, poll)


def boot(dev, detail=lambda line: None, started=False):
    """menu.converge mode 2 of the entry (unless started), followed until USB goes away: (booted, the phase's note)."""
    refused = None if started else start(dev)
    if refused:
        return False, refused
    booted, why = device_jobs.follow(dev, detail)
    if not booted:
        return False, why
    return True, '%s started once; the next plain start goes back to the saved setup' % ENTRY


def run(dev, files, out=print, detail=lambda line: None, content_first=False):
    """push, content (content_first: the base's content set, once) and boot on a connected, ready OP-XY. The
    exit code: 0 booted, 1 not."""
    phases = device_jobs.Phases(out, 'xyf dev', detail)

    def pushed():
        try:
            return True, push(dev, files, detail)
        except package_store.StoreError as error:  # the OP-XY refused a step of the transaction
            return False, 'failed: %s' % error

    booted = phases.run('push', pushed)
    if booted and content_first:
        booted = phases.run('content', lambda: content(dev, detail))
    booted = booted and phases.run('boot', lambda: boot(dev, detail, started=content_first))
    phases.total()
    return 0 if booted else 1
