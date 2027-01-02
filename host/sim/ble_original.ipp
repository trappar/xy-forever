// Included by ble_board.cpp. These files model private recovery evidence, not a write grant.
// Neither is inside the user volume. A real immutable identity store is still unqualified.
struct RecoveryEvidence {
    std::string original = std::string(shared->bootpart) + ".ble-original";
    std::string compared = std::string(shared->bootpart) + ".ble-compared";

    bool outside_volume() const {
        const auto sep = original.rfind('/');
        const auto parent = sep == std::string::npos ? "." : original.substr(0, sep ? sep : 1);
        char *root = realpath(shared->root, nullptr), *directory = realpath(parent.c_str(), nullptr);
        const bool outside = root && directory && std::string(directory) != root &&
                             std::string(directory).find(std::string(root) + "/") != 0;
        free(root);
        free(directory);
        return outside;
    }
    static bool same(const Original& a, const Original& b) {
        return a.size == owner::digest_bytes && b.size == a.size && !std::memcmp(a.bytes, b.bytes, a.size);
    }
    Load read(Original& out) const {
        Bytes bytes;
        const auto state = read_file(original, bytes, sizeof(Frame::data) + 32);
        if (state != Load::present) return state;
        struct stat st;
        if (lstat(original.c_str(), &st) || (st.st_mode & 0777) != 0400 || bytes.size() <= 32) return Load::failed;
        hash::Digest sum;
        std::memcpy(sum.bytes, bytes.data() + bytes.size() - 32, 32);
        bytes.resize(bytes.size() - 32);
        return hash::equal(sum, card::digest(bytes)) &&
                       identity_digest(bytes.data(), U32(bytes.size()), App::v101, out) ?
                   Load::present :
                   Load::failed;
    }
    bool holds(const Original& expected) const {
        Original copy = {};
        return read(copy) == Load::present && same(copy, expected);
    }
    bool capture(const Byte* line, U32 size) const {
        Original digest = {}, existing = {};
        if (!identity_digest(line, size, App::v101, digest)) return false;
        const auto state = read(existing);
        if (state != Load::missing) return state == Load::present && same(existing, digest);
        Bytes bytes(line, line + size);
        const auto sum = card::digest(bytes);
        bytes.insert(bytes.end(), sum.bytes, sum.bytes + 32);
        std::string temp = original + ".XXXXXX";
        int fd = mkstemp(&temp[0]);
        if (fd < 0) return false;
        const bool saved =
            write(fd, bytes.data(), bytes.size()) == ssize_t(bytes.size()) && !fchmod(fd, 0400) && !fsync(fd);
        // link, never rename over another capture. A cut after link leaves a second name and fails closed.
        const bool created = !close(fd) && saved && !link(temp.c_str(), original.c_str());
        if (unlink(temp.c_str()) || !created) return false;
        return sync_parent() && holds(digest);
    }
    bool sync_parent() const {
        const auto separator = original.rfind('/');
        return card::sync_path(separator == std::string::npos ? "." : original.substr(0, separator ? separator : 1),
                               true);
    }
    bool invalidate() const {
        Bytes bytes;
        const auto state = read_file(compared, bytes, owner::header_bytes);
        if (state == Load::missing) return true;
        Original saved = {};
        if (state != Load::present || bytes.size() != owner::header_bytes || std::memcmp(bytes.data(), "XBLE", 4) ||
            bytes[4] != 2 || bytes[5] != 3 || read(saved) != Load::present ||
            std::memcmp(saved.bytes, bytes.data() + sizeof(Record), saved.size))
            return false;
        if (unlink(compared.c_str())) return false;
        return sync_parent();
    }
    bool receipt(const Record& r, const Original& expected) const {
        Bytes bytes;
        if (!holds(expected) || read_file(compared, bytes, sizeof(r) + owner::digest_bytes) != Load::present ||
            bytes.size() != sizeof(r) + owner::digest_bytes)
            return false;
        return !std::memcmp(r.bytes, bytes.data(), sizeof(r)) &&
               !std::memcmp(expected.bytes, bytes.data() + sizeof(r), owner::digest_bytes);
    }
};
