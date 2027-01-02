#ifndef XYF_BLE_UART_HPP
#define XYF_BLE_UART_HPP
#include "../../native/ble_update.hpp"
namespace xyf { namespace ble_uart {
// One port per operation, zero-initialized. batch: batch_bytes of its user's memory, never the Blackfin stack.
constexpr xyf_core::U32 batch_bytes = 4096;
struct Port {
    xyf_core::Byte* batch; // what was received and not read yet
    xyf_core::U32 at, count, sent;
    bool cleared; // since the opening (begin)
    xyf_core::U32 done,
        all; // the image's bytes the chip has confirmed, for the page's bar (all 0: none are on the way)
#if defined(XYF_SIM)
    bool writing;
#endif
    xyf_core::U32 now_ms();
    xyf_core::U32 marker();
    bool open(); // for begin() below alone
    bool end();
    bool powered();
#if defined(XYF_BLE_SENDER) || defined(XYF_SIM)
    bool ready(); // open, with nothing still on its way out
#endif
#if !defined(XYF_BLE_SENDER)
    bool send(const xyf_core::ble::Wire& wire);
#endif
    bool receive(xyf_core::ble::Wire& wire, xyf_core::U32 timeout_ms);
};
// The only way to start using the line. Three zeros go out on their own first: on an OP-XY every opening after a close
// left one stray byte in the chip's receiver. The first version question then got an answer in 0 of 20 tries with no or
// one zero before it, in 20 of 20 with two or three. Each port's send lets them through once, right here.
constexpr xyf_core::U32 clearing = 3;
template<class P> bool begin(P& port) {
    xyf_core::ble::Wire zeros;
    for (zeros.size = 0; zeros.size != clearing;) zeros.data[zeros.size++] = 0;
    if (!port.open()) return false;
    if (port.send(zeros)) return true;
    port.end();
    return false;
}
void arm();
const char* pass();
}}
#endif
