#include "ble_session.hpp"
#include "ble_owner.hpp"
#if defined(__bfin__) || defined(__ADSPBLACKFIN__) || defined(XYF_BLE_PROBE) || defined(XYF_BLE_REHEARSAL)
#error No device build may link the Bluetooth writer.
#endif

namespace xyf_core { namespace ble {
const char* message(Result r) {
    switch (r) {
    case Result::idle: return "No Bluetooth update";
    case Result::probed: return "Bluetooth mode check passed";
    case Result::verified: return "Bluetooth 1.0.2 is running";
    case Result::media: return "Bluetooth storage failed. Press button 4 to repair.";
    case Result::corrupt: return "Bluetooth data is damaged. Press button 4 to repair.";
    case Result::exhausted: return "Bluetooth repair failed. Press button 4 to try again.";
    case Result::battery: return "Charge it, then press button 4 to repair Bluetooth.";
    case Result::peer: return "Bluetooth chip did not identify itself";
    case Result::transfer: return "Bluetooth write interrupted";
    case Result::unconfirmed: return "Bluetooth application not confirmed";
    case Result::conflict: return "Bluetooth update not possible";
    case Result::power_cycle: return "Bluetooth: turn the OP-XY off and on";
    case Result::original: return "Bluetooth 1.0.1 installed";
    case Result::current: return "Bluetooth 1.0.2 already installed";
    case Result::identity: return "Bluetooth identity needs review";
    case Result::confirmation: return "Open About to confirm a Bluetooth repair.";
    case Result::degraded: return "Bluetooth repair has no verified identity.";
    case Result::launch_confirmation: return "Open About to confirm a Bluetooth start.";
    case Result::broken: return "Bluetooth doesn't work. Press button 4 to repair.";
    }
    return "Bluetooth error";
}
bool repairable(Result r) {
    return r == Result::media || r == Result::corrupt || r == Result::exhausted || r == Result::battery ||
           r == Result::broken || r == Result::confirmation || r == Result::launch_confirmation;
}
#include "ble_flow.ipp"
Result run(Platform& io, Task task, Byte* image, U32 size, const hash::Digest& pin, U32 revision) {
    return run_flow(io, task, image, size, pin, revision);
}
}}
