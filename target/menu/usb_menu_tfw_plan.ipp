// Part of usb_menu_pack_members.cpp. tfw.plan: which bytes of a firmware .tfw this OP-XY needs, from the package's head
// and tail staged in RAM as a package in parts (content/tfw_parts.hpp). It runs as the import's admission does and writes
// nothing. The host then puts only those parts in the inbox, and the import takes them as it does a whole package.
// Mode 2 asks it of a firmware in the library: the parts that bring back its lost or damaged stored files, or none.
namespace parts = xyf::tfw_parts;
static U32 plan_code XYF_DATA = P::s_state, plan_count XYF_DATA = 0, plan_package XYF_DATA = 0;
const U32 plan_reply_head = 12;

// The last content switch did not finish: a stored file with wrong bytes stops it, and only a read tells.
static bool plan_switch_unfinished(PackImportJob& j) {
    uint32_t bytes = 0;
    if (!file_client::read_file(xc::record_path, 0, false, firmware_buffer(), firmware_buffer_bytes, bytes, mounted)) {
        xc::State state;
        xc::parse(firmware_buffer(), bytes, state);
        return state.kind == xc::switching;
    }
    xyf::managed_asset::File old;
    return !j.io.stat_asset(xc::record_old, old);
}

static bool plan_in_library(const char* id) {
    const xyf::catalog::Item* item = catalog_item(id);
    return item && item->kind == xyf::store::kind_official && !(item->flags & xyf::catalog::flag_pending);
}

static U32 firmware_plan_start(bool installed) {
    if (!result.put_ok || !result.put_received) return P::s_state;
    xyf::firmware_inbox::Preview firmware;
    if (!xyf::firmware_inbox::preview(staged, result.put_received, firmware)) return P::s_image;
    // 1.2.1's own import repairs from the archive, whatever is held.
    if (installed && !plan_in_library(firmware.id)) return P::s_not_found;
    if (!installed && xt::same(firmware.id, "opxy-121")) return P::s_unsupported;
    const U32 code = pack_import_free();
    if (code) return code;
    auto& j = *new (XYF_PTR(void*, pack_import_work)) PackImportJob;
    j.firmware = firmware;
    j.peek = j.plan = true;
    j.installed = installed;
    j.step = ps_plan;
    plan_code = P::s_state;
    pack_import_begun();
    return P::s_ok;
}

static U32 firmware_plan(PackImportJob& j) {
    U32 code = j.source.open_staged(staged, result.put_received, &j.work);
    if (code) return code;
    for (U32 i = 0; i != 4; ++i)
        if (j.source.version().field[i] != j.firmware.fields[i]) return P::s_image;
    const auto reader = j.source.reader();
    const auto opened =
        zip::open_index({reader.context, reader.size, reader.read}, sp::limits(), j.entries, 4096, j.archive, &j.work);
    if (opened != zip::Status::ok) return pack_import_status(opened);
    U32 version;
    if ((code = firmware_layout(j, version))) return code;
    j.hashed = j.installed && plan_switch_unfinished(j);
    if ((code = firmware_held(j))) return code;
    // A member's bytes: its local header to the next member's, each end on a cipher block, and the block before.
    auto& out = *new (firmware_buffer()) parts::Parts;
    out.count = 0;
    out.package = j.source.package_bytes();
    const U32 zip_at = j.source.zip_offset();
    result.put_ok = 0; // the staging is the answer's now: nothing installs it
    plan_count = 0;
    plan_package = out.package;
    bool complete = j.refs == j.layout.files;
#if defined(XYF_SIM) || defined(XYF_BLE_REHEARSAL)
    if (j.trial_duplicate()) {
        // The rehearsal must need only the Bluetooth candidate, never a baseline save or a repair.
        xyf::managed_asset::File baseline;
        if (!complete || j.hashed || j.ble_index == ~0u || j.io.stat_asset(xc::managed_list, baseline) ||
            !baseline.size)
            return P::s_state;
    }
    if (j.ble_index != ~0u) {
        const U32 present = bluetooth_present(j);
        if (present == P::s_cancelled || j.io.lost()) return present;
        if (!present) j.ble_index = ~0u;
        else complete = false;
    }
#endif
    if (j.installed && (complete || (code = firmware_same(j)))) return code; // nothing is missing
    U32 from = 0, to = zip_at; // the header and the name block; then each needed member; then the directory
    for (U32 at = 0;;) {
        if (from != to) parts::add(out, from, to);
        if (at == j.archive.directory_offset) break;
        U32 next = j.archive.directory_offset;
        bool needed = false;
        for (U32 i = 0; i != j.archive.count; ++i) {
            const auto& e = j.entries[i];
            if (e.local_offset > at && e.local_offset < next) next = e.local_offset;
            if (e.local_offset == at)
                needed =
#if defined(XYF_SIM) || defined(XYF_BLE_REHEARSAL)
                    i == j.ble_index ||
#endif
                    i == j.os_index || i == version ||
                    (!e.directory && !j.held[i] && sp::starts_with(e.name, factory_prefix));
        }
        if (!pack_import_checkpoint(&j)) return P::s_cancelled;
        from = to = 0;
        if (needed) from = zip_at + (at & ~15u) - 16, to = zip_at + ((next + 15) & ~15u);
        at = next;
        if (at == j.archive.directory_offset) { // the last one: with it, all that follows
            if (!needed) from = zip_at + (at & ~15u) - 16;
            to = out.package;
        }
    }
    plan_count = out.count;
    for (U32 i = 0; i != out.count; ++i)
        for (U32 k = 0; k != 4; ++k) {
            staged[i * parts::part_bytes + k] = uint8_t(out.part[i].at >> (8 * k));
            staged[i * parts::part_bytes + 4 + k] = uint8_t(out.part[i].bytes >> (8 * k));
        }
    return P::s_ok;
}

void tfw_plan(uint8_t seq, const uint8_t* payload, U32 length) {
    const U32 mode = length == 4 ? P::get32(payload) : 3u;
    U32 code = mode > 2 ? U32(P::s_bad_request) : mode ? firmware_plan_start(mode == 2) : plan_code;
    if (!mode) plan_code = P::s_state; // read once: another staging may follow
    if (code) return (void)status_only(P::t_tfw_plan, seq, code);
    P::put32(files, P::s_ok);
    P::put32(files + 4, mode ? 0u : plan_package);
    P::put32(files + 8, mode ? 0u : plan_count);
    const U32 bytes = mode ? 0u : plan_count * parts::part_bytes;
    for (U32 i = 0; i != bytes; ++i) files[plan_reply_head + i] = staged[i];
    result.last_status = P::s_ok;
    send(P::t_tfw_plan, seq, files, plan_reply_head + bytes);
}
