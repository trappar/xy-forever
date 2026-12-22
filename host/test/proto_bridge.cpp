// The device encoder (target/usb/usb_proto.cpp with the generated header) for tests/test_protocol_spec.py (ctypes;
// host/CMakeLists.txt builds it).
#include "usb/usb_proto.hpp"
extern "C" unsigned proto_encode(unsigned t, unsigned s, const uint8_t* p, unsigned n, uint8_t* out, unsigned cap) {
    return xyf::usbp::encode(uint8_t(t), uint8_t(s), p, n, out, cap);
}
// The masks and then the masked bytes, in out: the bytes used. in_place: data is copied there first, as the menu does.
extern "C" unsigned proto_mask(const uint8_t* data, unsigned n, uint8_t* out, int in_place) {
    const unsigned masks = xyf::usbp::mask_bytes(n);
    if (in_place)
        for (unsigned i = 0; i != n; ++i) out[masks + i] = data[i];
    xyf::usbp::mask(in_place ? out + masks : data, n, out, out + masks);
    return masks + n;
}
