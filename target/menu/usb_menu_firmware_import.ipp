// Part of usb_menu_pack_members.cpp. Firmware uses the pack reader, job exclusion, STOP and
// publication. Only os.ldr gets a library path; each factory member is a hash reference.
namespace sr = xyf::stock_recovery;
static const char factory_prefix[] = "firmware/blackfin/content/";
// data's SHA-256 as 64 hex digits.
static bool firmware_sha(const uint8_t* data, U32 n, uint8_t* hex) {
    pack_hash::Sha256 h;
    pack_hash::Digest d;
    if (!h.update(data, n) || !h.finish(d)) return false;
    xt::hex(hex, d.bytes, 32);
    return true;
}

// A refused upload leaves the queue: NAME.tfw becomes NAME.tfw.failed beside it (over an older one), so no later
// start checks it again. s_busy: ask again.
U32 firmware_set_aside(const char* name) {
    char from[file_engine::max_path], to[file_engine::max_path];
    if (!join(from, inbox_packs, "/", name) || !join(to, from, ".failed")) return P::s_bad_request;
    if (closing || file_client::left_out()) return P::s_busy;
    const U32 code = enter_writes();
    if (code) return code;
    ContentIo io = {};
    const bool ok = file_client::mount_ready(mounted) == P::s_ok && io.unlink(to) >= 0 && io.rename(from, to) == 0;
    settle_begin();
    return ok ? P::s_ok : io.lost() ? P::s_link : P::s_storage;
}

// Hash before writing. Keep one member in the existing job workspace to avoid a second inflate on a
// miss. Larger assets stream twice on a miss, never twice when already present.
static U32 firmware_extract(PackImportJob& j, U32 index, uint8_t* hex) {
    j.hash.reset();
    j.buffered = 0;
    zip::Extraction result;
    auto status = zip::locate(j.archive, j.entries[index], &j.work);
    if (status == zip::Status::ok)
        status = zip::extract(j.archive, index, j.inflate, {&j, pack_import_sink}, result, &j.work);
    if (!j.source.settle()) return P::s_storage;
    if (status == zip::Status::cancelled) return P::s_cancelled;
    if (status == zip::Status::io) return P::s_storage;
    if (status != zip::Status::ok) return status == zip::Status::checksum ? P::s_crc : P::s_image;
    pack_hash::Digest d;
    if (!j.hash.finish(d)) return P::s_sha;
    xt::hex(hex, d.bytes, 32);
    return P::s_ok;
}

// path read whole: s_ok, s_sha (another size, or not expected's bytes), or why it could not be read. crc: its CRC-32.
// expected 0: only that. The source's own read is collected first, so A can read ahead here.
static U32 firmware_verify(PackImportJob& j, const char* path, U32 size, const uint8_t* expected, U32* crc = nullptr) {
    j.source.settle(); // (a failed one fails the source's next read)
    const int fd = j.io.open(path, false);
    if (fd < 0) return P::s_storage;
    j.hash.reset();
    U32 total = 0, code = P::s_ok;
    if (crc) *crc = 0;
    for (;;) {
        const uint8_t* bytes;
        const int n = pack_import_checkpoint(&j) ? j.io.read_on(fd, bytes) : -2;
        if (n < 0) code = n == -2 ? P::s_cancelled : P::s_storage;
        else if (U32(n) > size - total || (!n && total != size)) code = P::s_sha;
        if (code || !n) break;
        if (expected && !j.hash.update(bytes, U32(n))) code = P::s_storage;
        if (crc) *crc = xyf::crc::update(*crc, bytes, U32(n));
        total += U32(n);
    }
    pack_hash::Digest d;
    if (!code && expected && (!j.hash.finish(d) || !xc::hash_equal(expected, d.bytes))) code = P::s_sha;
    return j.io.close(fd) ? U32(P::s_storage) : code;
}

// A file this import just wrote: other bytes there are the storage's fault, not the archive's.
static U32 firmware_written(PackImportJob& j, const char* path, U32 size, const uint8_t* expected) {
    const U32 code = firmware_verify(j, path, size, expected);
    return code == P::s_sha ? U32(P::s_storage) : code;
}

// Reserve two checkpoint lists, the asset list, the overlay and recovery lists for 1.2.1, and room
// for metadata and directory entries. Charge only each new blob, never the expanded size of shared files.
static U32 firmware_space(PackImportJob& j, U32 bytes) {
    U32 kib, room;
    if (system_free(kib, &room)) return P::s_storage;
    const U32 lists = j.stock ? 5u : xt::same(j.firmware.id, "opxy-121") ? 3u : 1u;
    const U32 reserve = (128u << 10) + j.layout.files * (2 * 34 + lists * (67 + xc::max_rel));
    return room < bytes + reserve ? P::s_too_large : P::s_ok;
}

// Whether the library's OP-XY 1.2.1 (its record, OS and content list) is the original. Read only when its .tfw is added.
static U32 firmware_stock_intact(PackImportJob& j, U32 os_bytes, bool& intact) {
    intact = false;
    if (!xyf_boot::catalog()) return P::s_storage;
    const xyf::catalog::Item* item = catalog_item(j.firmware.id);
    if (item && (item->kind != xyf::store::kind_official ||
                 (item->flags & (xyf::catalog::flag_invalid_record | xyf::catalog::flag_content_missing))))
        return P::s_ok;
    char path[file_engine::max_path];
    if (!join(path, j.target, "/os.ldr")) return P::s_refused;
    U32 code = firmware_verify(j, path, os_bytes, j.os_hash);
    if (!code) {
        uint8_t hex[64];
        xt::hex(hex, official_digest(false), 32);
        xyf::managed_asset::File list;
        if (!join(path, j.target, "/content.sha256")) return P::s_refused;
        if (!j.io.stat_asset(path, list)) code = firmware_verify(j, path, list.size, hex);
        else code = P::s_not_found;
    }
    if (code == P::s_cancelled) return code;
    if (j.io.lost()) return P::s_link;
    intact = !code;
    return P::s_ok;
}

#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
namespace ble = xyf_core::ble;
// Admission for staging. This cannot authorize an update. The actual bytes must also match the pinned digest.
static ble::App bluetooth_member(const PackImportJob& j, const zip::Entry& e) {
    const auto& v = j.firmware.fields;
    const ble::App app = v[0] != 1 || v[3]                     ? ble::App::none :
                         v[1] == 2 && (v[2] == 5 || v[2] == 6) ? ble::App::v102 :
                         v[1] == 2                             ? v[2] == 1 ? ble::App::v101 : ble::App::none :
                         v[1] == 1 && v[2] == 33               ? ble::App::v101 :
                                                                 ble::App::none;
    return app != ble::App::none && !e.directory && e.size == ble::release(app).bytes &&
                   xt::same(e.name, "firmware/ble/bin/ble.bin") ?
               app :
               ble::App::none;
}
static U32 bluetooth_present(PackImportJob& j) {
    const ble::Release& want = ble::release(j.ble_app);
    uint8_t hex[64];
    xt::hex(hex, want.pin.bytes, 32);
    return firmware_verify(j, want.file, want.bytes, hex);
}
#endif

// The members an import reads, from the ZIP directory: the OS, its version and the factory files.
static U32 firmware_layout(PackImportJob& j, U32& version) {
    j.layout.relative_at = sizeof(factory_prefix) - 1;
    j.layout.files = j.layout.bytes = 0;
    bool catalog = false;
    j.os_index = ~0u;
    version = ~0u;
    for (U32 i = 0; i < j.archive.count; ++i) {
        const auto& e = j.entries[i];
        if (e.directory) continue;
#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
        const ble::App app = bluetooth_member(j, e);
        if (app != ble::App::none) j.ble_index = i, j.ble_app = app;
#endif
        if (xt::same(e.name, "firmware/blackfin/bin/os.ldr")) j.os_index = i;
        else if (xt::same(e.name, "firmware/blackfin/bin/os.version")) version = i;
        else if (sp::starts_with(e.name, factory_prefix)) {
            const char* rel = e.name + j.layout.relative_at;
            char path[file_engine::max_path];
            if (!join(path, xc::root, rel) || xt::length(rel) > xc::max_rel ||
                file_engine::decide_engine(file_engine::op_write, path) != file_engine::allow ||
                xt::same_ignoring_case(rel, "user") ||
                (xt::length(rel) >= 5 && (rel[0] | 32) == 'u' && (rel[1] | 32) == 's' && (rel[2] | 32) == 'e' &&
                 (rel[3] | 32) == 'r' && rel[4] == '/'))
                return P::s_refused;
            if (xt::same(rel, xc::catalog)) catalog = true;
            else if (!xc::allowed(xc::Use::install, path, false)) return P::s_refused;
            ++j.layout.files;
            j.layout.bytes += e.size;
        }
    }
    if (!catalog || j.os_index == ~0u || version == ~0u || !j.entries[version].size || j.entries[version].size > 128)
        return P::s_image;
    return P::s_ok;
}

U32 firmware_admit(PackImportJob& j) {
    for (U32 i = 0; i != 4; ++i)
        if (j.source.version().field[i] != j.firmware.fields[i]) return P::s_image;
    const int folder = pack_kind(j.io, "/yaffs2/xy-forever", "firmware");
    if (folder != 1 && folder != -2) return P::s_storage;
    if (!join(j.target, firmware_root, "/", j.firmware.id)) return P::s_refused;
    const int existing = folder == 1 ? pack_kind(j.io, firmware_root, j.firmware.id) : -2;
    if (existing != 1 && existing != -2) return P::s_storage;
    U32 version;
    U32 code = firmware_layout(j, version);
    if (code) return code;
    code = firmware_extract(j, version, j.os_hash);
    if (code) return code;
    const auto& os = j.entries[j.os_index];
    if (os.size > firmware_buffer_bytes || os.size < 32) return P::s_image;
    code = firmware_extract(j, j.os_index, j.os_hash);
    if (code) return code;
    xyf_core::Summary summary;
    const auto* policy = xy_forever_cold_policy;
    if (!policy || xyf_core::inspect(firmware_buffer(), os.size, *policy, summary, &j.work) != xyf_core::Error::ok ||
        summary.entry != 0x11a00000u)
        return j.cancelled ? P::s_cancelled : P::s_image;
    j.stock = xt::same(j.firmware.id, "opxy-121") && os.size == stock_bytes() && xc::hash_equal(j.os_hash, stock_sha());
    if (xt::same(j.source_name, sr::upload) && !j.stock) return P::s_image;
    // An original archive may be the only copy of a missing stock file. Always verify its
    // members and save them separately, even if a modified 1.2.1 occupies the same slot.
    // Added as firmware (not as a recovery upload), it also replaces a damaged or modified entry.
    if (existing == 1 && j.stock) {
        bool intact = true;
        if (!xt::same(j.source_name, sr::upload) && (code = firmware_stock_intact(j, os.size, intact))) return code;
        j.repair = intact;
        j.replace = !intact;
    } else if (existing == 1) {
        char path[file_engine::max_path];
        if (!join(path, j.target, "/os.ldr")) return P::s_refused;
        code = firmware_verify(j, path, os.size, j.os_hash);
        if (code) return code;
        j.installed = true;
    }
    // A duplicate goes on too: its missing blobs are stored again, then its complete factory list is compared.
    // Never overwrite an owner's modified set or mistake a new content version for a duplicate.
    // A new stock entry writes its OS twice: the recovery copy, then the library's.
    if (!j.installed && (code = firmware_space(j, j.stock && !j.repair ? 2 * os.size : os.size))) return code;
    return j.source.close(true);
}

static U32 firmware_write(PackImportJob& j, const char* file, const uint8_t* data, U32 n) {
    char path[file_engine::max_path];
    if (!join(path, j.staging, "/", file) || j.io.unlink(path) < 0) return P::s_storage;
    uint32_t written = 0, crc = 0;
    return file_client::write_file(path, data, n, xyf::crc::update(0, data, n), written, crc, mounted);
}

// Reuse an intact recovery file. Otherwise replace the private name only after read-back.
static U32 firmware_retain(PackImportJob& j, const char* path, const uint8_t* data, U32 n, const uint8_t* hash) {
    const U32 existing = firmware_verify(j, path, n, hash);
    if (!existing || existing == P::s_cancelled || j.io.lost()) return existing;
    xyf::blob::scratch_name(j.partial, n);
    if (j.io.unlink(j.partial) < 0) return P::s_storage;
    int fd = -1;
    U32 code = file_client::open_write(j.partial, fd, mounted);
    if (code) return code;
    uint32_t written = 0;
    while (written < n && !code) {
        const U32 left = n - written;
        if (!pack_import_checkpoint(&j)) code = P::s_cancelled;
        else
            code = file_client::write_more(
                fd, data + written, left < file_client::piece_max ? left : file_client::piece_max, written, mounted);
    }
    if (mounted == file_client::mounted_stale) return P::s_link;
    const U32 closed = file_client::close_write(fd, mounted);
    if (code || closed) return code ? code : closed;
    if ((code = firmware_written(j, j.partial, n, hash))) return code;
    if (j.io.publish_blob_link(j.partial, path)) return P::s_storage;
    j.partial[0] = 0;
    return P::s_ok;
}

#if defined(XYF_SIM) || defined(XYF_BLE_PAGE)
// The OS is already stored. Borrow its scratch before closing the package, then use the normal verified
// temporary and rename. An older partial upload need not contain the Bluetooth member.
static U32 bluetooth_stage(PackImportJob& j) {
    if (j.ble_index == ~0u) return j.source.close();
    const auto& e = j.entries[j.ble_index];
    const U32 start = j.zip_at + e.local_offset;
    U32 next = j.archive.directory_offset;
    for (U32 i = 0; i < j.archive.count; ++i) {
        const U32 offset = j.entries[i].local_offset;
        if (offset > e.local_offset && offset < next) next = offset;
    }
    if (next <= e.local_offset || !j.source.sent_member(start, next - e.local_offset)) return j.source.close();
    uint8_t hex[64];
    U32 code = firmware_extract(j, j.ble_index, hex);
    if (j.source.close()) return P::s_storage;
    if (code) return code;
    const ble::Release& want = ble::release(j.ble_app);
    if (j.buffered != want.bytes || !xc::hash_equal(hex, want.pin.bytes)) {
        xy_forever::usb_menu::menu_log_event("Bluetooth image ignored");
        return P::s_ok;
    }
    // An intact file stays, a damaged one is replaced.
    if (const U32 present = bluetooth_present(j)) {
        if (present == P::s_cancelled || j.io.lost()) return present;
        if (const U32 space = firmware_space(j, want.bytes)) return space;
        if ((code = firmware_retain(j, want.file, firmware_buffer(), want.bytes, hex))) return code;
    }
    xyf::ble_sender::staged(j.ble_app);
    return P::s_ok;
}
#endif

U32 firmware_window(PackImportJob& j) {
    // Recreate the OS from the checked member even after a cut. A previous partial is never trusted.
    const auto& os = j.entries[j.os_index];
    const int blobs = pack_kind(j.io, "/yaffs2/xy-forever", "blobs");
    if ((blobs != 1 && blobs != -2) || (blobs == -2 && j.io.mkdir(xyf::blob::root)) || j.io.mkdir(firmware_root))
        return P::s_storage;
    char path[file_engine::max_path];
    // A cut can leave a partial member or metadata. Empty the flat scratch folder before
    // publication so the directory rename can never carry unlisted files into the library.
    if (j.resumed) {
        for (U32 i = 0;; ++i) {
            char name[file_client::max_name + 1];
            uint32_t kind;
            const int found = j.io.list_one(j.staging, 0, name, kind);
            if (!found) break;
            if (i >= 8 || found < 0 || !join(path, j.staging, "/", name) || j.io.unlink(path)) return P::s_storage;
        }
    }
    if (j.stock) {
        recovery_checked = recovery_os = recovery_content = 0;
        if (j.io.mkdir(sr::directory)) return P::s_storage;
        const U32 code = firmware_retain(j, sr::os, firmware_buffer(), os.size, j.os_hash);
        if (code || j.repair) return code;
    }
    if (j.installed) return P::s_ok; // only missing blobs are written
    if (!join(path, j.staging, "/os.ldr")) return P::s_storage;
    return firmware_retain(j, path, firmware_buffer(), os.size, j.os_hash);
}

// A name's value in j.name_keys, by which a list's line finds its member: the names decide, never the value alone.
template<class C> static uint16_t firmware_name_key(const C* name, U32 size) {
    U32 key = size;
    for (U32 i = 0; i != size; ++i) key = key * 31 + uint8_t(name[i]);
    return uint16_t(key ^ key >> 16);
}
// Whether e is the factory file of this name. noinline: as firmware_aside.
__attribute__((noinline)) static bool firmware_named(const PackImportJob& j, const zip::Entry& e, const uint8_t* name,
                                                     U32 size) {
    if (e.directory || e.name_size != j.layout.relative_at + size || !sp::starts_with(e.name, factory_prefix))
        return false;
    while (size && uint8_t(e.name[j.layout.relative_at + size - 1]) == name[size - 1]) --size;
    return !size;
}
// An installed firmware's own file, whole but of another size: this archive is another build.
// noinline: as firmware_aside.
__attribute__((noinline)) static bool firmware_other(PackImportJob& j, const char* path, U32 size,
                                                     const uint8_t* hash) {
    xyf::managed_asset::File file;
    return !xt::same(j.firmware.id, "opxy-121") && !j.io.stat_asset(path, file) && file.size != size &&
           !firmware_verify(j, path, file.size, hash);
}
// The files a content list (text: firmware_buffer, bytes long) and the archive both have and whose blobs are held.
static U32 firmware_match(PackImportJob& j, U32 bytes) {
    const uint8_t* const text = firmware_buffer();
    const U32 zip_at = j.zip_at;
    xc::Line l;
    bool bad;
    for (U32 at = 0; xc::line(text, bytes, at, l, bad); at = l.next) {
        if (!pack_import_checkpoint(&j)) return P::s_cancelled;
        const uint16_t key = firmware_name_key(text + l.path, l.bytes);
        U32 member = 0;
        while (member != j.archive.count &&
               (j.name_keys[member] != key || !firmware_named(j, j.entries[member], text + l.path, l.bytes)))
            ++member;
        if (member == j.archive.count) continue;
        ++j.listed;
        if (j.held[member]) continue;
        const auto& e = j.entries[member];
        const uint8_t* const hash = text + l.hash;
        char path[file_engine::max_path];
        ml::blob_path(path, reinterpret_cast<const char*>(hash));
        const int held = xyf::managed_asset::held(j.io, path, e.size);
        if (held < 0) return j.io.lost() ? P::s_link : P::s_storage;
        if (!held) {
            if (j.plan && j.installed && firmware_other(j, path, e.size, hash)) return P::s_sha;
            continue;
        }
        U32 code = P::s_ok, crc = e.crc32;
        // An installed firmware's file whose bytes were sent is suspected.
        const bool installed = j.installed && !j.plan, suspected = installed && j.source.sent(zip_at + e.local_offset);
        const bool rehash = j.stock || j.hashed || suspected;
        const bool unmarked = !(j.installed && j.plan) && !official_file(e.name + j.layout.relative_at, hash, crc);
        if (rehash || unmarked)
            code = firmware_verify(j, path, e.size, rehash ? hash : nullptr, unmarked ? &crc : nullptr);
        if (code == P::s_cancelled || j.io.lost()) return code;
        if (code || crc != e.crc32) continue; // unpacked
        for (U32 i = 0; i != 64; ++i) j.references[j.refs][i] = hash[i];
        j.ref_members[j.refs] = uint16_t(member);
        j.ref_order[j.refs] = uint16_t(j.refs);
        j.held[member] = true;
        pack_import_done = ++j.refs;
    }
    return P::s_ok;
}

// noinline: as firmware_aside.
__attribute__((noinline)) static void firmware_blob_path(const PackImportJob& j, U32 ref, char* path) {
    ml::blob_path(path, reinterpret_cast<const char*>(j.references[ref]));
}

// tfw.plan, something of an installed firmware missing: whether the import can bring it back. It refuses an archive
// whose OS or files are not the installed ones, and a damaged OS. 1.2.1's own import replaces those.
// noinline: as firmware_aside.
__attribute__((noinline)) static U32 firmware_same(PackImportJob& j) {
    if (xt::same(j.firmware.id, "opxy-121")) return P::s_ok;
    char path[file_engine::max_path];
    if (!join(path, firmware_root, "/", j.firmware.id) || !join(path, path, "/os.ldr")) return P::s_refused;
    U32 crc = 0;
    U32 code = firmware_verify(j, path, j.entries[j.os_index].size, nullptr, &crc);
    if (code || crc != j.entries[j.os_index].crc32) return code ? code : U32(P::s_sha);
    for (U32 i = 0; i != j.refs; ++i) {
        const auto& e = j.entries[j.ref_members[i]];
        if (official_file(e.name + j.layout.relative_at, j.references[i], e.crc32)) continue;
        firmware_blob_path(j, i, path);
        if ((code = firmware_verify(j, path, e.size, nullptr, &crc))) return code;
        if (crc != e.crc32) return P::s_sha;
    }
    return P::s_ok;
}

// The archive's files the OP-XY already holds, taken as references without unpacking them. The ZIP directory gives each
// file's path, size and CRC-32; the OP-XY's content lists (the recovery copy's, the baseline's, each installed
// firmware's) a file's path and SHA-256, whose blob must be held (managed_asset::held) with that size. That the two are
// the same bytes: the file's official mark, else the blob's CRC-32, read back. The archive carries no stronger check of
// a file than this CRC-32 (an unpacked one is checked by it too), and a file taken so is the blob hashed when it was
// stored, never the archive's bytes. Importing 1.2.1 itself repairs: each blob is hashed too. No list, or a file in
// none: unpacked. An installed firmware's files whose bytes were sent are hashed too (all of them, from a whole
// package), so a damaged one is replaced.
U32 firmware_held(PackImportJob& j) {
    j.zip_at = j.source.zip_offset();
    for (U32 i = 0; i != j.archive.count; ++i) {
        const auto& e = j.entries[i];
        const U32 skip = e.name_size < j.layout.relative_at ? e.name_size : j.layout.relative_at;
        j.name_keys[i] = firmware_name_key(e.name + skip, e.name_size - skip);
        j.held[i] = false;
    }
    const char* const lists[] = {sr::list, xc::managed_list, xc::saved_list};
    const U32 own = sizeof(lists) / sizeof(lists[0]);
    if (j.plan && j.installed) { // by its own list, which must name every file the archive has
        char path[file_engine::max_path];
        uint32_t bytes = 0;
        if (!join(path, firmware_root, "/", j.firmware.id) || !join(path, path, "/content.sha256")) return P::s_refused;
        U32 code = file_client::read_file(path, 0, false, firmware_buffer(), firmware_buffer_bytes, bytes, mounted);
        if (!code) code = firmware_match(j, bytes);
        return code ? code : j.listed == j.layout.files ? P::s_ok : P::s_sha;
    }
    const xyf::catalog::Catalog* c = xyf_boot::catalog();
    const U32 count = own + (c ? c->count : 0u);
    for (U32 i = 0; i != count && j.refs != j.layout.files; ++i) {
        // A plan is for the next start: only the recovery copy's blobs are sure to be there then (the baseline's
        // without one). Another firmware's go when it is deleted.
        if (j.plan && i && (j.refs || i >= own)) break;
        char path[file_engine::max_path];
        if (!join(path, i < own ? lists[i] : firmware_root, i < own ? "" : "/", i < own ? "" : c->items[i - own].id) ||
            (i >= own && !join(path, path, "/content.sha256")))
            continue;
        uint32_t bytes = 0;
        U32 code = file_client::read_file(path, 0, false, firmware_buffer(), firmware_buffer_bytes, bytes, mounted);
        if (code == P::s_link) return code;
        if (!code && (code = firmware_match(j, bytes))) return code;
    }
    return P::s_ok;
}

static U32 firmware_member(PackImportJob& j) {
    const U32 index = j.member++;
    const auto& e = j.entries[index];
    if (e.directory || j.held[index] || !sp::starts_with(e.name, factory_prefix)) return P::s_ok;
    auto* hash = j.references[j.refs];
    U32 code = firmware_extract(j, index, hash);
    if (code) return code;
    j.ref_members[j.refs] = uint16_t(index);
    j.ref_order[j.refs] = uint16_t(j.refs);
    char path[file_engine::max_path];
    ml::blob_path(path, reinterpret_cast<const char*>(hash));
    // The source stays open, so A cannot stage links here. Check the same seal as the link
    // service and replace a writable legacy blob only after a scratch copy passes read-back.
    uint8_t record[file_client::record_bytes];
    const auto r = file_client::stat(path, record);
    if (r.outcome || (r.value && r.error != file_client::enoent)) return P::s_storage;
    if (!r.value && (P::get32(record + 8) & 0xf000u) != 0x8000u) return P::s_refused;
    // Damaged or not readable: replaced too, the archive has the right bytes. (A STOP or a lost link ends the copy.)
    if (r.value || (P::get32(record + 8) & 0777u) != 0444u || firmware_verify(j, path, e.size, hash)) {
        if ((code = firmware_space(j, e.size))) return code;
        if (!join(j.partial, j.staging, "/asset.part")) return P::s_refused;
        if (j.io.unlink(j.partial) < 0) return P::s_storage;
        const auto opened = file_client::create_blob(j.partial);
        if (opened.outcome || opened.value) return P::s_storage;
        j.writing = true;
        j.hash.reset();
        if (e.size > firmware_buffer_bytes) {
            zip::Extraction result;
            const auto status = zip::extract(j.archive, index, j.inflate, {&j, pack_import_sink}, result, &j.work);
            if (status != zip::Status::ok) code = j.cancelled ? P::s_cancelled : P::s_storage;
        } else {
            for (U32 pos = 0; pos < e.size && !code;) {
                const U32 left = e.size - pos;
                const U32 n = left < sizeof(j.pending) ? left : sizeof(j.pending);
                if (!pack_import_checkpoint(&j)) code = P::s_cancelled;
                else if (!pack_import_sink(&j, firmware_buffer() + pos, n)) code = P::s_storage;
                pos += n;
            }
        }
        if (!pack_import_close(j)) code = P::s_storage;
        if (code) return code;
        code = firmware_written(j, j.partial, e.size, hash);
        if (code) return code;
        // The old one first: A's rename refuses an existing name. If the rename then fails, or at a cut, the blob is
        // missing until the import runs again; the upload stays for that.
        if ((!r.value && j.io.unlink(path) < 0) || j.io.rename(j.partial, path)) return P::s_storage;
        j.partial[0] = 0;
    }
    ++j.refs;
    ++pack_import_members;
    pack_import_done = j.refs;
    return P::s_ok;
}

static U32 firmware_record(PackImportJob& j) {
    if (j.refs != j.layout.files) return P::s_state;
    const U32 refs_size = pack_import_refs(j);
    uint8_t hex[64];
    if (j.installed) {
        char path[file_engine::max_path];
        if (!join(path, j.target, "/content.sha256")) return P::s_refused;
        return firmware_sha(j.ref_text, refs_size, hex) ? firmware_verify(j, path, refs_size, hex) : U32(P::s_sha);
    }
    // Use the digest of the entire sorted path list, independent of the release label.
    if (!firmware_sha(j.ref_text, refs_size, hex)) return P::s_sha;
    if (xc::hash_equal(hex, official_digest(false))) {
        recovery_checked = recovery_os = recovery_content = 0;
        if (j.io.mkdir(sr::directory) || j.io.mkdir(xyf::blob::pack_records) || j.io.mkdir(sr::pin_dir))
            return P::s_storage;
        U32 code = firmware_retain(j, sr::pin, j.ref_text, refs_size, hex);
        if (!code) code = firmware_retain(j, sr::list, j.ref_text, refs_size, hex);
        if (code || j.repair) return code;
    } else if (j.repair || j.replace || xt::same(j.source_name, sr::upload)) return P::s_sha;
    U32 code = firmware_write(j, "content.sha256", j.ref_text, refs_size);
    if (code) return code;
    char version[36];
    U32 size = 0;
    bool build = false;
    for (; j.firmware.version[size]; ++size) {
        version[size] = j.firmware.version[size];
        if (version[size] == '+') build = true;
    }
    if (!build) {
        version[size++] = '+';
        version[size++] = '0';
    }
    version[size++] = '\n';
    code = firmware_write(j, "firmware.version", reinterpret_cast<uint8_t*>(version), size);
    if (code) return code;
    char manifest[512], hash[65], crc[9];
    for (U32 i = 0; i < 64; ++i) hash[i] = char(j.os_hash[i]);
    hash[64] = 0;
    const auto& os = j.entries[j.os_index];
    xt::hex32(crc, os.crc32);
    crc[8] = 0;
    xyf_core::json::Writer w;
    w.begin(manifest, sizeof(manifest), "xy-forever.package");
    w.text("type", "firmware");
    w.text("kind", "official");
    w.text("name", "OP-XY");
    w.text("version", j.firmware.version);
    w.text("content", "factory");
    w.number("bytes", os.size);
    w.text("crc32", crc);
    w.text("sha256", hash);
    const U32 n = w.end();
    if (!n) return P::s_state;
    const auto* bytes = reinterpret_cast<const uint8_t*>(manifest);
    code = firmware_write(j, "manifest.json", bytes, n);
    if (code) return code;
    if (!firmware_sha(bytes, n, j.ref_text)) return P::s_sha;
    U32 used = 64;
    for (const char* s = "  manifest.json\n"; *s; ++s) j.ref_text[used++] = uint8_t(*s);
    for (uint8_t b : j.os_hash) j.ref_text[used++] = b;
    for (const char* s = "  os.ldr\n"; *s; ++s) j.ref_text[used++] = uint8_t(*s);
    return firmware_write(j, "files.sha256", j.ref_text, used);
}

// Where bytes of a listed file go under edited-121/: a name still free, or one that has them already (kept).
// noinline: the build's check of call targets.
__attribute__((noinline)) static U32 firmware_aside(PackImportJob& j, const char* rel, uint32_t size,
                                                    const uint8_t* hex, char* path, bool& kept) {
    if (!join(path, sr::edited, "/", rel) || file_client::make_folders(path, mounted)) return P::s_storage;
    const U32 end = U32(xt::length(path));
    for (U32 n = 2; n != 100; ++n) {
        xyf::managed_asset::File there;
        const int absent = j.io.stat_asset(path, there);
        if (absent) return absent < 0 ? P::s_storage : P::s_ok;
        const U32 code = there.size == size ? firmware_verify(j, path, size, hex) : U32(P::s_sha);
        kept = code == P::s_ok;
        if (code != P::s_sha) return code;
        if (end + 4 > file_engine::max_path) break;
        path[end] = '.';
        decimal_text(path + end + 1, n);
    }
    return P::s_storage;
}

// noinline, both: as firmware_aside. A step: blob::advance's answer, or 3 when cancelled.
__attribute__((noinline)) static int firmware_restore_step(PackImportJob& j) {
    return pack_import_checkpoint(&j) ? xyf::blob::advance(j.edit, j.io) : 3;
}
// A stored blob's bytes as an ordinary file at path.
__attribute__((noinline)) static U32 firmware_restore(PackImportJob& j, const char* blob, const char* path,
                                                      const uint8_t* digest, uint32_t size) {
    const U32 code = firmware_space(j, size);
    if (code) return code;
    xyf::blob::scratch_name(j.partial, size);
    xyf::blob::Copy& c = j.edit;
    if (j.io.unlink(j.partial) < 0 || !xyf::blob::begin_restore(c, blob, j.partial, path, digest)) return P::s_storage;
    int step;
    while (!(step = firmware_restore_step(j))) {}
    if (step != 2) {
        xyf::blob::abandon(c, j.io);
        return step == 3 ? P::s_cancelled : P::s_storage;
    }
    if (j.io.publish_blob_link(j.partial, path)) return P::s_storage;
    j.partial[0] = 0;
    return P::s_ok;
}

// The baseline lists the files that differed from 1.2.1's when factory content was first saved, at their own hashes.
// The original list drops them, so each is kept before 1.2.1 is published. With an entry to replace they are the
// owner's edits: a live one becomes an ordinary file in place, which a switch leaves alone (factory_asset). One
// another firmware's file replaced goes to edited-121/, as does the catalog, which always follows the firmware. With no
// entry they can also be what an earlier release shipped, so 1.2.1's own files go live and all of these go to
// edited-121/. A cut repeats this and finds what is kept already.
static U32 firmware_keep_edits(PackImportJob& j) {
    uint8_t* const text = firmware_buffer();
    uint32_t bytes = 0;
    U32 code = file_client::read_file(xc::managed_list, 0, false, text, firmware_buffer_bytes, bytes, mounted);
    if (code) return code == P::s_not_found ? U32(P::s_ok) : code;
    xc::Line l;
    bool bad;
    U32 ref = 0;
    for (U32 at = 0; xc::line(text, bytes, at, l, bad); at = l.next) {
        char rel[xc::max_rel + 1], path[file_engine::max_path], blob[file_engine::max_path];
        for (U32 i = 0; i != l.bytes; ++i) rel[i] = char(text[l.path + i]);
        rel[l.bytes] = 0;
        while (ref < j.refs && pack_path_before(pack_import_relative(j, j.ref_order[ref]), rel)) ++ref;
        uint8_t digest[32];
        if (!xt::hex_bytes(reinterpret_cast<const char*>(text + l.hash), 64, digest, 32)) return P::s_storage;
        if (ref < j.refs && xt::same(pack_import_relative(j, j.ref_order[ref]), rel) &&
            xc::hash_equal(j.references[j.ref_order[ref]], digest))
            continue;
        ml::blob_path(blob, reinterpret_cast<const char*>(text + l.hash));
        xyf::managed_asset::File sealed, live;
        const int missing = j.io.stat_asset(blob, sealed);
        if (missing < 0) return P::s_storage;
        if (missing) continue;
        if (!join(path, xc::root, rel)) return P::s_storage;
        const bool there =
            !xt::same(rel, xc::catalog) && xc::allowed(xc::Use::install, path, false) && !j.io.stat_asset(path, live);
        const uint8_t* hex = text + l.hash;
        if (there && live.size == sealed.size && !live.blob) { // an ordinary file: kept there before a cut?
            code = firmware_verify(j, path, sealed.size, hex);
            if (!code) continue;
            if (code != P::s_sha) return code;
        }
        if (!j.replace || !there || !xyf::managed_asset::same_file(sealed, live)) {
            bool kept = false;
            if ((code = firmware_aside(j, rel, sealed.size, hex, path, kept))) return code;
            if (kept) continue;
        }
        if ((code = firmware_restore(j, blob, path, digest, sealed.size))) return code;
        menu_log_event("Edited factory file kept", path);
    }
    return P::s_ok;
}

// The replaced entry's folder leaves the library under a deleted entry's name: a later start removes it. After a cut
// here, the archive still in the inbox imports as new.
static int firmware_retire(PackImportJob& j) {
    char old[file_engine::max_path];
    return gone_path(old) ? -1 : j.io.rename(j.target, old);
}

static bool firmware_hash_is(const uint8_t* a, const uint8_t* b) { // both 64 hex
    U32 i = 0;
    while (i != 64 && a[i] == b[i]) ++i;
    return i == 64;
}
// The files in content/ are their stored files again: one a repair wrote anew is another file than the live name's,
// whichever firmware the live files are for (the content record's list, else the baseline's). Before the upload goes, so
// a cut repeats it. An owner's file (writable) stays. An unfinished content switch does this itself.
static U32 firmware_relink(PackImportJob& j) {
    const uint8_t* const text = firmware_buffer();
    uint32_t bytes = 0;
    U32 code =
        file_client::read_file(xc::record_path, 0, false, firmware_buffer(), firmware_buffer_bytes, bytes, mounted);
    const bool record = code != P::s_not_found;
    if (!record) { // the baseline's are live for 1.2.1 alone (a record's .old: its unfinished switch starts over)
        const xyf::catalog::Catalog* c = xyf_boot::catalog();
        if (!c || c->default_index >= c->count || !xt::same(c->items[c->default_index].id, "opxy-121")) return P::s_ok;
        code = file_client::read_file(xc::managed_list, 0, false, firmware_buffer(), firmware_buffer_bytes, bytes,
                                      mounted);
        if (code == P::s_not_found) return P::s_ok;
    }
    if (code) return code;
    if (record) {
        xc::State state;
        xc::parse(text, bytes, state);
        if (state.kind != xc::official && state.kind != xc::installed) return P::s_ok;
    }
    for (U32 at = 0, end; at < bytes; at = end + 1) {
        for (end = at; end != bytes && text[end] != '\n';) ++end;
        // ["PATH","SHA-256"] in the record, SHA-256  PATH in a list
        const U32 name = at + (record ? 2 : 66);
        U32 size = 0;
        while (name + size < end && text[name + size] != '"') ++size;
        const U32 hash = record ? name + size + 3 : at;
        if (!size || size > xc::max_rel || hash + 64 > end) continue;
        U32 ref = 0;
        while (ref != j.refs && !firmware_hash_is(j.references[ref], text + hash)) ++ref;
        if (ref == j.refs || !j.source.sent(j.zip_at + j.entries[j.ref_members[ref]].local_offset)) continue;
        if (!pack_import_checkpoint(&j)) return P::s_cancelled;
        char rel[xc::max_rel + 1], path[file_engine::max_path], blob[file_engine::max_path];
        for (U32 i = 0; i != size; ++i) rel[i] = char(text[name + i]);
        rel[size] = 0;
        if (!join(path, xc::root, rel) ||
            !xc::allowed(xt::same(rel, xc::catalog) ? xc::Use::catalog : xc::Use::install, path, false))
            continue;
        firmware_blob_path(j, ref, blob);
        xyf::managed_asset::File stored, live;
        if (j.io.stat_asset(blob, stored)) return P::s_storage;
        const int absent = j.io.stat_asset(path, live);
        if (absent < 0) return P::s_storage;
        if (!absent && (!live.sealed || xyf::managed_asset::same_file(stored, live))) continue;
        if (absent && file_client::make_folders(path, mounted)) return P::s_storage;
        ml::temporary(j.partial, stored.size);
        if (j.io.unlink(j.partial) < 0 || j.io.stage_blob_link(j.partial, j.references[ref]) ||
            j.io.publish_blob_link(j.partial, path))
            return P::s_storage;
        j.partial[0] = 0;
    }
    return P::s_ok;
}
// The end of an installed firmware's import (code: how it went). What a failed one brought back goes live too: its
// upload may be set aside now.
static U32 firmware_repaired(PackImportJob& j, U32 code) {
    if (!(j.installed || j.repair || j.replace) || !j.firmware.id[0] || !j.refs || code == P::s_cancelled ||
        j.io.lost())
        return code;
    if (!pack_import_close(j) || j.source.close()) return code ? code : U32(P::s_storage);
    const U32 linked = firmware_relink(j);
    return code ? code : linked;
}

// Open-XY uses the installed 1.2.1 factory set, including after its original entry was
// removed. The archive remains in the inbox until the last rename, so a cut repeats this
// step through the verified duplicate path. Leave an already current baseline untouched.
static U32 firmware_baseline(PackImportJob& j) {
    if (!xt::same(j.firmware.id, "opxy-121")) return P::s_ok;
    const U32 n = pack_import_refs(j);
    uint8_t hash[64];
    if (!firmware_sha(j.ref_text, n, hash)) return P::s_sha;
    const U32 current = firmware_verify(j, xc::managed_list, n, hash);
    if (!current || current == P::s_cancelled || j.io.lost()) return current;
    if (j.io.mkdir(scratch_folder) || j.io.mkdir(xc::saved_folder)) return P::s_storage;
    for (U32 i = 0; i < j.refs; ++i) {
        if (!xt::same(pack_import_relative(j, i), xc::catalog)) continue;
        char path[file_engine::max_path];
        ml::blob_path(path, reinterpret_cast<const char*>(j.references[i]));
        xyf::managed_asset::File blob, saved;
        if (j.io.stat_asset(path, blob)) return P::s_storage;
        const int absent = j.io.stat_asset(xc::saved_catalog, saved);
        if (absent < 0) return P::s_storage;
        if (!absent && xyf::managed_asset::same_file(blob, saved)) break;
        ml::temporary(j.partial, j.entries[j.ref_members[i]].size);
        if (j.io.unlink(j.partial) < 0 || j.io.stage_blob_link(j.partial, j.references[i]) ||
            j.io.publish_blob_link(j.partial, xc::saved_catalog))
            return P::s_storage;
        j.partial[0] = 0;
        break;
    }
    for (U32 i = 0; i < 2; ++i) {
        xyf::blob::scratch_name(j.partial, n);
        if (j.io.unlink(j.partial) < 0) return P::s_storage;
        uint32_t written = 0, crc = 0;
        const U32 code = file_client::write_file(j.partial, j.ref_text, n, xyf::crc::update(0, j.ref_text, n), written,
                                                 crc, mounted);
        if (code) return code;
        if (j.io.publish_blob_link(j.partial, i ? xc::managed_list : xc::saved_list)) return P::s_storage;
        j.partial[0] = 0;
    }
    return P::s_ok;
}
