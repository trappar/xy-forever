#ifndef XYF_STAGE2_HPP
#define XYF_STAGE2_HPP
#include <stdint.h>
// Stage-2 ("main XY Forever") file format (docs/storage/packages.md).
// A 96-byte header followed by a raw module image that stage 1 copies to
// load_address and calls at entry (with a versioned ABI struct). Stage 1
// accepts it only if every check below passes; otherwise it keeps its own
// recovery menu / default boot. Little-endian.
namespace xyf { namespace stage2 {
static const uint32_t magic = 0x32535958u;                 // "XYS2"
// ABI 3, the only one: the product's stage 2, called from B's USB service. A header's min_stage1
// is checked against stage 1's release, MAJOR << 16 | MINOR << 8 | PATCH (XYF_VERSION_CODE,
// usb_service passes it): 0.1.0 = 0x100. ABIs 1 and 2 (the retired offline demos) are refused.
static const uint32_t abi_service = 3, abi = abi_service;
// Load window (FINDINGS-stage2.md): in the 1 MiB-aligned region
// that holds the executing cold module (product: 0x8ab00000..0x8ab84000, module
// + stack), above the stack top with a 48 KiB gap. Never loaded by the outer LDR
// or the stock bootloader, outside the retained heap arena (..0x8aa65bf4), and
// clear of the RAM-boot source (0x8a000000..0x8a800000), the embedded OS source
// (0x8b000000..0x8b800000, the fallback in test builds), the session scratch
// and catalog buffers (0x8b800000..0x8b823000) and the transfer staging
// (0x8b820000..0x8c000000), so stage 1 can boot every fallback after stage 2
// returns.
static const uint32_t window_begin = 0x8ab90000u, window_end = 0x8ac00000u;
static const uint32_t header_bytes = 96, max_image = window_end - window_begin;
// Where stage 1 looks for it (XY Forever's own folder; read-only).
static const char path[] = "/yaffs2/xy-forever/stage2/main.xys2";
struct Header {
    uint32_t magic, abi, header_bytes, flags;               // flags: reserved, must be 0
    uint32_t load_address, entry, image_bytes, image_crc32;
    uint8_t image_sha256[32];
    uint32_t min_stage1, version;                           // stage-1 version needed; stage-2 version
    char build_id[16];                                      // NUL-terminated
    uint32_t reserved;                                      // must be 0
    uint32_t header_crc32;                                  // over the first 92 bytes
};
static_assert(sizeof(Header) == header_bytes, "Header layout");
enum class Check : uint32_t {
    ok,
    size,
    magic,
    abi,
    header_crc,
    flags,
    window,
    entry,
    image_crc,
    stage1,
    build_id,
    image_sha
};
// Validates a whole file (header + image) for this stage-1 version. SHA-256
// is checked separately by the caller (agreement with processor b).
Check validate(const uint8_t* file, uint32_t length, uint32_t stage1_version, Header& out);
// validate() plus SHA-256 of the image against the header (both processors).
Check accept(const uint8_t* file, uint32_t length, uint32_t stage1_version, Header& out);

// ---- ABI 3: stage 2 in the product's USB service ----------------------------------
// B's USB service loads the file at the first HELLO of a boot (a plain boot never reads it),
// accept()s it against the stage-1 release, copies the image to load_address (FLUSH,
// IFLUSH) and then calls
//     uint32_t entry(const Call* call)
// through the one audited trampoline (xyf_stage2_enter) with op_init once, op_turn on every
// home_pump pass and op_command for a request type stage 1 does not answer. Stage 2 makes no
// stock call and touches no address it was not given: it calls only the Services3 entries below.
// Services are append-only: a later stage 1 adds entries at the end and raises version; a
// stage 2 needs version >= services_version (and bytes >= sizeof(Services3)) and refuses init
// otherwise; its header's min_stage1 names the first stage-1 release with what it needs, and
// stage 1 refuses a min_stage1 above its own release (Check::stage1). Stage 1 calls op_turn and
// op_command only after init answered init_ok, and stops calling stage 2 for the rest of the
// boot as soon as an answer is not one it defines.
static const uint32_t services_version = 1;
struct Services3 {                                  // the ABI-3 services table
    uint32_t version, bytes;                        // services_version, sizeof(Services3)
    uint32_t stage1_version;                        // this stage 1's release (XYF_VERSION_CODE)
    uint32_t (*now_ms)();                           // ms since the USB service started
    void (*trace)(uint32_t code, uint32_t value);   // last trace point (USB1 block, STATUS)
    // A reply frame through the USB service: type | 0x80, seq, payload (u32 status first). 1 = sent.
    uint32_t (*reply)(uint32_t type, uint32_t seq, const uint8_t* payload, uint32_t length);
};
enum Op : uint32_t { op_init = 1, op_turn = 2, op_command = 3 };
static const uint32_t init_ok = 0x4b4f3253u;        // "S2OK": op_init's only accepted answer
static const uint32_t turn_ok = 0;                   // op_turn's only accepted answer
static const uint32_t not_handled = 0, handled = 1;  // op_command: stage 1 answers unsupported / stage 2 replied
static const uint32_t trace_init = 1;                // stage 2's trace at init (value: its version)
struct Call {
    uint32_t abi, bytes, op;                        // abi_service, sizeof(Call), Op
    const Services3* services;
    const Header* header;                           // the accepted header (every op)
    uint32_t type, seq, length;                     // op_command: the request
    const uint8_t* payload;
};
}}
#endif
