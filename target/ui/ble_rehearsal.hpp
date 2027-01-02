#ifndef XYF_BLE_REHEARSAL_HPP
#define XYF_BLE_REHEARSAL_HPP
#include "../../native/ble_evidence.hpp"

namespace xyf_core { namespace ble {
// Contiguous, exclusive import scratch: candidate, simulated journal payload, simulated chip.
constexpr U32 rehearsal_bytes = 3 * image_bytes;
bool rehearse(Byte* scratch, owner::OneAttempt& decision, U32& chunks);
}}
#endif
