// Part of usb_menu_content.cpp. Recovery borrows the switch's single job slot and bounded IO
// steps. It never selects or boots an image. The two independent results live for this boot.
namespace sr = xyf::stock_recovery;
U32 recovery_checked XYF_DATA = 0;
U32 recovery_os XYF_DATA = 0;
U32 recovery_content XYF_DATA = 0;

static U32 recovery_start(bool menu) {
    if (journal_present || recovery_pending || recovery_offer) return P::s_busy;
    const U32 code = content_start("opxy-121", menu, false, false);
    if (code) return code;
    recovery_checked = recovery_os = recovery_content = 0;
    auto& c = cslot();
    c.verify_stock = true;
    c.unreadable = false;
    xc::note(c.job, "Checking stock OS");
    c.job.total = stock_bytes() + official_bytes(); // done, total: bytes (the files are very uneven)
    c.job.list.capacity = 3 * xc::text_capacity; // OS read uses list + record + plan, all idle
    return P::s_ok;
}
U32 recovery_begin() { return recovery_start(true); }
void recovery_command(uint8_t seq, const uint8_t* payload, U32 length) {
    if (length != 4 || P::get32(payload) > 1) return (void)status_only(P::t_recovery, seq, P::s_bad_request);
    const bool start = P::get32(payload) != 0;
    if (start) {
        // The setup's own check goes through recovery_begin.
        // Its record "done" is a job of its own: a check begun before that is seen ended would hide how it ended.
        const bool setup = xy_forever::mods_io::setup_or_plan() || setup_ending();
        const U32 code = setup ? U32(P::s_busy) : recovery_start(false);
        if (code) return (void)status_only(P::t_recovery, seq, code);
    }
    uint8_t p[24];
    const U32 values[] = {P::s_ok,     start ? cslot().id : 0u, recovery_checked,
                          recovery_os, recovery_content,        xo::path_count};
    for (U32 i = 0; i < 6; ++i) P::put32(p + i * 4, values[i]);
    result.last_status = P::s_ok;
    send(P::t_recovery, seq, p, sizeof(p));
}

// Every stock file is read and hashed, so the check gets longer slices than a switch, as does the restore, which
// copies them: a pass still ends within about 100 ms with the menu's own turns and frame. The step that passes the
// slice ends it, so a slow write adds only its own time.
const U32 recovery_slice_ms = 40;
// One piece per step, including large samples. Never infer integrity from an inode or a name.
static U32 recovery_hash(xc::Job& j, ContentIo& io) {
    if (!j.sub) {
        j.fd = io.open(j.path, false);
        if (j.fd == -2) return xc::x_missing;
        if (j.fd < 0) return xc::x_failed;
        j.sha.reset();
        j.offset = 0;
        j.sub = 1;
        return xc::x_more;
    }
    const int n = io.read_hash(j.fd, j.sha);
    if (n > 0) {
        j.offset += U32(n);
        return xc::x_more;
    }
    const int closed = io.close(j.fd);
    j.sub = 0;
    j.fd = -1;
    return !n && !closed && j.sha.finish(j.digest) ? xc::x_done : xc::x_failed;
}
// A whole candidate file, as xc::load. One that cannot be read is passed over like a missing one, for the next
// candidate may be good. Only a lost storage link ends the check.
static U32 recovery_load(xc::Job& j, ContentIo& io, xc::Text& t) {
    const U32 r = xc::load(j, io, j.path, t, t.capacity);
    if (r != xc::x_failed || io.lost()) return r;
    j.stage = xc::st_info;
    j.error = j.code = 0;
    return xc::x_missing;
}
// Never replace a live name through a linked parent. The manifest is sorted by path,
// so the last checked parent is useful for successive files in the same directory.
static bool recovery_live_path(xc::Job& j, ContentIo& io) {
    U32 last = xc::root_bytes - 1;
    for (U32 i = xc::root_bytes; j.path[i]; ++i)
        if (j.path[i] == '/') last = i;
    if (!xc::join(j.key, "", xc::bytes(j.path), last)) return false;
    if (!xt::same(j.folder, j.key)) {
        U32 start = sizeof("/yaffs2/") - 1;
        for (U32 i = start; i <= last; ++i) {
            if (j.path[i] != '/') continue;
            j.path[start - 1] = j.path[i] = 0;
            const int kind = pack_kind(io, j.path, j.path + start);
            j.path[start - 1] = j.path[i] = '/';
            if (kind != 1) return false;
            start = i + 1;
        }
        if (!xc::join(j.folder, j.key)) return false;
    }
    return pack_kind(io, j.folder, j.path + last + 1) == 0;
}

// The path of the next place an OS 1.2.1 can be (j.source). False: none left.
static bool recovery_os_path(xc::Job& j) {
    const char* const paths[] = {sr::os,     sr::backup,       "/yaffs2/xy-forever/firmware/opxy-121/os.ldr",
                                 xa::source, "/yaffs2/os.ldr", "/yaffs2/previous-os.ldr"};
    if (j.source >= 6 + j.candidate_count) return false;
    if (j.source < 6) xc::join(j.path, paths[j.source]);
    else join(j.path, xc::firmware, j.candidates[j.source - 6], "/os.ldr");
    return true;
}
// The factory list into j.official, from the first place with the right one (j.candidate). x_missing: none has it.
static U32 recovery_list(xc::Job& j, ContentIo& io) {
    // A matching complete set from any installed release is equally usable.
    const char* const paths[] = {sr::list, sr::pin, xc::managed_list, xc::saved_list};
    if (j.candidate >= 4 + j.candidate_count) return xc::x_missing;
    if (!j.sub) {
        xc::note(j, "Checking factory list");
        if (j.candidate < 4) xc::join(j.path, paths[j.candidate]);
        else join(j.path, xc::firmware, j.candidates[j.candidate - 4], "/content.sha256");
        xyf::managed_asset::File file;
        if (io.stat_asset(j.path, file) || file.size > j.official.capacity) {
            ++j.candidate;
            return xc::x_more;
        }
    }
    const U32 r = recovery_load(j, io, j.official);
    if (r == xc::x_more || r == xc::x_failed) return r;
    if (r == xc::x_done && sha_equal(j.digest.bytes, official_digest(false)) && xc::index_official(j) &&
        j.official_count && j.official_catalog != ~0u)
        return xc::x_done;
    ++j.candidate;
    return xc::x_more;
}

// Only for the two stock jobs. A copies to a new scratch file while B hashes the source.
// Both jobs then use their ordinary read-back and publication steps. On a lost link op 9
// or the end of A's session closes both files.
namespace ma = xyf::managed_asset;
static ma::Result stock_copy(xyf::blob::Copy& c, ContentIo& io, const char* scratch, bool ordinary) {
    enum : U32 { create, open, transfer };
    if (c.stage == create) {
        if (io.create_blob(scratch, ordinary)) return ma::storage;
        c.hash.reset();
        c.stage = open;
        return ma::more;
    }
    if (io.lost()) return ma::storage;
    const bool opening = c.stage == open;
    const auto r = opening ? file_client::copy_source(c.source) : file_client::copy_piece(c.hash);
    if (r.outcome) io.fail(r);
    else if (opening ? r.value == P::s_ok : r.value > 0) {
        c.stage = transfer;
        return ma::more;
    }
    if (io.lost() || io.close_blob() || r.outcome) return ma::storage;
    if (opening || r.value < 0) {
        if ((opening ? U32(r.value) : r.error) != P::s_not_found) return ma::storage;
        cslot().unreadable = true;
        return ma::source;
    }
    return xyf::blob::matches(c) ? ma::ready : ma::source;
}

static ma::Result recovery_save(ma::Asset& a, ContentIo& io) {
    if (a.stage != ma::open_source) return ma::step(a, io);
    const auto result = stock_copy(a.copy, io, a.seal, false);
    a.writing = result == ma::more;
    if (result != ma::ready) return result;
    a.sealing = true;
    a.stage = ma::open_check;
    return ma::more;
}

// Stage large files while verifying their source. Leave small ones to the ordinary
// restore: at 32 KiB the stock list needs 442 temporary names for 97% of the bytes.
// A repair, a short volume or a preview can always use the ordinary two passes.
static bool prepare_copy(xc::Job& j, ContentIo& io, const uint8_t* hex) {
    auto& copies = cslot().copies;
    ma::File file;
    if (io.stat_asset(j.path, file) || !file.blob || file.size < 32768u || file.size > official_bytes() - copies.bytes)
        return false;
    copies.sizes[j.index] = file.size;
    copies.name(j.part, j.index);
    uint8_t expected[32];
    auto& c = j.asset.copy;
    if (!xt::hex_bytes(reinterpret_cast<const char*>(hex), 64, expected, 32) ||
        !xyf::blob::begin_restore(c, j.path, j.part, "", expected) || io.unlink(j.part) < 0) {
        copies.sizes[j.index] = 0;
        return false;
    }
    copies.count = j.index + 1;
    copies.bytes += file.size;
    return true;
}

static __attribute__((noinline)) void recovery_tick(xc::Job& j, ContentIo& io) {
    enum : U32 {
        os_scan,
        os_save,
        list_scan,
        asset_scan,
        asset_begin,
        asset_save,
        pin_check,
        pin_save,
        list_save,
        copying
    };
    if (uninstall_check_closed() &&
        (j.leg == os_scan || j.leg == list_scan || j.leg == asset_scan || j.leg == pin_check)) { // only reads
        xc::abandon(j, io);
        return xc::fail(j, xc::e_cancelled, P::s_cancelled, "Check stopped");
    }
    if (j.leg == os_scan) {
        if (!j.sub) {
            if (!recovery_os_path(j)) {
                j.leg = list_scan;
                j.source = 0;
                return;
            }
            xyf::managed_asset::File file;
            if (io.stat_asset(j.path, file) || file.size != stock_bytes() || file.size > j.list.capacity) {
                ++j.source;
                return;
            }
        }
        const U32 r = recovery_load(j, io, j.list);
        if (r == xc::x_more || r == xc::x_failed) return;
        if (r != xc::x_done || !sha_equal(j.digest.bytes, stock_sha())) {
            ++j.source;
            return;
        }
        if (j.source) j.leg = os_save;
        else {
            recovery_os = 1;
            j.leg = list_scan;
        }
        j.source = 0;
        return;
    }
    if (j.leg == os_save) {
        if (!j.sub && io.mkdir(sr::directory)) return xc::fail(j, xc::e_write, 0, sr::directory);
        if (xc::store(j, io, sr::os, j.list.data, j.list.length) == xc::x_done) {
            recovery_os = 1;
            j.leg = list_scan;
        }
        return;
    }
    if (j.leg == list_scan) {
        const U32 r = recovery_list(j, io);
        if (r == xc::x_missing) j.stage = xc::st_done;
        if (r != xc::x_done) return;
        if (cslot().check_space && !uninstall_job.preview && recovery_os && !j.candidate &&
            j.official_count <= xo::path_count) {
            U32 kib, room;
            // Keep the existing exact checks too. Allow space for YAFFS overhead before
            // committing to any early writes, including the remaining small files.
            cslot().copies.enabled = !system_free(kib, &room) && room >= official_bytes() + stock_bytes() + (9u << 20);
        }
        j.done = stock_bytes(); // the OS is over, found or not
        xc::note(j, "Checking factory files");
        j.leg = asset_scan;
        return;
    }
    if (j.leg == pin_check) {
        if (!j.sub) xc::join(j.path, sr::pin);
        const U32 r = recovery_hash(j, io);
        if (r == xc::x_more) return;
        if (r == xc::x_failed) return xc::fail(j, xc::e_read, 0, j.path);
        if (r == xc::x_done && sha_equal(j.digest.bytes, official_digest(false))) {
            recovery_content = 1;
            j.stage = xc::st_done;
        } else j.leg = pin_save;
        return;
    }
    if (j.leg == pin_save || j.leg == list_save) {
        const bool pin = j.leg == pin_save;
        if (!j.sub && (io.mkdir(sr::directory) || io.mkdir(xyf::blob::pack_records) || io.mkdir(sr::pin_dir)))
            return xc::fail(j, xc::e_write, 0, sr::directory);
        if (xc::store(j, io, pin ? sr::pin : sr::list, j.official.data, j.official.length) == xc::x_done) {
            if (pin && j.candidate) j.leg = list_save;
            else {
                recovery_content = 1;
                j.stage = xc::st_done;
            }
        }
        return;
    }
    if (j.index == j.official_count) {
        // Candidate zero is the verified recovery list itself. One is its compatibility pin.
        j.leg = !j.candidate ? pin_check : j.candidate == 1 ? list_save : pin_save;
        return;
    }
    const xc::Ref& f = j.official_refs[j.index];
    const auto* hex = j.official.data + f.hash;
    const U32 sources = f.hash == j.official_catalog ? 3u : 2u;
    auto& copies = cslot().copies;
    if (j.leg == copying) {
        const auto r = stock_copy(j.asset.copy, io, j.part, true);
        if (r == ma::more) return;
        j.leg = asset_scan;
        if (r == ma::ready) {
            j.done += copies.sizes[j.index++];
            return;
        }
        if (r != ma::source || io.unlink(j.part) < 0) return xc::fail(j, xc::e_write, 0, j.part);
        // Retry the ordinary check: it can repair a damaged blob from another source.
        copies.bytes -= copies.sizes[j.index];
        copies.sizes[j.index] = 0;
        copies.enabled = false;
        return;
    }
    if (j.leg == asset_scan) {
        // The blob itself, read in full: a sealed one with the right bytes is kept as it is.
        if (!j.sub) {
            ml::blob_path(j.path, reinterpret_cast<const char*>(hex));
            if (cslot().check_space && copies.enabled && prepare_copy(j, io, hex)) {
                j.leg = copying;
                return;
            }
        }
        const U32 r = recovery_hash(j, io);
        if (r == xc::x_more) return;
        if (io.lost()) return xc::fail(j, xc::e_link, 0, j.path);
        const bool good = r == xc::x_done && xc::hash_equal(hex, j.digest.bytes);
        if (good) {
            xyf::managed_asset::File blob;
            if (io.stat_asset(j.path, blob)) return xc::fail(j, xc::e_read, 0, j.path);
            if (blob.blob) {
                ++j.index;
                j.done += j.offset;
                return;
            }
        }
        j.source = good ? 0 : 1;
        cslot().bad_blob = !good && r != xc::x_missing;
        cslot().unreadable = false;
        j.leg = asset_begin;
        return;
    }
    if (j.leg == asset_begin) {
        // Made again from the first source with the right bytes: the unsealed blob, the live file, the saved catalog.
        // The new file is sealed and read back before it takes the name. Other live names of a bad blob, even
        // damaged, remain untouched.
        if (j.source == sources) {
            j.stage = xc::st_done;
            return;
        }
        if (!j.source) ml::blob_path(j.path, reinterpret_cast<const char*>(hex));
        else if (j.source == 1) xc::join(j.path, xc::root, j.official.data + f.path, f.bytes);
        else xc::join(j.path, xc::saved_catalog);
        if (j.source == 1 && !recovery_live_path(j, io)) {
            if (io.lost()) return xc::fail(j, xc::e_link, 0, j.path);
            ++j.source;
            return;
        }
        if (!xyf::managed_asset::begin(j.asset, j.path, hex, true, cslot().bad_blob))
            return xc::fail(j, xc::e_write, 0, j.path);
        j.leg = asset_save;
        return;
    }
    auto& a = j.asset;
    const auto result = recovery_save(a, io);
    if (result == xyf::managed_asset::more) return;
    if (result != xyf::managed_asset::ready) {
        // A source that is missing, cannot be read or has other bytes: the next one. Nothing but scratch was written.
        const bool next = result == xyf::managed_asset::source || a.stage == xyf::managed_asset::stat_kept;
        xyf::managed_asset::abandon(a, io);
        if (next && !io.lost()) {
            ++j.source;
            j.leg = asset_begin;
            return;
        }
        return xc::fail(j, io.lost() ? xc::e_link : xc::e_verify, 0, j.path);
    }
    // The live name still has the verified original bytes. Reuse the sealed blob for it.
    if ((!j.source || a.bound ? io.unlink(a.alias) : io.publish_blob_link(a.alias, j.path)) < 0)
        return xc::fail(j, xc::e_rename, 0, j.path);
    ++j.index;
    j.done += a.kept.size;
    j.leg = asset_scan;
}
