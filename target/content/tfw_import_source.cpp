#include "content/tfw_import_source.hpp"
#if defined(__bfin__) || defined(XYF_SIM)
#include "platform/boot_services.hpp"
#include "content/tfw_device_check.hpp"
#include "usb/usb_proto.hpp"
#include "platform/clock.hpp"
#include "platform/copy.hpp"

namespace xy_forever { namespace tfw_import {
namespace {
namespace P = xyf::usbp;
uint32_t read_status(const file_client::Reply& r) {
    if (r.outcome) return file_client::status(r.outcome);
    return r.value < 0 ? uint32_t(P::s_storage) : uint32_t(P::s_ok);
}
bool inbox_path(const char* path) {
    if (!services::loader_path(path) || file_engine::decide_engine(file_engine::op_read, path) != file_engine::allow)
        return false;
    static const char inbox[] = "/yaffs2/xy-forever/inbox/";
    for (uint32_t i = 0; i != sizeof(inbox) - 1; ++i)
        if (path[i] != inbox[i]) return false;
    return path[sizeof(inbox) - 1];
}
}

Source::Source()
    : path_{}, size_(0), error_(0), position_(0), cached_at_(0), cached_bytes_(0), half_(0), ahead_at_(0),
      ahead_bytes_(0), tail_at_(0), reads_(0), waited_(0), cached_(nullptr), phase_(SourcePhase::idle), ahead_(false),
      ahead_ready_(false), owner_kept_(false), fd_(-1), owner_{}, digest_{}, tail_{}, staged_(nullptr), part_(0) {
    parts_.count = 0;
}

uint32_t Source::file_size(uint32_t& bytes) const {
    uint8_t record[file_client::record_bytes];
    const auto r = file_client::stat(path_, record);
    if (r.outcome) return file_client::status(r.outcome);
    if (r.value) return r.error == file_client::enoent ? P::s_not_found : P::s_storage;
    if ((P::get32(record + 8) & 0xf000u) != 0x8000u) return P::s_bad_request;
    bytes = P::get32(record + 0x1c);
    return P::s_ok;
}

uint32_t Source::begin(const char* path) {
    if (fd_ >= 0) return P::s_busy;
    if (!inbox_path(path)) return P::s_bad_request;
    for (uint32_t i = 0; i != sizeof(path_); ++i)
        if (!(path_[i] = path[i])) break;
    error_ = file_size(size_);
    if (!error_ && size_ < xyf_core::tfw::prefix_bytes) error_ = P::s_bad_request;
    if (!error_ && size_ > xyf_core::tfw::max_package_bytes) error_ = P::s_too_large;
    phase_ = error_ ? SourcePhase::failed : SourcePhase::ready;
    return error_;
}

uint32_t Source::open(xyf_core::Work* work, bool parts) {
    if (phase_ != SourcePhase::ready) return P::s_state;
    uint32_t observed = 0;
    uint32_t code = xyf_core::checkpoint(work) ? file_size(observed) : uint32_t(P::s_cancelled);
    if (!code && size_ != observed) code = P::s_bad_request;
    if (!code && xyf_core::checkpoint(work)) {
        const auto r = file_client::open(path_, 0);
        code = read_status(r);
        if (!code) fd_ = r.value;
    }
    if (!code && xyf_core::checkpoint(work)) {
        const auto r = file_client::seek(fd_, int(size_ - 1));
        code = read_status(r);
        if (!code && uint32_t(r.value) != size_ - 1) code = P::s_storage;
    }
    if (!code && xyf_core::checkpoint(work)) {
        uint8_t last[2];
        const auto r = file_client::read(fd_, last, 2);
        code = read_status(r);
        if (!code && r.value != 1) code = P::s_bad_request;
    }
    if (!code && xyf_core::checkpoint(work)) {
        cached_at_ = position_ = tail_at_ = size_;
        cached_bytes_ = ahead_bytes_ = 0;
        ahead_ready_ = false;
        code = open_archive(work, parts);
    }
    if (xyf_core::cancelled(work)) code = P::s_cancelled;
    if (code) {
        const uint32_t closed = close();
        error_ = closed ? closed : code;
        phase_ = error_ == P::s_cancelled ? SourcePhase::cancelled : SourcePhase::failed;
        return error_;
    }
    phase_ = SourcePhase::open;
    return P::s_ok;
}

uint32_t Source::open_archive(xyf_core::Work* work, bool parts) {
    part_ = parts_.count = 0;
    if (parts) xyf::tfw_parts::load({this, size_, file_at}, parts_);
    const xyf_core::input::Reader source = {this, parts_.count ? parts_.package : size_, read_at};
    xyf_core::Byte header[xyf_core::tfw::header_bytes];
    const auto status = tfw_device_check::open(path_, {source, archive_, header, work});
    if (status != xyf_core::tfw::Status::ok) return error_ ? error_ : uint32_t(P::s_image);
    for (uint32_t i = 0; i != 32; ++i) digest_.bytes[i] = archive_.header().ciphertext_hash.bytes[i];
    return P::s_ok;
}

uint32_t Source::open_staged(const xyf_core::Byte* data, uint32_t bytes, xyf_core::Work* work) {
    if (phase_ != SourcePhase::idle || fd_ >= 0) return P::s_state;
    staged_ = data;
    size_ = bytes;
    const uint32_t code = open_archive(work, true);
    if (code) close();
    else phase_ = SourcePhase::open;
    return code;
}

uint32_t Source::close(bool reopen) {
    reopen = reopen && phase_ == SourcePhase::open;
    deferred_ = false;
    archive_.close();
    staged_ = nullptr;
    finish_ahead();                                                     // the read-ahead's answer first, if out
    ahead_ready_ = false;
    if (fd_ >= 0) {
        const auto r = file_client::close(fd_);
        const uint32_t code = read_status(r);
        if (code || r.value) {
            phase_ = SourcePhase::failed;
            error_ = code ? code : uint32_t(P::s_storage);
            return error_;
        }
        fd_ = -1;
    }
    phase_ = reopen ? SourcePhase::ready : SourcePhase::idle;
    return P::s_ok;
}

// one request reads a half (stream_piece, two of A's 0x1000-byte bodies) into the stream buffer, left out, so A
// reads the next bytes while B decrypts, inflates and hashes these. Sequential reads ask for the next half as soon
// as they start on one (also the first half after a jump); a jump (the archive's directory, a header) is read on its
// own, as before.
const uint32_t half_bytes = file_client::stream_piece;
static_assert(2 * half_bytes <= file_client::stream_capacity && half_bytes % 512 == 0, "two halves");

bool Source::finish_ahead() {
    if (!ahead_) return true;
    ahead_ = false;
    const auto r = file_client::left_poll(true);
    const uint32_t code = read_status(r);
    if (code || uint32_t(r.value) != ahead_bytes_) {
        if (!error_) error_ = code ? code : uint32_t(P::s_bad_request);
        return false;
    }
    ahead_ready_ = true;
    return true;
}

bool Source::ask(uint32_t at, uint32_t bytes) {
    if (file_client::left_out()) {                                      // the owner's write: kept for it
        owner_ = file_client::left_poll(true);
        owner_kept_ = true;
    }
    if (position_ != at) {
        const auto seek = file_client::seek(fd_, int(at));
        error_ = read_status(seek);
        if (!error_ && uint32_t(seek.value) != at) error_ = P::s_storage;
        if (error_) return false;
        position_ = at;
    }
    ++reads_;
    const auto r = file_client::read_start(fd_, (half_ ^ 1u) * half_bytes, bytes);
    error_ = r.outcome ? file_client::status(r.outcome) : 0;
    if (error_) return false;
    position_ = at + bytes;
    ahead_ = true;
    ahead_ready_ = false;
    ahead_at_ = at;
    ahead_bytes_ = bytes;
    return true;
}

bool Source::load(uint32_t offset) {
    const uint64_t start = xyf::clock::cycles();
    const bool ok = load_from(offset);
    waited_ += xyf::clock::cycles() - start;
    return ok;
}

bool Source::load_from(uint32_t offset) {
    deferred_ = false; // the next bytes are needed now, or this read jumps elsewhere
    const bool next = ahead_bytes_ && offset >= ahead_at_ && offset - ahead_at_ < ahead_bytes_;
    // Onward: this half follows the cached one, read ahead or (after a jump, when nothing was) read now.
    const bool onward = next || (cached_bytes_ && offset - (cached_at_ + cached_bytes_) < half_bytes);
    if (!next) {                                                        // a jump: the half it is in, read now
        if (!finish_ahead()) return false;
        const uint32_t at = offset & ~511u;
        if (!ask(at, size_ - at < half_bytes ? size_ - at : half_bytes)) return false;
    }
    if (!finish_ahead()) return false;
    if (cached_bytes_ && cached_at_ + cached_bytes_ == ahead_at_ && cached_bytes_ >= 16) {
        for (uint32_t i = 0; i != 16; ++i) tail_[i] = cached_[cached_bytes_ - 16 + i];
        tail_at_ = ahead_at_ - 16;
    } else tail_at_ = size_;
    half_ ^= 1u;
    cached_at_ = ahead_at_;
    cached_bytes_ = ahead_bytes_;
    cached_ = file_client::stream(half_ * half_bytes, cached_bytes_);   // its cache lines invalidated
    ahead_bytes_ = 0;
    ahead_ready_ = false;
    deferred_ = onward && cached_at_ + cached_bytes_ < size_;
    prefetch();
    return true;
}

// Do not wait for the previous write just to request bytes we do not yet need. The decoder
// checks again as it consumes the current half. A failed read-ahead is asked again on demand.
void Source::prefetch() {
    if (!deferred_ || !file_client::left_ready()) return;
    deferred_ = false;
    const uint32_t end = cached_at_ + cached_bytes_;
    ask(end, size_ - end < half_bytes ? size_ - end : half_bytes);
    error_ = 0;
}

bool Source::read_at(void* context, xyf_core::U32 offset, xyf_core::Byte* out, xyf_core::U32 count) {
    auto& source = *static_cast<Source*>(context);
    if (!source.parts_.count) return source.read_file(offset, out, count);
    while (count) {
        const xyf::tfw_parts::Part* const part = xyf::tfw_parts::find(source.parts_, offset, source.part_);
        if (!part) return false; // not sent
        const uint32_t skip = offset - part->at, left = part->bytes - skip, n = count < left ? count : left;
        if (!source.read_file(part->from + skip, out, n)) return false;
        offset += n;
        out += n;
        count -= n;
    }
    return true;
}

bool Source::file_at(void* context, xyf_core::U32 offset, xyf_core::Byte* out, xyf_core::U32 count) {
    return static_cast<Source*>(context)->read_file(offset, out, count);
}

bool Source::read_file(uint32_t offset, xyf_core::Byte* out, uint32_t count) {
    if (offset > size_ || count > size_ - offset) return false;
    if (staged_) {
        for (uint32_t i = 0; i != count; ++i) out[i] = staged_[offset + i];
        return true;
    }
    if (fd_ < 0 || error_) return false;
    if (offset >= tail_at_ && count <= 16 && offset - tail_at_ <= 16 - count) {
        for (uint32_t i = 0; i != count; ++i) out[i] = tail_[offset - tail_at_ + i];
        return true;
    }
    while (count) {
        if ((offset < cached_at_ || offset - cached_at_ >= cached_bytes_) && !load(offset)) return false;
        const uint32_t skip = offset - cached_at_, available = cached_bytes_ - skip;
        const uint32_t n = count < available ? count : available;
        xyf::bytes::copy(out, cached_ + skip, n);
        out += n;
        offset += n;
        count -= n;
    }
    return true;
}

xyf_core::input::Reader Source::reader() { return archive_.reader(); }
}}
#endif
