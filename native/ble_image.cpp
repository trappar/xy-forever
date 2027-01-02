#include "ble_update.hpp"

namespace xyf_core { namespace ble {
namespace {
// 1.0.1: the same in the official OP-XY 1.1.33 and 1.2.1 packages. 1.0.2: in 1.2.5 and 1.2.6.
const Release releases[] = {
    {App::none, 0, nullptr, nullptr, nullptr, 0, {}},
    {App::v101,
     1,
     "1.0.1",
     "OP-XY 1.2.1",
     "/yaffs2/xy-forever/bluetooth-101.bin",
     244280,
     {{0x74, 0x54, 0x9a, 0xe9, 0x76, 0xb6, 0xc4, 0xc3, 0x34, 0x75, 0x5a, 0xdd, 0xb9, 0x3d, 0x1f, 0x73,
       0x61, 0x69, 0x16, 0xea, 0xbc, 0x5c, 0x0a, 0xb1, 0xe3, 0x7a, 0xd9, 0xbf, 0x71, 0xd3, 0x96, 0x26}}},
    {App::v102,
     2,
     "1.0.2",
     "OP-XY 1.2.6",
     "/yaffs2/xy-forever/bluetooth-102.bin",
     244816,
     {{0x5a, 0x71, 0x3c, 0x93, 0xa5, 0xe5, 0xcc, 0xd1, 0xaf, 0x4c, 0xeb, 0x5e, 0x21, 0xd8, 0xcf, 0xd2,
       0xa1, 0xf3, 0x7c, 0xf6, 0xd9, 0xb1, 0x97, 0xda, 0x96, 0xf7, 0x0f, 0x62, 0x23, 0x40, 0x52, 0xfe}}},
};
}
const Release& release(App app) { return releases[app == App::v101 ? 1 : app == App::v102 ? 2 : 0]; }
bool image_size(U32 bytes) { return bytes == releases[1].bytes || bytes == releases[2].bytes; }
bool approved(const Byte* image, const Release& want) {
    hash::Sha256 sha;
    hash::Digest got;
    return image && want.bytes && want.bytes <= image_room && sha.update(image, want.bytes) && sha.finish(got) &&
           hash::equal(got, want.pin);
}
}}
