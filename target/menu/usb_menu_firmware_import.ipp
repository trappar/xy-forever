// Part of usb_menu_pack_members.cpp. Firmware uses the pack reader, job exclusion, progress records,
// STOP and publication. Only os.ldr gets a library path; each factory member is a hash reference.
static const char factory_prefix[] = "firmware/blackfin/content/";
static const char firmware_root[] = "/yaffs2/xy-forever/firmware";
static const char digits[] = "0123456789abcdef";
static void firmware_hex(uint8_t* out, const pack_hash::Digest& hash) {
    for (U32 i = 0; i < 32; ++i) {
        out[2 * i] = digits[hash.bytes[i] >> 4];
        out[2 * i + 1] = digits[hash.bytes[i] & 15];
    }
}

// Hash before writing. Keep one member in the existing job workspace to avoid a second inflate on a
// miss. Larger assets stream twice on a miss, never twice when already present.
static U32 firmware_extract(PackImportJob& j, U32 index, uint8_t* hex) {
    j.hash.reset();
    j.buffered = 0;
    zip::Extraction result;
    const auto status = zip::extract(j.archive, index, j.inflate, {&j, pack_import_sink}, result, &j.work);
    if (!j.source.settle()) return P::s_storage;
    if (status == zip::Status::cancelled) return P::s_cancelled;
    if (status != zip::Status::ok) return status == zip::Status::checksum ? P::s_crc : P::s_image;
    pack_hash::Digest d;
    if (!j.hash.finish(d)) return P::s_sha;
    firmware_hex(hex, d);
    return P::s_ok;
}

static U32 firmware_verify(PackImportJob& j, const char* path, U32 size, const uint8_t* expected) {
    const int fd = j.io.open(path, false);
    if (fd < 0) return P::s_storage;
    j.hash.reset();
    U32 bytes = 0, code = P::s_storage;
    for (;;) {
        if (!pack_import_checkpoint(&j)) {
            code = P::s_cancelled;
            break;
        }
        const auto r = file_client::read(fd, j.pending, sizeof(j.pending));
        if (r.outcome) {
            j.io.fail(r);
            break;
        }
        if (r.value < 0 || U32(r.value) > size - bytes) break;
        if (!r.value) {
            uint8_t hex[64];
            pack_hash::Digest d;
            if (bytes != size || !j.hash.finish(d)) break;
            firmware_hex(hex, d);
            code = P::s_ok;
            for (U32 i = 0; i != 64; ++i)
                if (expected[i] != hex[i]) code = P::s_sha;
            break;
        }
        if (!j.hash.update(j.pending, U32(r.value))) break;
        bytes += U32(r.value);
    }
    return j.io.close(fd) ? U32(P::s_storage) : code;
}

U32 firmware_admit(PackImportJob& j) {
    const int folder = pack_kind(j.io, "/yaffs2/xy-forever", "firmware");
    if (folder != 1 && folder != -2) return P::s_refused;
    if (!join(j.target, firmware_root, "/", j.firmware.id)) return P::s_refused;
    const int existing = folder == 1 ? pack_kind(j.io, firmware_root, j.firmware.id) : -2;
    if (existing != 1 && existing != -2) return P::s_storage;
    j.layout.relative_at = sizeof(factory_prefix) - 1;
    j.layout.files = j.layout.bytes = 0;
    bool catalog = false;
    j.os_index = ~0u;
    U32 version = ~0u;
    for (U32 i = 0; i < j.archive.count; ++i) {
        const auto& e = j.entries[i];
        if (e.directory) continue;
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
    U32 code = firmware_extract(j, version, j.os_hash);
    if (code) return code;
    const auto& os = j.entries[j.os_index];
    if (os.size > firmware_buffer_bytes || os.size < 32) return P::s_too_large;
    code = firmware_extract(j, j.os_index, j.os_hash);
    if (code) return code;
    xyf_core::Summary summary;
    const auto* policy = xy_forever_cold_policy;
    if (!policy || xyf_core::inspect(firmware_buffer(), os.size, *policy, summary, &j.work) != xyf_core::Error::ok ||
        summary.entry != 0x11a00000u)
        return j.cancelled ? P::s_cancelled : P::s_image;
    if (existing == 1) {
        char path[file_engine::max_path];
        if (!join(path, j.target, "/os.ldr")) return P::s_refused;
        code = firmware_verify(j, path, os.size, j.os_hash);
        if (code) return code;
        j.installed = true;
    }
    uint8_t space[file_client::space_bytes];
    const auto r = file_client::statfs("/yaffs2", space);
    if (r.outcome || r.value || !P::get32(space)) return P::s_storage;
    U32 hi, lo;
    storage_space_product(P::get32(space), P::get32(space + 8), hi, lo);
    if (!j.installed && !hi && lo < os.size + 128 * 1024u) return P::s_too_large;
    return j.source.close(true);
}

static U32 firmware_write(PackImportJob& j, const char* file, const uint8_t* data, U32 n) {
    char path[file_engine::max_path];
    if (!join(path, j.staging, "/", file) || j.io.unlink(path) < 0) return P::s_storage;
    uint32_t written = 0, crc = 0;
    return file_client::write_file(path, data, n, xyf::crc::update(0, data, n), written, crc, mounted);
}

U32 firmware_window(PackImportJob& j) {
    // Recreate the OS from the checked member even after a cut. A previous partial is never trusted.
    const auto& os = j.entries[j.os_index];
    const int blobs = pack_kind(j.io, "/yaffs2/xy-forever", "blobs");
    if ((blobs != 1 && blobs != -2) || (blobs == -2 && j.io.mkdir(xyf::blob::root)) || j.io.mkdir(firmware_root))
        return P::s_storage;
    const U32 code = firmware_write(j, "os.ldr", firmware_buffer(), os.size);
    if (code) return code;
    char path[file_engine::max_path];
    if (!join(path, j.staging, "/os.ldr")) return P::s_refused;
    return firmware_verify(j, path, os.size, j.os_hash);
}

static U32 firmware_member(PackImportJob& j) {
    const U32 index = j.member++;
    const auto& e = j.entries[index];
    if (e.directory || !sp::starts_with(e.name, factory_prefix)) return P::s_ok;
    auto* hash = j.references[j.refs];
    U32 code = firmware_extract(j, index, hash);
    if (code) return code;
    char path[file_engine::max_path];
    ml::blob_path(path, reinterpret_cast<const char*>(hash));
    xyf::managed_asset::File current;
    const int missing = j.io.stat_asset(path, current);
    if (missing < 0) return P::s_storage;
    if (missing) {
        if (!join(j.partial, j.staging, "/asset.part") || j.io.unlink(j.partial) < 0) return P::s_storage;
        const auto opened = file_client::create_blob(j.partial);
        if (opened.outcome || opened.value) return P::s_storage;
        j.writing = true;
        j.pending_bytes = 0;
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
        if (!code && !pack_import_flush(j)) code = P::s_storage;
        if (!pack_import_close(j)) code = P::s_storage;
        if (code) return code;
        code = firmware_verify(j, j.partial, e.size, hash);
        if (code) return code;
        if (j.io.rename(j.partial, path)) return P::s_storage;
        j.partial[0] = 0;
    } else {
        code = firmware_verify(j, path, e.size, hash);
        if (code) return code;
    }
    j.ref_members[j.refs] = uint16_t(index);
    j.ref_order[j.refs] = uint16_t(j.refs);
    ++j.refs;
    ++pack_import_members;
    pack_import_done = j.refs;
    return P::s_ok;
}

static U32 firmware_record(PackImportJob& j) {
    if (j.refs != j.layout.files) return P::s_state;
    U32 code = firmware_write(j, "content.sha256", j.ref_text, pack_import_refs(j));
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
    for (U32 i = 0; i < 8; ++i) crc[i] = digits[(os.crc32 >> (28 - 4 * i)) & 15];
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
    pack_hash::Digest digest;
    j.hash.reset();
    if (!j.hash.update(bytes, n) || !j.hash.finish(digest)) return P::s_sha;
    firmware_hex(j.ref_text, digest);
    U32 used = 64;
    for (const char* s = "  manifest.json\n"; *s; ++s) j.ref_text[used++] = uint8_t(*s);
    for (uint8_t b : j.os_hash) j.ref_text[used++] = b;
    for (const char* s = "  os.ldr\n"; *s; ++s) j.ref_text[used++] = uint8_t(*s);
    return firmware_write(j, "files.sha256", j.ref_text, used);
}
