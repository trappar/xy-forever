// native/json.hpp: config.json read straight into its fields (tests/test_native_json.py).
#include <cstring>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>
#include <nanobind/nanobind.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/tuple.h>
#include "native/json.hpp"

namespace nb = nanobind;
namespace j = xyf_core::json;

namespace {
nb::object names(const json_t* list) {
    if (!list) return nb::none();
    nb::list out;
    for (const json_t* p = list->u.c.child; p; p = p->sibling)
        out.append(nb::bytes(p->u.value, std::strlen(p->u.value)));
    return out;
}
}  // namespace

void bind_json(nb::module_ m) {
    // config(source) -> (status, {base, packs, deleted, off} or None); a list is None when config_read leaves it out.
    m.def("config", [](nb::bytes source) {
        std::vector<char> text(source.size() + 1, 0);
        std::memcpy(text.data(), source.c_str(), source.size());
        std::vector<json_t> pool(j::config_count);
        const uint32_t n = static_cast<uint32_t>(source.size());
        const j::Document d = n > j::config_bytes ?
                                  j::Document{nullptr, j::size} :
                                  j::parse_in_place(text.data(), n, pool.data(), j::config_count, j::config_schema);
        j::ConfigRecord record = {};
        const j::Status status = j::config_read(d, record);
        std::optional<nb::dict> fields;
        if (status == j::ok) {
            nb::dict f;
            f["base"] = nb::bytes(record.base, std::strlen(record.base));
            f["packs"] = names(record.packs);
            f["deleted"] = names(record.deleted);
            f["off"] = names(record.off);
            fields = f;
        }
        return std::make_tuple(static_cast<int>(status), fields);
    });
}
