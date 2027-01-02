# The line to the Bluetooth chip, measured

Part of [Bluetooth update recovery](bluetooth-update.md). UART1 between processor B and the chip, on a real OP-XY with the
loader and application 1.0.1. Nothing was erased or written.

## Opening

Closing UART1 and opening it again leaves one stray byte in the chip's receiver. It joins the first frame after it, and
that frame is lost. The next one is fine. The first opening after a start showed no such loss. The first version question
after a reopening, 20 tries each:

| Before the question | Answered |
|---|---|
| nothing | 0 |
| a 20 ms wait | 0 |
| one zero | 0 |
| two or three zeros in the same send | 20 |
| three zeros in a send of their own | 20 |
| the port was never closed | 20 |

So `ble_uart::begin` sends three zeros on their own after every opening,
before any frame. Opening in the middle of a greeting can also give one damaged frame on the way in: it is skipped.

## After a long quiet

With the application running, the first version question after 24 minutes of quiet, and after 73 minutes, got no answer. The
next one, in a new session 0.2 s later, was answered in 2 ms. The reason is not known. So a question without an answer is
asked once more.

## Times

| What | ms |
|---|---|
| a version or session answer | 0 to 10 |
| exit to the application's greeting | 509 |
| `ee` to the application, to the loader's greeting | 227 |
| exit from a session to the loader's greeting | 212 |
| a run with sending off, 14 frames | 1,815 to 1,851 |
| a 244,880 byte file: write, read, delete | 396, 41, 184 |
