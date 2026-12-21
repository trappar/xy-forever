// target/records/package_record.hpp: a package record read straight into its manifest (tests/test_native_json.py,
// tests/test_native_package_record.py).
#include <cstring>
#include <memory>
#include <tuple>
#include <nanobind/nanobind.h>
#include <nanobind/stl/tuple.h>
#include "target/records/package_record.hpp"

namespace nb = nanobind;

void bind_package_record(nb::module_ m) {
    // decode(json) -> (JSON status, the manifest's raw bytes); semantic refusals are in the manifest's status.
    m.def("decode", [](nb::bytes raw) {
        std::unique_ptr<xyf::package_record::Workspace> work(new xyf::package_record::Workspace);
        std::memset(work.get(), 0, sizeof *work);
        const int status = xyf::package_record::parse(raw.c_str(), static_cast<unsigned>(raw.size()), *work);
        return std::make_tuple(status,
                               nb::bytes(reinterpret_cast<const char*>(&work->manifest), sizeof work->manifest));
    });
}
