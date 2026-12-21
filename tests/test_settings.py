"""The settings record (/yaffs2/xy-forever/settings.json) and the confirm gate, target/records/settings.hpp, on the
host (tests/native/xyf_settings_test.cpp): defaults when absent (confirm on, PLAY held, MTP + Serial), exact values (usb=mtp from before MTP alone: MTP + Serial), round trip, a record with the old
knob= key, one before power_on / usb (#21), a newer format (the defaults, newer set), the page rows and their texts,
and the gate (only
a real PLAY / STOP answers; injected keys and releases are ignored; 30 s bound, wrap-safe)."""

import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class SettingsTests(unittest.TestCase):
    def test_usb_mode_and_power_on_reach_the_product(self):
        """#191: the product's one USB start of a menu waits (bounded) for settings.json, then always starts the composite
        (MTP + serial), whatever USB mode says: never a driver change within a boot. The mode is enforced live in our
        own code: MTP refuses every serial request but hello (serial_off; hello serial=off, the MTP tunnel aside),
        Serial makes the MTP responder refuse every operation but GetDeviceInfo. A reads Menu at power-on
        with the default's check (settings.json, else settings.old) before it builds the check's status in the same
        scratch, and B opens the menu only for always after a good check. (The simulator has no composite:
        the simulator checked the rest until #233.)"""
        composite = (ROOT / 'target/menu/usb_service_composite.ipp').read_text()
        self.assertNotIn('settings()', composite)
        self.assertIn('    const bool trial = true;\n#endif', composite)
        self.assertIn('mu::begin(mu::stock_port())', composite)
        self.assertNotIn('kConfigMtp', (ROOT / 'target/usb/mtp_usb.cpp').read_text())  # #186's MTP alone: gone
        settings = (ROOT / 'target/menu/usb_service_settings.ipp').read_text()
        self.assertIn('bool serial_off() { return settings_record.usb == xs::usb_mtp_only; }', settings)
        self.assertIn('bool mtp_off() { return settings_record.usb == xs::usb_serial; }', settings)
        session = (ROOT / 'target/menu/usb_service_mtp_session.ipp').read_text()
        self.assertIn('xy_forever::usb_service::mtp_off() ? mr::r_access_denied : 0; // #191', session)
        self.assertIn('m.responder.refuse(boot_running() ? uint16_t(mr::r_device_busy) : off);', session)  # #456
        home_text = (ROOT / 'target/menu/usb_service_home.ipp').read_text()
        self.assertIn('off = type != P::t_hello && serial_refuses(type);', home_text)
        self.assertIn('else if (off) status_only(type, seq, P::s_serial_off);', home_text)
        home = (ROOT / 'target/menu/usb_service_home.ipp').read_text()
        wait = home.index(
            'if (usb_deferred && !settings_load() && now() - usb_deferred_ms < usb_settings_ms) return 0;'
        )
        self.assertLess(
            wait,
            home.index(
                'if (usb_deferred) {\n        usb_deferred = 0;\n        usb_begin();\n        return 0;\n    }'
            ),
        )
        a_menu = (ROOT / 'target/boot/file_boot_a_menu.ipp').read_text()
        self.assertLess(
            a_menu.index('a_settings(storage, mounted, settings)'), a_menu.index('xyf_boot::CheckStatus& s = ')
        )
        b_menu = (ROOT / 'target/boot/file_boot_b_menu.ipp').read_text()
        self.assertIn(
            '} else if ((reason == reason_ok || reason == reason_content) &&\n'
            '                   b_status().power_on == xyf::settings::power_always)',
            b_menu,
        )

    def test_the_spec_names_what_the_device_names(self):
        """#516: the spec's settings (protocol/v1.json `settings`: what the web app and xyf show) are the device's
        Settings rows, sections, values and settings.json words, in settings.set's order (settings.hpp usb_row)."""
        import json
        import re

        hpp = (ROOT / 'target/records/settings.hpp').read_text()

        def words(name):
            body = re.search(r'%s(?:\[[a-z_]*\])?\s*=\s*\{(.*?)\};' % re.escape(name), hpp, re.S).group(1)
            return re.findall(r'"([^"]*)"', body)

        spec = json.loads((ROOT / 'protocol/v1.json').read_text())['settings']['items']
        rows, sections = words('row_names'), words('section_names')
        options = {'power_on': 'power_on_options', 'usb': 'usb_options', 'confirm': 'confirm_options'}
        options.update(saver='saver_options', workspaces='workspaces_options')
        # Row order from row_power_on (0): power_on, usb, confirm, saver, workspaces (#508); sections start-up, USB,
        # USB, screen, start-up (the page puts workspaces under menu at power-on).
        self.assertEqual([s['label'] for s in spec], rows[0:5])
        self.assertEqual([s['section'] for s in spec], [sections[i] for i in (0, 1, 1, 2, 0)])
        for s in spec:
            self.assertEqual([v['label'] for v in s['values']], words(options[s['name']]), s['name'])
        self.assertEqual([v['word'] for v in spec[1]['values']], words('usb_values'))
        self.assertEqual([v['word'] for v in spec[3]['values']], words('saver_values'))
        self.assertIn('{"play", "always"}', hpp)
        self.assertEqual([v['word'] for v in spec[0]['values']], ['play', 'always'])


if __name__ == '__main__':
    unittest.main()
