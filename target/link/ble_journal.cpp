// Processor B's journal transport: the progress file, and the original application's answer beside it.
// The simulator's owner model asks for a cache flush after each step (Publish::flushed). The sender's builds write,
// close and read back as the firmware importer does (Publish::closed). That is NOT proof against a power cut: the card
// may still hold the file in its cache, and the read-back may come from there.
#if !defined(XYF_SIM) && !defined(XYF_BLE_SENDER)
#error The Bluetooth journal is only for the simulator and the sender builds.
#endif
#include "link/ble_journal.hpp"
#include "../../native/ble_evidence.hpp"
#include "platform/hw.hpp"
#include "usb/usb_proto.hpp"
#include "link/file_client.hpp"
#include "link/menu_link.hpp"
#include "link/storage_server.hpp"
#include "link/file_engine.hpp"

namespace xy_forever { namespace ble_journal {
using namespace xyf_core;
using namespace xyf_core::ble;
namespace fc = file_client;
namespace {
const char path[] = "/yaffs2/xy-forever/bluetooth.job";
const char original_path[] = "/yaffs2/xy-forever/bluetooth-original.txt";
bool step(int number) {
#if defined(XYF_SIM)
    return xyf_sim::ble_storage_step(number);
#else
    (void)number;
    return true;
#endif
}
bool exact(int fd, Byte* data, U32 size) {
    while (size) {
        const U32 n = size < fc::piece_max ? size : fc::piece_max;
        const fc::Reply part = fc::read(fd, data, n);
        if (part.outcome || part.value != int(n)) return false;
        data += n;
        size -= n;
    }
    return true;
}
// A plain file's size, 0 for anything else.
U32 plain_bytes(const Byte* stat) {
    U32 length = 0;
    for (U32 i = 0; i != 4; ++i) length |= U32(stat[0x1c + i]) << (8 * i);
    return (stat[9] & 0xf0) == 0x80 ? length : 0;
}
Load read(Record& record, Byte* image, U32& size, Original* identity) {
    Byte stat[fc::record_bytes];
    const fc::Reply info = fc::stat(path, stat);
    if (info.outcome) return Load::failed;
    if (info.value) return info.error == fc::enoent ? Load::missing : Load::failed;
    const U32 length = plain_bytes(stat);
    const U32 header = identity ? owner::header_bytes : sizeof(record);
    if (length < header || length > header + image_bytes) return Load::failed;
    size = length - header;
    if (identity && size && size != image_bytes) return Load::failed;
    const fc::Reply file = fc::open(path, 0);
    if (file.outcome || file.value < 0) return Load::failed;
    const int fd = file.value;
    bool ok = exact(fd, record.bytes, sizeof(record));
    Byte digest[owner::digest_bytes];
    if (ok && identity) ok = exact(fd, digest, sizeof(digest)) && owner::decode_digest(*identity, record, digest);
    if (ok && image && size == image_bytes) ok = exact(fd, image, size);
    if (ok && (!size || (image && size == image_bytes))) {
        Byte extra;
        const fc::Reply eof = fc::read(fd, &extra, 1);
        ok = !eof.outcome && !eof.value;
    }
    const fc::Reply closed = fc::close(fd);
    return ok && !closed.outcome && !closed.value ? Load::present : Load::failed;
}
// The write window closed. Flushed: only a distinct positive answer counts, an older A answers 1 or 3. Closed: 3, as
// after any file written.
bool barrier(bool ok, Publish how) {
#if defined(XYF_SIM)
    if (ok && how == Publish::flushed) {
        const fc::Reply r = fc::close_ble_job();
        return !r.outcome && r.value == int(flushed) && !r.error;
    }
#else
    (void)how;
#endif
    const fc::Reply r = fc::unmount();
    return ok && !r.outcome && r.value == 3 && !r.error;
}
bool enter(volatile uint32_t& mounted) {
    mounted = 0;
    return menu_link::usb_command(storage_server::file_write_item) && !fc::mount_ready(mounted);
}
}
Load load(Record& record, Byte* image, U32& size, Original* identity) {
    volatile uint32_t mounted = 0;
    if (fc::serving() || fc::mount_ready(mounted)) return Load::failed;
    const Load result = read(record, image, size, identity);
    const fc::Reply closed = fc::unmount();
    return !closed.outcome && closed.value == 1 ? result : Load::failed;
}

namespace {
struct Part {
    const Byte* data;
    U32 size;
};
// A whole new file under a temporary name, then that name over the old one. Never unlink the old one first.
bool publish(const char* name, const Part (&parts)[3], Publish how, int number) {
    const U32 total = parts[0].size + parts[1].size + parts[2].size;
    char temp[file_engine::upload_bytes];
    file_engine::upload_name(temp, total, 0x454c4258u);
    volatile uint32_t mounted = 0;
    if (!enter(mounted)) return false;
    if (how == Publish::closed && fc::remove_partial(temp, mounted)) { // what a failed save left
        fc::unmount();
        return false;
    }
    int fd;
    uint32_t written = 0;
    bool ok = fc::missing(temp, mounted) == xyf::usbp::s_not_found && !fc::open_write(temp, fd, mounted);
    if (ok) {
        for (U32 i = 0; ok && i != 3; ++i)
            ok = (i != 2 || step(number + 2)) &&
                 (!parts[i].size || !fc::write_more(fd, parts[i].data, parts[i].size, written, mounted));
        if (mounted != fc::mounted_stale && fc::close_write(fd, mounted)) ok = false;
    }
    // The temporary must be whole before publishing the name.
    if (!barrier(ok && written == total && step(number + 3), how) || !step(number + 4) || !enter(mounted)) return false;
    uint32_t error;
    return barrier(!fc::rename(temp, name, error, mounted, true) && step(number + 5), how);
}
}
bool replace(const Record& record, const Byte* image, U32 size, const Original* identity, Publish how) {
    Byte digest[owner::digest_bytes];
    if (identity && !owner::encode_digest(digest, record, *identity)) return false;
    if (size && (!image || size != image_bytes)) return false;
    const Part parts[3] = {
        {record.bytes, sizeof(record)}, {digest, identity ? U32(sizeof(digest)) : 0u}, {image, size}};
    return publish(path, parts, how, record.bytes[5] * 100);
}
#if defined(XYF_BLE_SENDER) || defined(XYF_SIM)
Load original(Original& line) {
    volatile uint32_t mounted = 0;
    line.size = 0;
    if (fc::serving() || fc::mount_ready(mounted)) return Load::failed;
    Load result = Load::failed;
    const fc::Reply file = fc::open(original_path, 0);
    if (!file.outcome && file.value < 0 && file.error == fc::enoent) result = Load::missing;
    if (!file.outcome && file.value >= 0) {
        const fc::Reply got = fc::read(file.value, line.bytes, sizeof(line.bytes));
        Byte extra;
        const fc::Reply end = fc::read(file.value, &extra, 1);
        const fc::Reply closed = fc::close(file.value);
        if (!got.outcome && got.value > 0 && !end.outcome && !end.value && !closed.outcome && !closed.value) {
            line.size = Byte(got.value);
            result = Load::present;
        }
    }
    const fc::Reply closed = fc::unmount();
    return !closed.outcome && closed.value == 1 ? result : Load::failed;
}
bool keep_original(const Byte* line, U32 size) {
    Original back;
    const Part parts[3] = {{line, size}, {nullptr, 0}, {nullptr, 0}};
    if (!size || size > sizeof(back.bytes) || !publish(original_path, parts, Publish::closed, 500) ||
        original(back) != Load::present || back.size != size)
        return false;
    for (U32 i = 0; i != size; ++i)
        if (back.bytes[i] != line[i]) return false;
    return step(506);
}
void staged(bool (&have)[3]) {
    volatile uint32_t mounted = 0;
    have[0] = have[1] = have[2] = false;
    if (fc::serving() || fc::mount_ready(mounted)) return;
    for (U32 i = 1; i != 3; ++i) {
        const App app = App(i);
        Byte stat[fc::record_bytes];
        const fc::Reply info = fc::stat(release(app).file, stat);
        have[i] = !info.outcome && !info.value && plain_bytes(stat) == release(app).bytes;
    }
    fc::unmount();
}
// The progress file first: without it nothing is unfinished.
bool forget(bool answer) {
    volatile uint32_t mounted = 0;
    if (!enter(mounted)) return false;
    bool gone = true;
    const char* const names[] = {path, original_path};
    for (const char* name : names) {
        if (name == original_path && !answer) continue;
        uint32_t error;
        if (gone && fc::missing(name, mounted) != xyf::usbp::s_not_found)
            gone = !fc::change(0x25, name, error, mounted) && fc::missing(name, mounted) == xyf::usbp::s_not_found;
    }
    const fc::Reply closed = fc::unmount();
    return gone && !closed.outcome && (closed.value == 1 || closed.value == 3);
}
#endif
}}
