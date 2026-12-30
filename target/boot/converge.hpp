#ifndef XYF_CONVERGE_HPP
#define XYF_CONVERGE_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
#include "records/config.hpp"
#include "records/store.hpp"
#include "../../native/json.hpp"
// Converge before boot. The device boots once its actual state is the state its inputs ask for. The input: the
// saved base. The actual state: the saved record (config.json), the library's default and which content is installed.
// plan() compares the two and returns only the operations still needed, always in this order: switch (the target's
// content), record (config.json), default (the target); the boot follows. A switch always brings the record and the
// default after it: the config job ends the switch's journal. With no setup saved the default boots as it is, once its
// own content is installed: a boot once of another entry (xyf dev) leaves that entry's content, so the plan is the
// switch back alone (no record; the switch ends its journal). Running a plan and planning again returns nothing
// (tests/native/converge_test.cpp). xyf_mods_io's converge sequence runs the plan.
// Pure and header-only: static functions (an inline, weak function is a register call on Blackfin).
namespace xyf { namespace converge {
enum Op : uint32_t { op_switch = 2, op_record = 4, op_default = 8 };
struct Inputs {
    const char* startup; // the library entry the next boot starts
};
struct Actual {
    const config::Record* record;            // the saved record (state present; else no setup is saved)
    const char* default_id;                  // the library's default entry ("": none)
    uint32_t startup_installed;                 // the base's content is installed
    uint32_t default_installed;              // the default's content is installed
    uint32_t catalog_changed; // A's doubt_catalog: another tool changed the catalog, so no content counts as
                              // installed and the switch to the target runs again (it puts the right catalog back)
};
struct Plan {
    uint32_t ops;       // Op bits
    const char* target; // the entry that boots
};
static inline Plan plan(const Inputs& in, const Actual& a) {
    const config::Record& r = *a.record;
    const bool sound = !a.catalog_changed;
    Plan p = {0, a.default_id};
    if (r.state != config::present) { // no setup: the default boots as it is
        if (a.default_id[0] && !(sound && a.default_installed)) p.ops = op_switch; // its content back first
        return p;
    }
    p.target = in.startup;
    if (!(sound && a.startup_installed)) p.ops |= op_switch | op_record | op_default;
    if (!config::same(r.base, in.startup)) p.ops |= op_record;
    if (!config::same(a.default_id, p.target)) p.ops |= op_default;
    return p;
}
// The version the OS shows at its start is what /yaffs2/firmware.version says, whichever OS starts (it shows 0.0.0 when
// it can't read one), and only the stock updater writes that file. So before a boot the sequence puts the version of the
// entry that starts there (mods_save.ipp version_step). The text, as an official package has it (the file: and a
// newline): the entry's own version; OS 1.2.1's for an Open-XY build, which is made from it and shows its own label;
// 0.0.0 when the entry has none (a custom firmware).
XYF_SHARED_CONST char os_version_path[] = "/yaffs2/firmware.version";
static const uint32_t os_version_max = 12; // the OS reads no more
static inline void os_version(char (&out)[os_version_max], uint32_t kind, const char* version) {
    const char* const from = kind == store::kind_open_xy ? "1.2.1" : version;
    uint32_t n = 0, dots = 0, build = 0, digits = 0;
    bool ok = true;
    for (; ok && from[n]; ++n) {
        const char c = from[n];
        if (c >= '0' && c <= '9') ++digits;
        else {
            ok = digits && !build && (c == '.' ? ++dots < 3 : c == '+' && dots == 2 && ++build);
            digits = 0;
        }
        ok = ok && n + 1 < os_version_max;
        if (ok) out[n] = c;
    }
    ok = ok && dots == 2 && digits && (build || n + 2 < os_version_max);
    for (const char* c = ok ? build ? "" : "+0" : (n = 0, "0.0.0+0"); *c; ++c) out[n++] = *c;
    out[n] = 0;
}
// The file for text into line: its bytes.
static inline uint32_t os_version_line(const char* text, char (&line)[os_version_max]) {
    uint32_t n = 0;
    for (; text[n]; ++n) line[n] = text[n];
    line[n] = '\n';
    return n + 1;
}
// The fingerprint (step B): after every convergence the sequence stores mark_path, the inputs' SHA-256 (the record's
// bytes selected by the configuration reader) and what they converged to (the default, the OS version). A plain power-on (file_boot.cpp a_converge) boots at once
// when the stored text is the one these inputs and the library's default make and nothing is in doubt (Doubt), else B
// converges first. Any other text (missing, another format, malformed) is no match: the sequence writes it again.
// doubt_content: the default's content is not installed (another entry was booted once with its own content).
// doubt_onboard: the first start's setup is due: no official firmware in the library (a fresh install), or
// setup_path says it started and has not ended (a power cut mid-setup). B opens the menu, which runs it, never the OS.
// doubt_content_set: the default is an official entry whose content is installed, in the official content state,
// without firmware/ID/content.sha256 (as the earlier web install left it, with no firmware.version either): B converges
// first, and the sequence writes both from the live content (no upload).
// doubt_catalog: /yaffs2/content/op1_factory.json is not the default's own (another tool wrote it, as
// open-xy.com's install does): its SHA-256 differs from the catalog line of the installed entry's files.sha256, or in
// the official state of the default's content.sha256 when content-official/ holds that catalog to put back (saved by
// the first start, or an older install's menu start: mods_save.ipp cset_due). B converges
// (Actual::catalog_changed): the switch to the same target runs again. User firmware and the previous OS (their content
// as found) are never checked; a read that fails is no doubt.
// doubt_parked: an XY Forever up to 0.7 left workspaces it had set aside (usb_menu_parked.cpp).
// doubt_mods: the mods of a build tried once are in the place of the owner's (usb_menu_test_mods.cpp). B swaps them back.
static const char* const parked_records[2] = {"/yaffs2/xy-forever/workspace-state.json",
                                              "/yaffs2/xy-forever/workspace-state.json.old"};
XYF_SHARED_CONST char mark_path[] = "/yaffs2/xy-forever/converged.json";
XYF_SHARED_CONST char mark_old[] = "/yaffs2/xy-forever/converged.json.old";
XYF_SHARED_CONST char mark_schema[] = "xy-forever.converged";
static const uint32_t mark_max = 224;
enum Doubt : uint32_t {
    doubt_mark = 1,
    doubt_job = 2,
    doubt_switching = 4,
    doubt_default = 8,
    doubt_content = 16,
    doubt_onboard = 64,
    doubt_content_set = 128,
    doubt_catalog = 256,
    doubt_parked = 512,
    doubt_firmware = 1024,
    doubt_mods = 2048
};
// the first start's setup (onboarding). Its first write is setup_path with state "running"; its last, after
// power_on is in settings.json, state "done". Written by the config job as config.json is (a cut leaves the
// old text or the new one; a reader takes 0.5.0's .old when the file is absent). Absent: the setup never started.
// Only XY Forever writes it: its readers compare the exact bytes.
XYF_SHARED_CONST char setup_path[] = "/yaffs2/xy-forever/onboarding.json";
XYF_SHARED_CONST char setup_old[] = "/yaffs2/xy-forever/onboarding.json.old";
XYF_SHARED_CONST char setup_running_text[] =
    "{\"schema\":\"xy-forever.onboarding\",\"schema_version\":1,\"state\":\"running\"}\n",
                      setup_done_text[] =
                          "{\"schema\":\"xy-forever.onboarding\",\"schema_version\":1,\"state\":\"done\"}\n";
static const uint32_t setup_max = sizeof(setup_running_text) + 8;
static inline bool mark_same(const char* want, uint32_t n, const uint8_t* stored, uint32_t length) {
    if (!n || n != length) return false;
    for (uint32_t i = 0; i != n; ++i)
        if (uint8_t(want[i]) != stored[i]) return false;
    return true;
}
// The text says the setup is running (exactly setup_running_text).
static inline bool setup_running(const uint8_t* text, uint32_t length) {
    return mark_same(setup_running_text, sizeof(setup_running_text) - 1, text, length);
}
// The fingerprint record (schema xy-forever.converged): inputs (64 hex), default (the id), os_version (its text
// above): bytes, 0 when it does not fit. Only XY Forever writes it; its readers compare the exact bytes.
static inline uint32_t mark_text(char* out, uint32_t capacity, const uint8_t* digest, const char* target,
                                 const char* version) {
    char d[65];
    xyf_core::text::hex_text(d, digest, 32);
    xyf_core::json::Writer w;
    w.begin(out, capacity, mark_schema);
    w.text("inputs", d);
    w.text("default", target);
    w.text("os_version", version);
    return w.end();
}
// the boot plan unfinished. A plan with a step that STOP can stop at once (a pack step) first replaces
// the fingerprint with plan_running_text (no fingerprint matches it: a plain power-on converges). A STOP or a power cut
// leaves it, so the next start resumes the plan before the menu opens, PLAY held or not (mods_io pump, why_resume)
// and its resumable work in tmp/ outlives the startup sweep (usb_menu sweep_step). Its end writes the fingerprint
// (success) or plan_failed_text (a failure ends the plan: a plain power-on converges again, the menu does not).
// a boot once's plan (its pack steps) ends with plan_once_text: done, and still no fingerprint (the default was
// not converged): a plain power-on converges, the menu does not resume.
XYF_SHARED_CONST char plan_running_text[] =
    "{\"schema\":\"xy-forever.converged\",\"schema_version\":1,\"plan\":\"running\"}\n",
                      plan_failed_text[] =
                          "{\"schema\":\"xy-forever.converged\",\"schema_version\":1,\"plan\":\"failed\"}\n",
                      plan_once_text[] =
                          "{\"schema\":\"xy-forever.converged\",\"schema_version\":1,\"plan\":\"once\"}\n";
static inline bool plan_running(const uint8_t* text, uint32_t length) {
    return mark_same(plan_running_text, sizeof(plan_running_text) - 1, text, length);
}
}}
#endif
