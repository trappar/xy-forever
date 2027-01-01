#ifndef XYF_TFW_IMPORT_SOURCE_HPP
#define XYF_TFW_IMPORT_SOURCE_HPP

#include "link/file_client.hpp"
#include "link/file_engine.hpp"
#include "../../native/tfw.hpp"
#include "content/tfw_parts.hpp"

namespace xy_forever { namespace tfw_import {
enum class SourcePhase { idle, ready, open, failed, cancelled };
// Caller holds B's exclusive storage job from begin() until close().
// That excludes MTP, package sessions and all inbox mutations through all member reads. One
// caller owns B's left-request slot. If a B handle cannot be closed, the caller must finish
// the existing file-session teardown before releasing ownership.
class Source {
public:
    Source();
    uint32_t begin(const char* inbox_path);
    // Opens the file read-only, checks its length, and opens the archive with the device's key
    // (tfw_device_check::open: no signature). Work must outlive all member reads.
    // parts: a package sent in parts (tfw_parts.hpp) is taken too; a byte that was not sent fails the read.
    uint32_t open(xyf_core::Work* work = nullptr, bool parts = false);
    // The same from RAM (tfw.plan's staging), which must stay as it is until close().
    uint32_t open_staged(const xyf_core::Byte* data, uint32_t bytes, xyf_core::Work* work);
    uint32_t close(bool reopen = false);
    // The header's ciphertext SHA-256, as declared (unchecked): the pack's record names it.
    const xyf_core::hash::Digest& identity() const { return digest_; }
    // The decrypted reader is borrowed and is valid only until close().
    xyf_core::input::Reader reader();
    const xyf_core::package::Version& version() const { return archive_.header().version; }
    const char* path() const { return path_; }
    // The whole package's bytes, and where its (encrypted) ZIP begins: after the header and the name block.
    uint32_t package_bytes() const { return parts_.count ? parts_.package : size_; }
    uint32_t zip_offset() const { return archive_.header().ciphertext_offset + 256; }
    // Whether the byte at offset of the whole package was sent.
    bool sent(uint32_t offset) const {
        xyf_core::U32 last = 0;
        return !parts_.count || xyf::tfw_parts::find(parts_, offset, last);
    }
#if defined(XYF_SIM) || defined(XYF_BLE_REHEARSAL)
    // tfw.plan sends one contiguous range per requested member, from its local header to the next.
    bool sent_member(uint32_t offset, uint32_t bytes) const {
        if (!parts_.count) return true;
        xyf_core::U32 last = 0;
        const auto* part = xyf::tfw_parts::find(parts_, offset, last);
        return part && bytes <= part->bytes - (offset - part->at);
    }
#endif
    // the owner's request that was left out (file_client::write_start's kind), collected here so the source
    // could leave its own read out; the owner takes its answer here instead of from left_poll.
    bool owner_kept() const { return owner_kept_; }
    file_client::Reply take_owner() {
        owner_kept_ = false;
        return owner_;
    }
    // the source's read-ahead collected, so the owner can leave its own request out; false: it failed (the
    // next read of the source fails).
    bool settle() { return finish_ahead(); }
    // Try a sequential read deferred while the owner's write was in flight.
    void prefetch();
    uint32_t size() const { return size_; }
    uint32_t error() const { return error_; }
    SourcePhase phase() const { return phase_; }

private:
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;
    uint32_t file_size(uint32_t& bytes) const;
    uint32_t open_archive(xyf_core::Work* work, bool parts);
    bool read_file(uint32_t offset, xyf_core::Byte* out, uint32_t count);
    static bool file_at(void* context, xyf_core::U32 offset, xyf_core::Byte* out, xyf_core::U32 count);
    bool load(uint32_t offset);
    bool ask(uint32_t at, uint32_t bytes);
    bool finish_ahead();
    static bool read_at(void* context, xyf_core::U32 offset, xyf_core::Byte* out, xyf_core::U32 count);
    char path_[file_engine::max_path];
    uint32_t size_, error_, position_, cached_at_, cached_bytes_;
    // read-ahead: file_client's stream buffer in two halves. cached_ is the half being read (half_); while it
    // is, the next bytes (ahead_at_, ahead_bytes_) are asked into the other one (read_start, left out: ahead_).
    // tail_: the 16 bytes before cached_at_ (the half before), which the AES chaining reads again.
    uint32_t half_, ahead_at_, ahead_bytes_, tail_at_;
    const xyf_core::Byte* cached_;
    SourcePhase phase_;
    bool ahead_, ahead_ready_, owner_kept_, deferred_ = false;
    int fd_;
    file_client::Reply owner_;
    xyf_core::hash::Digest digest_;
    xyf_core::tfw::Archive archive_;
    xyf_core::Byte tail_[16];
    const xyf_core::Byte* staged_; // open_staged's; else the file's
    xyf_core::U32 part_;           // the part last read
    xyf::tfw_parts::Parts parts_;
};
}}
#endif
