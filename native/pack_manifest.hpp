#ifndef XYF_PACK_MANIFEST_HPP
#define XYF_PACK_MANIFEST_HPP
#include "ldr.hpp"
namespace xyf_core { namespace pack_manifest {
// A content pack's vendor manifest (target/content/sound_pack_archive.hpp): one JSON value (RFC 8259), at most 32
// levels deep,
// that is an object. When it has a top-level "folder" key (once), its value is the string folder (Unicode escapes
// decoded); a top-level "schema" of "xy-forever.package" is refused (that is our own package record). Bounded,
// iterative: no heap, no BSS, no library calls, no recursion.
bool valid(const Byte* data, U32 bytes, const char* folder);
}}
#endif
