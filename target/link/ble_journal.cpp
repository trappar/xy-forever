// Processor B's journal transport. Exercised on both processors in the simulator only.
// Neither an ordinary unmount nor a read from a write-back cache counts as a durable publication.
#if !defined(XYF_SIM)
#error The Bluetooth journal has no qualified device durability provider.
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
Load read(Record& record, Byte* image, U32& size, Original* identity) {
    Byte stat[fc::record_bytes];
    const fc::Reply info = fc::stat(path, stat);
    if (info.outcome) return Load::failed;
    if (info.value) return info.error == fc::enoent ? Load::missing : Load::failed;
    U32 length = 0;
    for (U32 i = 0; i != 4; ++i) length |= U32(stat[0x1c + i]) << (8 * i);
    const U32 header = identity ? owner::header_bytes : sizeof(record);
    if ((stat[9] & 0xf0) != 0x80 || length < header || length > header + image_bytes) return Load::failed;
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
// Only a distinct positive answer after closing a write window counts. An older A answers 1 or 3.
bool barrier(bool ok) {
    const fc::Reply r = ok ? fc::close_ble_job() : fc::unmount();
    return ok && !r.outcome && r.value == int(flushed) && !r.error;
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

bool replace(const Record& record, const Byte* image, U32 size, const Original* identity) {
    Byte digest[owner::digest_bytes];
    if (identity && !owner::encode_digest(digest, record, *identity)) return false;
    const U32 header = identity ? owner::header_bytes : sizeof(record);
    if (size && (!image || size != image_bytes)) return false;
    char temp[file_engine::upload_bytes];
    file_engine::upload_name(temp, header + size, 0x454c4258u);
    volatile uint32_t mounted = 0;
    if (!enter(mounted)) return false;
    const int step = record.bytes[5] * 100;
    int fd;
    uint32_t written = 0;
    bool ok = fc::missing(temp, mounted) == xyf::usbp::s_not_found && !fc::open_write(temp, fd, mounted);
    if (ok) {
        ok = !fc::write_more(fd, record.bytes, sizeof(record), written, mounted) &&
             (!identity || !fc::write_more(fd, digest, sizeof(digest), written, mounted)) &&
             xyf_sim::ble_storage_step(step + 2) && (!size || !fc::write_more(fd, image, size, written, mounted));
        if (mounted != fc::mounted_stale && fc::close_write(fd, mounted)) ok = false;
    }
    // The temporary must be whole on media before publishing the name. Never unlink the old job first.
    if (!barrier(ok && written == header + size && xyf_sim::ble_storage_step(step + 3)) ||
        !xyf_sim::ble_storage_step(step + 4) || !enter(mounted))
        return false;
    uint32_t error;
    return barrier(!fc::rename(temp, path, error, mounted, true) && xyf_sim::ble_storage_step(step + 5));
}
}}
