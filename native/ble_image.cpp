#include "ble_update.hpp"

// Image validation is also used by the staging rehearsal, which cannot link a wire transport.
namespace xyf_core { namespace ble {
const char candidate[] = "/yaffs2/xy-forever/bluetooth-102.bin";
// SHA-256 of the Bluetooth application in the official OP-XY 1.2.5 and 1.2.6 packages.
const hash::Digest official_102 = {{0x5a, 0x71, 0x3c, 0x93, 0xa5, 0xe5, 0xcc, 0xd1, 0xaf, 0x4c, 0xeb,
                                    0x5e, 0x21, 0xd8, 0xcf, 0xd2, 0xa1, 0xf3, 0x7c, 0xf6, 0xd9, 0xb1,
                                    0x97, 0xda, 0x96, 0xf7, 0x0f, 0x62, 0x23, 0x40, 0x52, 0xfe}};
bool approved(const Byte* image, const hash::Digest& pin) {
    hash::Sha256 sha;
    hash::Digest got;
    return image && sha.update(image, image_bytes) && sha.finish(got) && hash::equal(got, pin);
}
}}
