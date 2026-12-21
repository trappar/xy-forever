// target/boot/stage2.hpp: stage 2 image checks, its constants and path.
#include <cstdint>
#include <nanobind/nanobind.h>
#include "target/boot/stage2.hpp"

namespace nb = nanobind;
using namespace xyf;

namespace {
const uint8_t* bytes_of(const nb::bytes& data) { return static_cast<const uint8_t*>(data.data()); }
}  // namespace

void bind_stage2(nb::module_ m) {
    m.def("validate", [](nb::bytes data, unsigned stage1) {
        stage2::Header h;
        return unsigned(stage2::validate(bytes_of(data), unsigned(data.size()), stage1, h));
    });
    m.def("accept", [](nb::bytes data, unsigned stage1) {
        stage2::Header h;
        return unsigned(stage2::accept(bytes_of(data), unsigned(data.size()), stage1, h));
    });
    m.def("constant", [](unsigned which) {
        using namespace stage2;
        const unsigned values[] = {window_begin, window_end, max_image, header_bytes, abi};
        return which < sizeof(values) / sizeof(values[0]) ? values[which] : 0xdeadbeefu;
    });
    m.def("path", [] { return nb::bytes(stage2::path); });
}
