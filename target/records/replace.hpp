#ifndef XYF_REPLACE_HPP
#define XYF_REPLACE_HPP
#include <stdint.h>
#include "../../native/shared_const.hpp"
#include "../../native/text.hpp"
// How every record is replaced (docs/storage/native-json/device-records.md, Replacement): written whole under tmp/,
// read back where the caller asks, then one rename over the record. A checks the size its name gives
// (storage_server_marker.ipp rename_now), and a power cut leaves the old record or the new one.
namespace xyf { namespace records {
XYF_SHARED_CONST const char* scratch_folder = "/yaffs2/xy-forever/tmp";
XYF_SHARED_CONST char scratch_tail[] = "-b10bcace";
static const uint32_t replace_piece = 4096; // bytes per write request (file_client::piece_max)
static inline void scratch_name(char* out, uint32_t size) {
    uint32_t n = 0;
    for (; scratch_folder[n]; ++n) out[n] = scratch_folder[n];
    for (const char* c = "/put-"; *c; ++c) out[n++] = *c;
    xyf_core::text::hex32(out + n, size);
    for (uint32_t i = 0; i != sizeof(scratch_tail); ++i) out[n + 8 + i] = scratch_tail[i];
}
enum Replaced : int { replace_more = 0, replace_done = 1, failed_write = -1, failed_verify = -2, failed_rename = -3 };
struct Replace { // zeroed before the first step
    uint32_t step, at;
    int fd;
    char part[48];
};
// data (n bytes, unchanged until it ends) in path's place, one file request per call; a failure leaves path as it was.
// back: room bytes for the read-back, 0 for none.
template<class Io>
static int replace(Replace& r, Io& io, const char* path, const uint8_t* data, uint32_t n, uint8_t* back = 0,
                   uint32_t room = 0) {
    enum { create = 0, create_again, write, close_written, open_back, read_back, close_back, publish };
    const uint32_t step = r.step;
    int failed = step < open_back ? failed_write : step < publish ? failed_verify : failed_rename;
    if (step <= create_again) {
        scratch_name(r.part, n);
        r.at = 0;
        r.fd = io.open(r.part, true);
        if (r.fd >= 0) return r.step = write, replace_more;
        if (step == create && !io.lost() && io.mkdir(scratch_folder) >= 0) // the first record of all
            return r.step = create_again, replace_more;
    } else if (step == write) {
        const uint32_t want = n - r.at < replace_piece ? n - r.at : replace_piece;
        const int put = io.write(r.fd, data + r.at, want);
        if (put > 0 && uint32_t(put) <= want) {
            r.at += uint32_t(put);
            if (r.at == n) r.step = close_written;
            return replace_more;
        }
    } else if (step == close_written || step == close_back) {
        const int c = io.close(r.fd);
        r.fd = -1;
        if (!c) return r.step = step == close_written && back ? open_back : publish, replace_more;
    } else if (step == open_back) {
        r.at = 0;
        r.fd = io.open(r.part, false);
        if (r.fd >= 0) return r.step = read_back, replace_more;
    } else if (step == read_back) {
        const int got = io.read(r.fd, back, room);
        uint32_t wrong = got < 0 || uint32_t(got) > room || uint32_t(got) > n - r.at || (!got && r.at != n);
        for (uint32_t i = 0; !wrong && i != uint32_t(got); ++i) wrong = back[i] ^ data[r.at + i];
        if (!wrong) {
            r.at += uint32_t(got);
            if (!got) r.step = close_back;
            return replace_more;
        }
    } else if (io.publish_blob_link(r.part, path) >= 0) return r.step = create, replace_done;
    if (!io.lost()) { // best effort: the start's sweep removes what stays
        if (r.fd >= 0) io.close(r.fd);
        io.unlink(r.part);
    }
    r.fd = -1;
    r.step = create;
    return failed;
}
}}
#endif
