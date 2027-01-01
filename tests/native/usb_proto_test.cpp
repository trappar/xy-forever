// usb/usb_proto.hpp: what the device receives straight into its frame buffer stays inside it.
#include <vector>
#include "doctest.h"
#include "usb/usb_proto.hpp"

namespace usbp = xyf::usbp;

TEST_CASE("only the final X of a run of noise can begin the next frame") {
    uint8_t buffer[usbp::max_frame], frame[usbp::header_bytes + usbp::trailer_bytes];
    usbp::Parser p;
    usbp::reset(p, buffer);
    REQUIRE(usbp::encode(42, 1, nullptr, 0, frame, sizeof frame) == sizeof frame);
    for (uint32_t i = 0; i != usbp::header_bytes; ++i) buffer[i] = 'X';
    CHECK_FALSE(usbp::filled(p, usbp::header_bytes));
    REQUIRE(p.have == 1);
    CHECK(p.dropped == usbp::header_bytes - 1);
    for (uint32_t i = 1; i != usbp::header_bytes; ++i) buffer[i] = frame[i];
    CHECK_FALSE(usbp::filled(p, usbp::header_bytes - 1));
    for (uint32_t i = usbp::header_bytes; i != sizeof frame; ++i) buffer[i] = frame[i];
    REQUIRE(usbp::filled(p, usbp::trailer_bytes));
    CHECK(usbp::frame_seq(p) == 1);
    CHECK(p.dropped == usbp::header_bytes - 1);
    CHECK(p.bad_crc == 0);
}

TEST_CASE("a text field ends at the first NUL within the payload") {
    const uint8_t bytes[] = {'a', 'b', 0, 0, 'c', 0, 'd'};
    CHECK(usbp::field_end(bytes, 0) == 0);
    CHECK(usbp::field_end(bytes, 1) == 1);
    CHECK(usbp::field_end(bytes, sizeof(bytes)) == 2);
    CHECK(usbp::field_end(bytes, sizeof(bytes), 3) == 3);
    CHECK(usbp::field_end(bytes, sizeof(bytes), 4) == 5);
    CHECK(usbp::field_end(bytes, sizeof(bytes), 6) == sizeof(bytes));
    CHECK(usbp::field_end(bytes, sizeof(bytes), 8) == 8);
}

TEST_CASE("a header with a length above the largest payload never asks for bytes past the frame buffer") {
    // The bad header first in the buffer: received there, or left there by next(), which does not look at what is
    // behind the frame it removes (a damaged frame's bytes are already in the buffer: here a valid frame, then the
    // bad header). A valid frame comes last and is still found.
    const uint8_t body[] = {1, 2, 3};
    uint8_t valid[64];
    const uint32_t n = usbp::encode(1, 5, body, 3, valid, sizeof valid);
    for (uint32_t length : {usbp::max_payload + 1u, 0x00010000u, 0x7fffffffu})
        for (uint32_t damaged = 0; damaged != 2; ++damaged)
            for (uint32_t chunk : {1u, 7u, 512u}) {
                std::vector<uint8_t> sent;
                if (damaged) {
                    sent = {'X', 'F', 0x05, 8, uint8_t(n + 8), 0, 0, 0};
                    sent.insert(sent.end(), valid, valid + n);
                }
                sent.insert(sent.end(), {'X', 'F', 0x05, 9});
                for (uint32_t i = 0; i != 4; ++i) sent.push_back(uint8_t(length >> 8 * i));
                sent.insert(sent.end(), 64, 0x55); // (the damaged frame's CRC-32 too)
                sent.insert(sent.end(), valid, valid + n);

                std::vector<uint8_t> buffer(usbp::max_frame);
                usbp::Parser parser;
                usbp::reset(parser, buffer.data());
                uint32_t frames = 0, at = 0;
                while (at != sent.size()) { // as home_receive_chunk
                    uint32_t left = uint32_t(sent.size()) - at < chunk ? uint32_t(sent.size()) - at : chunk;
                    for (;;) {
                        const uint32_t room = usbp::room(parser), most = room < left ? room : left;
                        REQUIRE(room <= usbp::max_frame - parser.have);
                        if (room && !most) break;
                        for (uint32_t i = 0; i != most; ++i) buffer[parser.have + i] = sent[at + i];
                        at += most;
                        left -= most;
                        if (!usbp::filled(parser, most)) {
                            REQUIRE(usbp::room(parser)); // else this never ends
                            continue;
                        }
                        CHECK(usbp::frame_seq(parser) == 5);
                        CHECK(usbp::frame_length(parser) == 3);
                        ++frames;
                        usbp::next(parser);
                    }
                }
                CHECK(frames == damaged + 1);
                CHECK(parser.bad_crc == damaged);
            }
}
