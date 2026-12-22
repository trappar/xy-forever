// The USB mark while a host writes to the device (key_ui draw_screen): solid and hollow in turn as the work advances,
// held hollow while the work is open and does not. It is driven by what the host's own requests got done (bytes
// received, the storage requests they made answered; never the device's own), never by time alone, so a transfer that
// stops stops it. Solid: no host work (connected).
#ifndef XY_FOREVER_XYF_USB_PULSE_HPP
#define XY_FOREVER_XYF_USB_PULSE_HPP
#include <stdint.h>
namespace xyf { namespace usb_pulse {
static const uint32_t turn_ms = 250;   // the shortest turn: at most four frames a second (a frame is about 2 ms of B)
static const uint32_t stall_ms = 1000; // no progress for this long: held hollow
struct Pulse {
    uint32_t work, hollow, progress, turned_ms, moved_ms;
};
// The mark now: hollow or not. work: a host's write is open; progress: a count that moves as it advances.
// Solid at once when the work ends. Work that starts within turn_ms of the last turn turns it only then: files that
// follow each other closely turned it twice each, two frames a file.
static inline bool step(Pulse& p, bool work, uint32_t progress, uint32_t now) {
    const bool due = !p.turned_ms || now - p.turned_ms >= turn_ms;
    if (!work) {
        if (p.hollow) p.turned_ms = now;
        p.work = p.hollow = 0;
    } else if (p.work ? progress != p.progress : due) {
        p.work = 1;
        p.progress = progress;
        p.moved_ms = now;
        if (due) {
            p.hollow ^= 1u;
            p.turned_ms = now;
        }
    } else if (p.work && now - p.moved_ms >= stall_ms) p.hollow = 1;
    return p.hollow != 0;
}
}}
#endif
