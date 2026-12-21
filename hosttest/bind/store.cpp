// target/records/store.hpp: entry ids.
#include <cstring>
#include <nanobind/nanobind.h>
#include "hosttest/bind/glue.hpp"
#include "target/records/store.hpp"

namespace nb = nanobind;
using namespace xyf::store;

void bind_store(nb::module_ m) {
    m.def("valid_id", [](xyf_glue::CStr id) { return valid_id(id); });
}
