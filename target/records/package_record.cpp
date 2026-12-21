#include "records/package_record.hpp"
namespace xyf { namespace package_record {
namespace {
xyf_core::json::Status extract(const xyf_core::json::Document& doc, Workspace& work) {
    using namespace xyf_core::json;
    manifest::begin(work.manifest);
    if (doc.status != ok) return doc.status;
    uint32_t fields = 0, budget = 0;
    for (const json_t* p = doc.root->u.c.child; p; p = p->sibling) {
        if (same(p->name, "schema") || same(p->name, "schema_version")) continue;
        if (++fields > field_count) return capacity;
        uint32_t value_length = 0, name_length = 0;
        const Status status = package_field_size(p, value_length);
        if (status != ok) return status;
        while (p->name[name_length]) ++name_length;
        budget += name_length + 2 + value_length;   // the field budget: name=value, LF
        if (budget > manifest::max_text) return capacity;
    }
    if (!get(doc.root, "type")) return value;
    // Validate every field before assigning any: a JSON refusal leaves the manifest empty.
    uint16_t key_line[manifest::key_count] = {};
    fields = 0;
    for (const json_t* p = doc.root->u.c.child; p; p = p->sibling) {
        if (same(p->name, "schema") || same(p->name, "schema_version")) continue;
        ++fields;
        uint32_t name_length = 0, value_length = 0;
        while (p->name[name_length]) ++name_length;
        const manifest::Key key = manifest::find_key(p->name, name_length);
        if (key == manifest::key_unknown) continue;
        // Known semantic fields are text or unsigned integer scalars; edge spaces are trimmed. line: the field's
        // position (schema fields not counted).
        const char* text = p->u.value;
        while (text[value_length]) ++value_length;
        while (value_length && *text == ' ') {
            ++text;
            --value_length;
        }
        while (value_length && text[value_length - 1] == ' ') --value_length;
        if (manifest::field(work.manifest, key, text, value_length, fields) != manifest::ok) return ok;
        key_line[key] = uint16_t(fields);
    }
    manifest::finish(work.manifest, key_line, fields);
    return ok;
}
}
xyf_core::json::Status parse(const char* raw, uint32_t bytes, Workspace& work) {
    return extract(xyf_core::json::parse(raw, bytes, work.json, xyf_core::json::package_schema), work);
}
bool info(const char* raw, uint32_t bytes, Workspace& work, store::Info& out) {
    const xyf_core::json::Status status = parse(raw, bytes, work);
    manifest::legacy_info(work.manifest, out);
    return status == xyf_core::json::ok && work.manifest.status == manifest::ok &&
           work.manifest.type == manifest::type_firmware;
}
}}
