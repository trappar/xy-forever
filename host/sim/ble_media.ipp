// Included by ble_board.cpp. Only the simulator has this independent storage. The public
// directory is the card's live view. During a transaction the checkpoint records what a
// cold start may see instead. A stable checkpoint has no data that can restore a user file.
namespace card {
constexpr U32 max_job = owner::header_bytes + image_bytes, max_ticket = sizeof(Record);
constexpr U32 harness_job = sizeof(Record) + image_bytes;
enum Stage : Byte { stable, cached, data, renamed, uncertain };
constexpr Byte uncertain_before = 1, empty_before = 2;
struct Header {
    Byte magic[4] = {'B', 'C', 'D', 1};
    Byte owner = 0, stage = stable, loss = 0, prior = 0;
    U32 old_size = 0, new_size = 0;
    hash::Digest head = {}, proposed = {};
};
static_assert(sizeof(Header) == 80, "card checkpoint format");
hash::Digest digest(const Bytes& bytes) {
    hash::Sha256 sha;
    hash::Digest result;
    if (!sha.update(bytes.data(), U32(bytes.size())) || !sha.finish(result)) crash("card checksum");
    return result;
}
bool directory(const std::string& path, bool optional = false) {
    struct stat st;
    return lstat(path.c_str(), &st) ? optional && errno == ENOENT : S_ISDIR(st.st_mode);
}
bool regular(const std::string& path, bool missing = false) {
    struct stat st;
    return lstat(path.c_str(), &st) ? errno == ENOENT : !missing && S_ISREG(st.st_mode) && st.st_nlink == 1;
}
bool sync_path(const std::string& path, bool folder) {
    int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | (folder ? O_DIRECTORY : 0));
    if (fd < 0) return false;
    const bool flushed = !fsync(fd);
    return !close(fd) && flushed;
}
struct Checkpoint {
    std::string partition = shared->bootpart, path = partition + ".ble-card";
    std::string base = std::string(shared->root) + "/xy-forever", job = base + "/bluetooth.job";
    Header h;
    Bytes before, next;
    std::string ticket() const { return partition + ".ble-job"; }
    std::string scratch(U32 size) const {
        const char* bytes = size == max_job             ? "0003bcb0" :
                            size == harness_job         ? "0003bc90" :
                            size == owner::header_bytes ? "00000060" :
                                                          "00000040";
        return base + "/tmp/put-" + bytes + "-454c4258";
    }
    std::string temp() const { return scratch(h.new_size); }
    bool stray() const {
        // Keep the ordinary startup sweep away from an unidentified upload after recovery.
        return !regular(scratch(max_job), true) || !regular(scratch(harness_job), true) ||
               !regular(scratch(owner::header_bytes), true) || !regular(scratch(sizeof(Record)), true);
    }
    bool safe() const {
        return directory(shared->root) && directory(base) && directory(base + "/tmp", true) && regular(job) &&
               (h.owner || regular(ticket())) && regular(path) && regular(temp());
    }
    bool active() const { return h.stage == cached || h.stage == data || h.stage == renamed; }
    bool valid_intent() const {
        // This checkpoint is private, but a malformed intent must never direct recovery writes.
        // The native reader checks the complete canonical record with the original identity.
        if (h.loss > 3 || (h.prior & ~(empty_before | uncertain_before)) || (h.old_size && (h.prior & empty_before)))
            return false;
        if (!active()) return true;
        const Byte* p = next.data();
        const bool writing = p[5] == 1, checking = p[5] == 4, failed = p[5] == 2;
        const bool with_image = writing || (failed && !h.owner);
        const U32 header = h.owner ? owner::header_bytes : sizeof(Record);
        if (std::memcmp(p, "XBLE", 4) || (h.owner ? (p[4] != 2 && p[4] != 3) : p[4] != 1) || !p[5] || p[5] > 4 ||
            !p[6] || p[6] > attempts || p[7] != 0xb0 || p[24] > 1 || (h.owner && !p[24]) || (checking && !h.owner) ||
            p[25] > attempts || bool(p[25]) != (h.owner && (checking || failed)) ||
            next.size() != header + (with_image ? image_bytes : 0u))
            return false;
        return !with_image || approved(p + header, p[24] ? release(App::v102).pin : fixture);
    }
    Load load() {
        Bytes raw;
        const Load state = read_file(path, raw, sizeof(h) + 2 * max_job + 32);
        if (state != Load::present) return state;
        if (raw.size() < sizeof(h) + 32) return Load::failed;
        hash::Digest sum;
        std::memcpy(sum.bytes, raw.data() + raw.size() - 32, 32);
        raw.resize(raw.size() - 32);
        if (!hash::equal(sum, digest(raw))) return Load::failed;
        std::memcpy(&h, raw.data(), sizeof(h));
        const U32 header = h.owner ? owner::header_bytes : sizeof(Record);
        if (std::memcmp(h.magic, Header{}.magic, 4) || h.owner > 1 || h.stage > uncertain || h.old_size > max_job ||
            h.new_size > max_job || raw.size() != sizeof(h) + h.old_size + h.new_size ||
            (active() ? (h.new_size != header && h.new_size != header + image_bytes) : (h.new_size || h.old_size)))
            return Load::failed;
        before.assign(raw.begin() + sizeof(h), raw.begin() + sizeof(h) + h.old_size);
        next.assign(raw.begin() + sizeof(h) + h.old_size, raw.end());
        return valid_intent() ? Load::present : Load::failed;
    }
    bool store() const {
        Bytes bytes(sizeof(h));
        std::memcpy(bytes.data(), &h, sizeof(h));
        bytes.insert(bytes.end(), before.begin(), before.end());
        bytes.insert(bytes.end(), next.begin(), next.end());
        const auto sum = digest(bytes);
        bytes.insert(bytes.end(), sum.bytes, sum.bytes + 32);
        return regular(path) && publish(path, bytes);
    }
    bool settle(bool ok, bool granted = false) {
        if (granted) h.head = h.proposed;
        h.proposed = {};
        h.loss = h.prior = 0;
        h.stage = ok ? stable : uncertain;
        h.old_size = h.new_size = 0;
        before.clear();
        next.clear();
        return store();
    }
    bool begin(const Bytes& proposed, const Bytes& grant) {
        const auto loaded = load();
        if (shared->ble_uncertain || loaded == Load::failed || active() ||
            (loaded == Load::present && h.owner != shared->ble_owner))
            return false;
        h.owner = Byte(shared->ble_owner.load());
        h.loss = Byte(shared->ble_loss.load());
        next = proposed;
        h.new_size = U32(next.size());
        if (!safe() || !regular(temp(), true)) return false;
        const auto was = read_file(job, before, max_job, true);
        if (was == Load::failed) return false;
        h.old_size = U32(before.size());
        if (!h.owner) h.proposed = digest(grant); // the legacy adapter's synthetic authority only
        // Retain a private identity even through a second cut during explicit recovery.
        // It is never an automatic fallback if the previous publication was uncertain.
        h.prior =
            (h.stage == uncertain ? uncertain_before : 0) | (was == Load::present && before.empty() ? empty_before : 0);
        h.stage = cached;
        return valid_intent() && store();
    }
    // Called by A after closing YAFFS, for this specific transaction and no other operation.
    bool flush() {
        if (load() != Load::present || (h.stage != cached && h.stage != data) || !safe()) return false;
        const auto file = h.stage == cached ? temp() : job;
        Bytes visible;
        if (read_file(file, visible, max_job) != Load::present || visible != next || !sync_path(file, false) ||
            !sync_path(base + "/tmp", true) || !sync_path(base, true))
            return false;
        if (h.stage == data && !regular(temp(), true)) return false;
        h.stage = h.stage == cached ? data : renamed;
        return store();
    }
    bool grant(const Bytes& ticket_bytes) {
        if (load() != Load::present || h.stage != renamed || !safe() || !hash::equal(digest(ticket_bytes), h.proposed))
            return false;
        return publish(ticket(), ticket_bytes);
    }
    bool finish() {
        Bytes actual;
        return read_file(ticket(), actual, max_ticket) == Load::present && hash::equal(digest(actual), h.proposed) &&
               settle(true, true);
    }
    bool restore() const {
        if (!before.empty() || (h.prior & empty_before)) return publish(job, before);
        return !unlink(job.c_str()) && sync_path(base, true);
    }
    // Only before the processors start. Never reconstruct either authority from the public job.
    bool recover(int loss) {
        if (!active()) return true;
        if (!safe()) return false;
        Bytes visible, tmp, grant;
        const auto current = read_file(job, visible, max_job, true);
        const auto scratch = read_file(temp(), tmp, max_job, true);
        const auto ticket_state = h.owner ? Load::missing : read_file(ticket(), grant, max_ticket);
        const bool previous = !(h.prior & uncertain_before) && ticket_state == Load::present &&
                              hash::equal(digest(grant), h.head) && grant.size() >= sizeof(Record) &&
                              before.size() >= sizeof(Record) &&
                              !std::memcmp(grant.data(), before.data(), sizeof(Record));
        const bool issued =
            h.stage == renamed && ticket_state == Load::present && hash::equal(digest(grant), h.proposed);
        log("Bluetooth: interrupted storage phase %u, cache loss mode %d, new authority %u", h.stage, loss, issued);
        const bool prior_visible =
            visible == before && (current == Load::present) == (!before.empty() || bool(h.prior & empty_before));
        if (current == Load::failed || scratch == Load::failed || ticket_state == Load::failed ||
            (!prior_visible && (h.stage == cached || visible != next)))
            return settle(false, issued);
        if (scratch == Load::present) {
            // Never claim a stray temporary after a committed rename. A flushed temporary must
            // be complete. Before the flush require our entire record and exact remaining prefix.
            if (h.stage == renamed || !prior_visible || tmp.size() < (h.owner ? owner::header_bytes : sizeof(Record)) ||
                (h.stage == data && tmp != next) || tmp.size() > next.size() ||
                !std::equal(tmp.begin(), tmp.end(), next.begin()))
                return settle(false, issued);
            if (h.stage == cached && loss == 2) {
                const auto name = temp();
                tmp.resize(tmp.size() / 2);
                // Commit uncertainty before injecting damage. A second cut cannot tear it twice.
                return settle(false) && publish(name, tmp);
            }
            // Drop just this transaction's orphan before reusing its name.
            if (unlink(temp().c_str()) || !sync_path(base + "/tmp", true)) return false;
        }
        if (h.stage == data && visible == next && !prior_visible && loss == 2) {
            // Out-of-order persistence: the new name with mixed sectors. Do not infer a grant.
            Bytes mixed = next;
            for (size_t i = 0; i < mixed.size() / 2; ++i) mixed[i] = i < before.size() ? before[i] : 0xff;
            if (mixed == next || mixed == before) mixed.back() ^= 1;
            return settle(false) && publish(job, mixed);
        }
        if (h.owner) {
            // Only card persistence matters here. No private record can authorize another erase.
            if (visible == next && !prior_visible &&
                ((h.stage == data && loss == 0) || (h.stage == renamed && loss == 3)))
                return restore() && settle(false);
            return settle(h.stage == renamed && visible == next);
        }
        if (issued) {
            // A later public rollback cannot restore the old authority or refund a spent try.
            if (loss == 3 && visible == next && !prior_visible) return restore() && settle(false, true);
            return settle(visible == next, true);
        }
        // A cached rename can disappear. If it persisted before the ticket, a matching older
        // grant permits only the prior checkpoint: no erase could have begun under the new one.
        if (visible == next && visible != before && ((h.stage == data && loss == 0) || previous)) {
            if (!restore()) return false;
            visible = before;
        }
        return settle(previous && visible == before);
    }
};
}
