"""Package metadata: manifest.json, the package's native JSON record.

Strict package admission reads the record's fields (native_json.package_fields) through xyf_entry.manifest_fields, as
the firmware does. Keep the original bytes for files.sha256 and journal source checks.
"""

from . import native_json

NATIVE = 'manifest.json'


def record_name(names):
    """manifest.json when the names hold it, else None."""
    names = set(names)
    return NATIVE if NATIVE in names else None


def values(data, name=NATIVE):
    """All fields as text, including the link/patch extras."""
    try:
        return native_json.package_fields(data)
    except native_json.RecordError as error:
        raise native_json.RecordError('%s: %s' % (name, error)) from error


def parse(data, name=NATIVE):
    from .xyf_entry import manifest_fields

    return manifest_fields(values(data, name))


def document(fields, extra=()):
    """Encode canonical typed metadata using the existing package field rules and ordering."""
    from .xyf_entry import manifest_values

    return native_json.package_document(manifest_values(fields, extra))
