#ifndef XYF_MODS_STORE_HPP
#define XYF_MODS_STORE_HPP
#include <stdint.h>
#include "../native/json.hpp"
// The device's mod package store (#124, docs/storage/mods-store.md): mods/<generation>/store.json, a JSON record (schema
// xy-forever.store) whose schema_version names the store's layout. Version 1: every package file right in its package
// folder, a file with a folder in its path under native/mod_job.hpp's stored_name. #204: a development set (xyf dev's,
// one mod and its base) has "development": true; the Mods page and config.set never take it as the newest set (it
// never mixes with saved mods), mods.apply builds from it by its generation name. No store.json: an older layout
// this reader does not take.
namespace xyf { namespace mods_store {
static const uint32_t version = 1;
static const char file[] = "store.json";
// The layout version store.json names (a higher one: a newer layout), 0 when it names none; development: the set is a
// development set. text: bytes and one more writable byte; the parse writes into it.
static inline uint32_t version_of(uint8_t* text, uint32_t bytes, bool& development) {
    namespace json = xyf_core::json;
    json_t pool[json::small_count];
    const json::Document d =
        json::parse_in_place(reinterpret_cast<char*>(text), bytes, pool, json::small_count, json::store_schema);
    development = false;
    if (d.status != json::ok) return json::schema_version(d);
    json::bool_value(json::get(d.root, "development"), development);
    return version;
}
}}
#endif
