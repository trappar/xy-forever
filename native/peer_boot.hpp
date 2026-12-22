#ifndef XYF_PEER_BOOT_HPP
#define XYF_PEER_BOOT_HPP
#include "hash.hpp"
namespace xyf_core { namespace peer {
// A storage RPC observed in bootloader 1.2.1.
struct Request {
    U32 operation, argument0, argument1;
};
enum class Status { ok, waiting, argument, capacity, protocol, identity, stopped };
enum class Phase { stopped, waiting, select, metadata, data, admit, restore, release, ready };
static const U32 sector_bytes = 512;
static const U32 maximum_image = 8u * 1024u * 1024u;
static const U32 maximum_sectors = 128;
// Selected images must already pass LDR admission. Borrowed source storage must
// remain immutable and live through handoff; output buffers must not overlap it.
// No NAND operations occur here.
// The metadata carries a zero digest; the image is identified by size and CRC-32 (the library's manifest.json
// check). Each copy is CRC-checked once: the owner's by its caller, the client's as it arrives; both check their
// boot copy at hand-off.
class Server {
public:
    Server();
    void begin();
    Status freeze(const Byte* image, U32 size, U32 crc); // crc: the caller's, over exactly these bytes
    Status process(const Request& request, Byte* output, U32 capacity, U32& produced);
    void stop();
    bool ready() const;
    Phase phase() const;

private:
    const Byte* image_;
    U32 size_, crc_, sectors_, next_sector_;
    Phase phase_;
    bool metadata_read_;
};
// Loader-owned metadata extension carries a 32-byte digest (zero). The first
// fourteen bytes retain stock v3 clear boot-partition semantics. The extension
// is a new loader design, not a claim about a stock authentication mechanism.
// The client pauses at admit until its caller validates the received LDR and
// returns the metadata's digest. The owner may enter after a successful
// release response is generated. Lost replies can strand the peer: this is image
// agreement, not an atomic simultaneous launch protocol.
class Client {
public:
    Client();
    Status initialize(Byte* destination, U32 capacity);
    Status request(Request& request) const;
    Status accept(U32 device_result, const Byte* bytes, U32 size);
    Status admit(const hash::Digest& admitted);
    void stop();
    bool ready() const;
    Phase phase() const;
    U32 image_size() const;
    const hash::Digest& digest() const;
    U32 crc() const;                 // the metadata CRC-32, checked over the received bytes
private:
    Byte* destination_;
    U32 capacity_, size_, crc_, sectors_, next_sector_, running_;
    hash::Digest digest_;
    Phase phase_;
};
}}
#endif
