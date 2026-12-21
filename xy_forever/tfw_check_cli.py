"""The firmware check CLI: is a .tfw (or a cut of one) on the device official, by processor B's OTP keys."""

import json
import struct

from . import usb_proto as P

REASONS = ('pass', 'read', 'not_package', 'key_index', 'no_otp', 'public_key', 'signature', 'decrypt', 'directory')


def configure(sub):
    parser = sub.add_parser('tfw-check', help="check an official firmware cut with the device's own OTP keys")
    parser.add_argument('path')


def command(dev, args, timeout):
    kind = P.ids.TFW_CHECK
    code, body = dev.call(kind, args.path.encode('utf-8') + b'\0', timeout=timeout)
    _, fields = P.decode_reply(kind, struct.pack('<I', code) + body)
    report = dict(status=P.status_name(code))
    if fields:
        reason = fields['reason']
        report.update(
            verdict='pass' if fields['verdict'] == 0 else 'fail',
            reason=REASONS[reason] if reason < len(REASONS) else 'reason_%d' % reason,
            public_key_sha256=fields['public_key_sha256'].hex(),
        )
    print(json.dumps(report))
    return code or (0 if report['verdict'] == 'pass' else 1)
