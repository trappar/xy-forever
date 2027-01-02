#ifndef XYF_BLE_JOURNAL_HPP
#define XYF_BLE_JOURNAL_HPP
#include "../../native/ble_update.hpp"
namespace xy_forever { namespace ble_journal {
constexpr xyf_core::U32 flush_request = 0x464c4258, flushed = 0x4b4f4258;
xyf_core::ble::Load load(xyf_core::ble::Record& record, xyf_core::Byte* image, xyf_core::U32& size,
                         xyf_core::ble::Original* identity = nullptr);
// flushed: each step waits for a cache flush (the simulator's model alone). closed: written, closed and, by the caller,
// read back. Not proof against a power cut.
enum class Publish { flushed, closed };
bool replace(const xyf_core::ble::Record& record, const xyf_core::Byte* image, xyf_core::U32 size,
             const xyf_core::ble::Original* identity = nullptr, Publish how = Publish::flushed);
// The original application's whole answer, as the chip gave it: the sender's backup of the identity.
xyf_core::ble::Load original(xyf_core::ble::Original& line);
bool keep_original(const xyf_core::Byte* line, xyf_core::U32 size); // and reads it back
// Which applications' files are there with their own sizes, by App. A failed request: none. other: one more file's path;
// the result is the application with that file's size.
xyf_core::ble::App staged(bool (&have)[3], const char* other = nullptr);
bool keep_image(const char* name, const xyf_core::Byte* image, xyf_core::U32 size); // a whole new file, by a rename
// Removes the progress file, and the saved answer too when the chip still runs the original application.
bool forget(bool answer);
}}
#endif
