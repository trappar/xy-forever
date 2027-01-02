#ifndef XYF_BLE_BLOCKED_HPP
#define XYF_BLE_BLOCKED_HPP
// Why no OS may start from here: an unfinished Bluetooth update. In the simulator, the product and the build with
// sending off, which have the gates (XYF_BLE_GATED); the other test builds have no update to wait for.
#if defined(XYF_SIM) || defined(XYF_BLE_SENDER)
#define XYF_BLE_GATED 1
#include "ui/ble_sender.hpp"
#include "platform/hw.hpp"
namespace xyf { namespace ble_sender {
static inline const char* no_start() {
#if defined(XYF_SIM)
    return xyf_sim::ble_blocked(); // its own owner model's, or the sender's
#else
    return blocked();
#endif
}
}}
#endif
#endif
