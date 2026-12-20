#ifndef XYF_NATIVE_JSON_HPP
#define XYF_NATIVE_JSON_HPP
#include <stdint.h>
#define XYF_TINY_JSON_FREESTANDING
#include "../third_party/tiny-json/tiny-json.h"
#undef XYF_TINY_JSON_FREESTANDING
// Native JSON records. Parsing uses caller storage and never changes the source bytes:
// callers can keep hashing/checking the exact stored document (including job identities).
namespace xyf_core { namespace json {
static const uint32_t document_bytes = 8448, property_count = 128, field_count = 32, list_count = 96, max_depth = 4,
                      key_bytes = 31, value_bytes = 127;
static const char package_schema[] = "xy-forever.package";
static const char config_schema[] = "xy-forever.config";
// The device's own small records (docs/storage/native-json/schemas.md "Device records"): one schema each, version 1.
static const char settings_schema[] = "xy-forever.settings";
static const char state_schema[] = "xy-forever.state";
static const char job_schema[] = "xy-forever.job";
static const char store_schema[] = "xy-forever.store";
static const char pack_schema[] = "xy-forever.pack";
static const char inbox_packs_schema[] = "xy-forever.inbox-packs"; // #425: what the inbox's .tfw files hold
static const char workspace_state_schema[] = "xy-forever.workspace-state"; // #508: per-firmware workspace swapping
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
// becomes the NUL). For the small device records, whose raw bytes nobody hashes afterwards; pool: count properties.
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
    void raw(const char* s);
    void text(const char* name, const char* value);
    void number(const char* name, uint32_t value);
    void boolean(const char* name, bool value);
    uint32_t end();            // the record's bytes, 0 when it did not fit
};
const json_t* get(const json_t* object, const char* name);
bool same(const char* a, const char* b);
bool unsigned_value(const json_t* property, uint32_t& result);
bool bool_value(const json_t* property, bool& result);
bool text_value(const json_t* property, uint32_t maximum = value_bytes);
// The bounded text view consumed by existing native semantic readers. This is an
// in-memory adapter, never a second saved record. Lists and nulls are rendered only
// for the explicitly named schema fields; arbitrary JSON objects are not flattened.
// Validate a package payload field and measure its legacy-view value without
// rendering it. Direct semantic readers retain the same field/type/value bounds.
Status package_field_size(const json_t* field, uint32_t& bytes);
Status package_text(const Document& doc, char* out, uint32_t capacity, uint32_t& bytes);
Status config_text(const Document& doc, char* out, uint32_t capacity, uint32_t& bytes);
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
    const char* mods;                  // comma-separated folder names
    const ConfigBuild* built;          // null before the first build
    // #290: the packs turned on, as the text view's lines (#413: packs=a,b, one for every base; other lines are
    // skipped), the delete marks and (#424) the packs without our records turned off ("a,b"; a line end ends each).
    // 0 or "": none.
    const char* packs;
    const char* deleted;
    const char* off;
};
Status config_document(const Config& config, char* out, uint32_t capacity, uint32_t& bytes);
const char* message(Status status);
}}
#endif
