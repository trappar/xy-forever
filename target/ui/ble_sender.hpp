#ifndef XYF_BLE_SENDER_HPP
#define XYF_BLE_SENDER_HPP
#include "../../native/ble_evidence.hpp"
// The Bluetooth update over the real serial port (docs/architecture/bluetooth-sender.md): the sender's two builds and
// the simulator. Nothing runs by itself: ask() and look() ask the chip for its version, install() needs a finished hold.
namespace xyf { namespace ble_sender {
// The work area: the progress file's header, the image, the gate's copy of it, what the serial port received.
constexpr xyf_core::U32 work_bytes = xyf_core::ble::owner::header_bytes + 2 * xyf_core::ble::image_bytes + 4096;
// The result for the page: what happened, then what it means or what to do (null: nothing).
struct Said {
    const char *line, *next;
};
// What the page is for. test: sending is off, a run stops before the erase.
enum class Page : xyf_core::Byte { none, test, update };
// The progress file's image, where the staged file is gone. False: it has none, or not this one.
bool saved_image(xyf_core::Byte* image);
// Whether a host's key may open the page and start a run, as the hold does. Only where sending is off: the build with
// sending on doesn't have this at all, and the image's check looks for that.
#if defined(XYF_SIM) || !defined(XYF_BLE_SENDER_EMULATOR)
#define XYF_BLE_HOST_STARTS 1
bool host_starts();
#endif
bool sends(); // the switch of the last gate (native/ble_gate.hpp), for the page's words
// Before the startup decision, once A serves files: an unfinished update keeps every OS from starting.
void startup();
const char* blocked(); // why no OS may start, null when one may
// What is known of the chip, without asking it now.
struct Chip {
    bool asked, answered;       // in this start
    bool unfinished;            // an install began and did not finish: no OS starts
    xyf_core::ble::App now;     // none: no application, or not known
    xyf_core::ble::App target;  // of the unfinished install, else none
    bool have[3];               // by App: its file is there with the right size (its SHA-256 is checked at the hold)
};
const Chip& chip();
// Looks for the files, then asks the chip for its version and nothing else. No file and nothing unfinished: no question.
void ask(xyf_core::Byte* work);
// The same for an install of target. line null: a hold may follow (verify: only a start and a check of target).
Said look(xyf_core::Byte* work, xyf_core::ble::App target, bool& verify);
// One attempt. work holds target's verified image behind the header's room. Another target than look's is refused.
Said install(xyf_core::Byte* work, xyf_core::ble::App target, xyf_core::ble::owner::OneAttempt& hold);
}}
#endif
