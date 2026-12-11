"""Package metadata: manifest.json, the package's native JSON record.

Strict package admission uses xyf_entry.parse_manifest on the bounded JSON adapter's text view. Keep the original
bytes for files.sha256 and journal source checks before requesting this view.
"""

from pathlib import Path

from . import native_json

NATIVE = 'manifest.json'


def record_name(names):
    """manifest.json when the names hold it, else None."""
    names = set(names)
    return NATIVE if NATIVE in names else None


def local_name(folder):
    """manifest.json when the folder holds it, else None; a non-file there is refused."""
    path = Path(folder) / NATIVE
    try:
        path.lstat()
    except FileNotFoundError:
        return None
    if not path.is_file():
        raise native_json.RecordError('%s: expected a regular package record' % path)
    return NATIVE


def text_view(data, name=NATIVE):
    try:
        return native_json.package_text(data)
    except native_json.RecordError as error:
        raise native_json.RecordError('%s: %s' % (name, error)) from error


def view_values(view):
    """A text view's fields (key=value lines)."""
    return dict(
        line.split('=', 1)
        for line in view.decode('utf-8', 'replace').splitlines()
        if '=' in line and not line.startswith('#')
    )


def values(data, name=NATIVE):
    """All fields, including the link/patch extras."""
    return view_values(text_view(data, name))


def read_values(folder):
    folder = Path(folder)
    name = local_name(folder)
    if name is None:
        raise FileNotFoundError('%s: no manifest.json' % folder)
    return values((folder / name).read_bytes(), name)


def parse(data, name=NATIVE):
    from .xyf_entry import parse_manifest

    return parse_manifest(text_view(data, name))


def document(fields, extra=()):
    """Encode canonical typed metadata using the existing package field rules and ordering."""
    from .xyf_entry import manifest_text

    return native_json.package_document(view_values(manifest_text(fields, extra).encode('ascii')))
