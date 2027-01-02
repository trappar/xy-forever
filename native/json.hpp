#ifndef XYF_NATIVE_JSON_HPP
#define XYF_NATIVE_JSON_HPP
#include <stdint.h>
#include "pack_names.hpp"
#include "shared_const.hpp"
#define XYF_TINY_JSON_FREESTANDING
#include "../third_party/tiny-json/tiny-json.h"
#undef XYF_TINY_JSON_FREESTANDING
// Native JSON records. Parsing uses caller storage and never changes the source bytes:
// callers can keep hashing/checking the exact stored document (including job identities).
namespace xyf_core { namespace json {
static const uint32_t document_bytes = 8448, property_count = 128, field_count = 32, list_count = 96, max_depth = 4,
                      key_bytes = 31, value_bytes = 127;
// config.json names every pack turned on, marked for deletion or turned off: its own bounds (its text and its pool).
static const uint32_t config_bytes = 0x9800, config_count = 640;
XYF_SHARED_CONST const char* package_schema = "xy-forever.package";
XYF_SHARED_CONST const char* config_schema = "xy-forever.config";
// The device's own small records (docs/storage/native-json/schemas.md "Device records"): one schema each, version 1.
XYF_SHARED_CONST const char* settings_schema = "xy-forever.settings";
XYF_SHARED_CONST const char* state_schema = "xy-forever.state";
XYF_SHARED_CONST const char* job_schema = "xy-forever.job";
XYF_SHARED_CONST const char* store_schema = "xy-forever.store";
XYF_SHARED_CONST const char* pack_schema = "xy-forever.pack";
XYF_SHARED_CONST const char* inbox_packs_schema = "xy-forever.inbox-packs"; // what the inbox's .tfw files hold
XYF_SHARED_CONST const char* workspace_state_schema = "xy-forever.workspace-state"; // per-firmware workspace swapping
// A small record's property pool (root and every value): parse_in_place with a caller array of this many.
static const uint32_t small_count = 24;
enum Status { ok = 0, size, syntax, depth, duplicate, schema, version, type, value, capacity, unicode };
struct Workspace {
    char text[document_bytes + 1];
    json_t properties[property_count];
};
#ifdef __bfin__
static_assert(sizeof(Workspace) == 11012, "native JSON workspace measurement changed");
#endif
struct Document {
    const json_t* root;
    Status status;
};
Document parse(const char* source, uint32_t bytes, Workspace& work, const char* expected_schema);
// The same bounds and checks on text the caller owns: parsing writes into it, and text[bytes] must be writable (it
// becomes the NUL), however long it is. For the device records, whose raw bytes nobody hashes afterwards; pool: count
// properties. A list holds at most list_count values, or what a pool larger than property_count has room for.
Document parse_in_place(char* text, uint32_t bytes, json_t* pool, uint32_t count, const char* expected_schema);
// A text field's value (printable ASCII, at most maximum bytes), or 0 when absent or another type.
const char* text_field(const json_t* object, const char* name, uint32_t maximum = value_bytes);
// A record's schema_version when the parse refused it as unsupported (status version): 0 when it is not a number.
uint32_t schema_version(const Document& doc);
// A small record's writer: begin() writes the schema identity, each field appends, end() closes the object and a LF.
// Text values are written as given, with " and \ escaped (device values are printable ASCII).
struct Writer {
    char* data;
    uint32_t bytes, capacity;
    bool fits;
    void begin(char* out, uint32_t room, const char* schema);
    void byte(char c);
    void raw(const char* s);
    void text(const char* name, const char* value);
    void number(const char* name, uint32_t value);
    void boolean(const char* name, bool value);
    uint32_t end(); // the record's bytes, 0 when it did not fit
};
const json_t* get(const json_t* object, const char* name);
bool same(const char* a, const char* b);
bool unsigned_value(const json_t* property, uint32_t& result);
bool bool_value(const json_t* property, bool& result);
bool text_value(const json_t* property, uint32_t maximum = value_bytes);
// Validate a package record's field (its name, type and value bounds); bytes: its value's length as the record's
// field budget counts it (package_record: every field's name=value line, LF, within manifest::max_text).
Status package_field_size(const json_t* field, uint32_t& bytes);
// config.json's fields the firmware reads, straight from the parsed record (pointers into it, valid while its
// workspace is). packs: desired.packs, 0 when absent (none ever saved: the enabled packs stay on); deleted (the
// delete marks) and off (the packs without our records turned off): 0 when absent or empty. A name may be in a list twice.
struct ConfigRecord {
    const char* base;
    const json_t* packs;
    const json_t* deleted;
    const json_t* off;
    const json_t* mod_switches; // the mods to turn on or off (Config's, in pieces)
};
// The record's fields budget: every field as a name=value line, LF, plus format=1, at most this many bytes. The pack
// lists and mod_switches are not in it.
static const uint32_t config_budget = 2048;
// Every field checked as the schema says (docs/storage/native-json/schemas.md), then the budget; out set only on ok.
Status config_read(const Document& doc, ConfigRecord& out);
struct ConfigBuild {
    char base[32], generation[32];
    uint32_t set, count;
    bool expanded;
    const char* slot;
    const char* sha256;
};
struct Config {
    const char* base;
    const char* profile;
    const char* generation;
    bool expanded, unverified, safe;
    const char* mods; // comma-separated folder names
    const ConfigBuild* built; // null before the first build
    const names::List* names; // the pack lists; 0: none
    // Open-XY's mods to turn on or off at the next boot, "+halo,-dust" (content/open_xy_mods.hpp switches): an array of
    // pieces of it, each a value's bytes at most. 0 or "": none.
    const char* mod_switches;
};
Status config_document(const Config& config, char* out, uint32_t capacity, uint32_t& bytes);
const char* message(Status status);
}}
#endif
