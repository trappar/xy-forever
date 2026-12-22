"""Library metadata read and the scratch-entry check for the device pass."""

from xy_forever import package_records
from xy_forever.xyf_entry import firmware_document


def change(self, scratch_info, scratch_id, fail):
    before = self.state['window1']
    label = 'Pass %s' % (self.folder.name[-24:] if self.folder else 'plan')
    local = self.artifact('scratch-manifest.json')
    local.write_bytes(firmware_document(label, '0', 'unverified', b'scratch'))
    self.ok(['put-file', local, scratch_info, '--yes-write'])
    usb, server = self.settled(before, 'library-change')
    if server['b_window'] != 3:
        raise fail('op 9 answered %s (3 = it closed the open window)' % server['b_window'])
    if usb.get('crash_restarts') != self.state['crashes1']:
        raise fail(
            'crash restarts %s -> %s: the device restarted' % (self.state['crashes1'], usb.get('crash_restarts'))
        )
    entry = [i for i in self.menu_catalog('catalog.bin')['items'] if i['id'] == scratch_id]
    if not entry or entry[0]['name'] != label:
        raise fail(
            'menu catalog: %s is %s, expected the name %r'
            % (scratch_id, entry[0]['name'] if entry else 'missing', label)
        )
    return 'menu shows %s = %r without a restart (removed again by scratch-cleanup)' % (scratch_id, label)


def read_metadata(self, folder, artifact, extra, fail):
    path = '%s/%s' % (folder, package_records.NATIVE)
    data = self.read(path, '%s-%s' % (artifact, package_records.NATIVE), *extra)
    if data is None:
        return {}
    try:
        return {key: value.strip() for key, value in package_records.values(data).items()}
    except ValueError as error:
        raise fail('%s: %s' % (path, error)) from error
