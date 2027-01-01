#ifndef XYF_BLE_JOURNAL_HPP
#define XYF_BLE_JOURNAL_HPP
#include "../../native/ble_update.hpp"
namespace xy_forever { namespace ble_journal {
constexpr xyf_core::U32 flush_request = 0x464c4258, flushed = 0x4b4f4258;
xyf_core::ble::Load load(xyf_core::ble::Record& record, xyf_core::Byte* image, xyf_core::U32& size,
                         xyf_core::ble::Original* identity = nullptr);
bool replace(const xyf_core::ble::Record& record, const xyf_core::Byte* image, xyf_core::U32 size,
             const xyf_core::ble::Original* identity = nullptr);
}}
#endif
