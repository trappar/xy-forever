"""The spec's `settings` section (#516; split out of scripts/gen/protogen.py, which imports it): every setting
`settings.get` reports and `settings.set` changes, with the device's own names, one plain sentence on what each setting
is for and a few words on what each value does, checked against those two commands and generated into the host
module, the TypeScript module and the settings commands' docs leaf, so the web app, the client and xyf show the same
words."""

import json

VALUE_DOC = 50  # a value's few words: beside its label on one line of the web app's Settings page

KEYS = {
    'settings': ({'doc', 'items'}, set()),
    'setting': ({'name', 'section', 'label', 'doc', 'values'}, {'note'}),
    'setting_value': ({'word', 'label', 'doc'}, set()),
}


def check_settings(c, spec):
    """The section's shape; its settings are settings.set's `setting` values in order, each with as many values as
    the settings.get field of its name allows."""
    s = spec['settings']
    if not c.obj(s, 'settings', 'settings'):
        return
    by_name = {cmd['name']: cmd for cmd in spec['commands']}
    if 'settings.get' not in by_name or 'settings.set' not in by_name:
        c.fail('settings', 'needs the commands settings.get and settings.set')
        return
    reply = {f['name']: f for f in by_name['settings.get']['reply']['fields']}
    setting = next(f for f in by_name['settings.set']['request']['fields'] if f['name'] == 'setting')
    names = [item.get('name') for item in s['items']]
    if names != [setting['values'][str(i)] for i in range(len(setting['values']))]:
        c.fail('settings.items', "the names must be settings.set's `setting` values, in order")
    for i, item in enumerate(s['items']):
        where = 'settings.items[%d]' % i
        if not c.obj(item, 'setting', where):
            continue
        field = reply.get(item['name'])
        if field is None or 'range' not in field:
            c.fail(where, 'settings.get has no field %r with a range' % item['name'])
            continue
        if len(item['values']) != field['range'][1] + 1 or field['range'][0] != 0:
            c.fail(where, 'its values must be 0..%d, as settings.get %s' % (field['range'][1], item['name']))
        for j, v in enumerate(item['values']):
            c.obj(v, 'setting_value', '%s.values[%d]' % (where, j))
        c.unique([v.get('word') for v in item['values']], where + '.values', 'word')
        for text in [item['doc'], item.get('note', '.')]:
            if not text.endswith('.'):
                c.fail(where, "a setting's doc and note are one sentence each, ending in a full stop: %r" % text)
        for v in item['values']:
            text = v.get('doc', '')
            if text.endswith('.') or text[:1].isupper() or len(text) > VALUE_DOC:
                c.fail(
                    where,
                    "a value's doc is a few words, lowercase, no full stop, at most %d bytes (or empty "
                    'where its label says it all): %r' % (VALUE_DOC, text),
                )


def render_py(spec):
    s = spec['settings']
    out = ['', '# The device settings (settings.get, settings.set). %s' % s['doc'], 'SETTINGS = (']
    for item in s['items']:
        out.append(
            '    dict(name=%r, section=%r, label=%r, doc=%r, note=%r, values=('
            % (item['name'], item['section'], item['label'], item['doc'], item.get('note', ''))
        )
        out += ['        dict(word=%r, label=%r, doc=%r),' % (v['word'], v['label'], v['doc']) for v in item['values']]
        out.append('    )),')
    out.append(')')
    return out


def render_ts(spec, comment):
    s = spec['settings']
    out = [
        '',
        '// ---- the device settings ------------------------------------------------------------------------',
        comment('The device settings (`settings.get`, `settings.set`). ' + s['doc']),
        'export interface SettingValue { readonly word: string; readonly label: string; readonly doc: string }',
        'export interface SettingSpec { readonly name: SettingName; readonly section: string; '
        'readonly label: string; readonly doc: string; readonly note: string; readonly values: readonly SettingValue[] }',
        'export type SettingName = %s;' % ' | '.join(json.dumps(item['name']) for item in s['items']),
        'export const SETTINGS: readonly SettingSpec[] = [',
    ]
    for item in s['items']:
        out.append(
            '  { name: %s, section: %s, label: %s, doc: %s, note: %s, values: ['
            % tuple(json.dumps(item.get(k, '')) for k in ('name', 'section', 'label', 'doc', 'note'))
        )
        out += [
            '    { word: %s, label: %s, doc: %s },' % tuple(json.dumps(v[k]) for k in ('word', 'label', 'doc'))
            for v in item['values']
        ]
        out.append('  ] },')
    out.append('];')
    return out


def render_md(spec):
    s = spec['settings']
    md = [
        '',
        '### Settings',
        '',
        s['doc'],
        '',
        '| `setting` | Setting | Value | Name | What it does |',
        '|---|---|---|---|---|',
    ]
    for i, item in enumerate(s['items']):
        for j, v in enumerate(item['values']):
            head = '%d `%s`' % (i, item['name']) if j == 0 else ''
            what = ' '.join(filter(None, ['%s (%s)' % (item['label'], item['section']), item['doc'], item.get('note')]))
            what = what if j == 0 else ''
            md.append('| %s | %s | %d `%s` | %s | %s |' % (head, what, j, v['word'], v['label'], v['doc']))
    return md
