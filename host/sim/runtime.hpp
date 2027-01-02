#ifndef XYF_SIM_RUNTIME_HPP
#define XYF_SIM_RUNTIME_HPP
// Simulator internals shared by host/sim/*.cpp (not included by device code).
#include <atomic>
#include <poll.h>
#include <string>
#include <stdint.h>
#include <stddef.h>
#include "sim.hpp"
namespace xyf_sim {
// Processor exit codes (the board restarts a processor after exit_reset).
enum Exit { exit_reset = 40, exit_halt = 41, exit_os = 42, exit_crash = 43, exit_hand_over = 44 };
// A start without a restart (target/boot/hand_over.hpp): a processor starts again with its memory as it was.
const uint32_t private_bytes = 0x700000; // L2, L1 and the MMRs (runtime.cpp regions)
void hand_over_leave(); // never returns
void kept_clock(bool set); // clock.cpp: its counter's zero
uint32_t kept_device(bool set); // stock.cpp: yaffs's device, which only this process knew
// Emulated memory: one 4 GiB window, device address a at base + a. Regions:
// L2, L1 (data and instruction), core and system MMRs, and SDRAM (0x80000000..0x90000000).
// SDRAM is a shared memory object per processor: it survives a processor reset (as on
// the device) and is cleared by a power cut.
bool mapped(uint32_t address, uint32_t bytes);
uint32_t r32(uint32_t address);
void w32(uint32_t address, uint32_t value);
uint8_t r8(uint32_t address);
void w8(uint32_t address, uint8_t value);
void reset_private_memory();                    // L1/L2/MMR back to zero (processor reset)
void attach_sdram(int fd);
// Link messages (processor -> processor, or by way of the board), little endian, header + body.
// k_body: one data body of a streamed answer (A's read executor, 0x1000 bytes each) before its k_response.
enum Kind : uint32_t { k_request = 1, k_response = 2, k_event = 3, k_body = 4 };
enum Event : uint32_t { e_cut = 1 };
struct Message {
    uint32_t magic, kind, tag, cls, op, a0, a1, a2, result, error, body;
};
static const uint32_t message_magic = 0x4d495358u; // "XSIM"
// Raw requests to A sent by the board itself (control "inject"): this bit in their tag. B never sees an answer.
static const uint32_t inject_bit = 0x80000000u;
// A processor's receiving end of the link (host/sim/link.cpp): the messages it has not taken yet, whole, in order.
// head, tail: bytes ever taken and written (head == tail: none in flight). Writers (the other processor, the board)
// hold owner (role + 1, 3 the board); the board frees a killed one's.
struct Ring {
    static const uint32_t bytes = 0x80000;
    std::atomic<uint32_t> owner;
    std::atomic<int32_t> up; // the processor hears the link: from its start until it ends
    std::atomic<uint64_t> head, tail;
    alignas(16) uint8_t data[bytes];
};
// Shared state between the board and both processors (anonymous shared mapping).
struct Shared {
    uint8_t* kept[2]; // a processor's private memory between its two starts (shared mappings)
    std::atomic<uint32_t> kept_device;
    std::atomic<uint64_t> kept_clock[2];
    std::atomic<int32_t>
        hand_over_halt; // set hand_over_halt 1|2: A|B stands still after the commit (its loader hangs); 3|4: the link dies at GO|the release
    std::atomic<int32_t> hand_over_fault; // set hand_over_fault N: the step that fails (hand_over.hpp Fault)
    Ring ring[2]; // to A, to B
    // Class requests B sent that A has not answered: the tag (0: free) and where in A's ring it is, kept until then.
    // After a reset of A they reach A's bootloader once it is on the link ("the request still in
    // flight" was answered by A's bootloader [F]; how the stock link carries it over is not known [U]).
    struct Outstanding {
        std::atomic<uint32_t> tag;
        std::atomic<uint64_t> at;
    } outstanding[64];
    std::atomic<uint32_t> relayed[2]; // link messages delivered to A and to B (status: to_a)
    std::atomic<int64_t> b_sent_ms; // device clock (ms) of B's last link message (-1: none)
    std::atomic<int32_t> a_delayed; // B's messages the board holds back (a_slow_ms)
    std::atomic<int32_t> b_cut; // a reply to B was cut mid-body (cut_body): B hears nothing more until it restarts
    std::atomic<int32_t> a_silent, a_slow_ms, drop_request, drop_body, cable_pull, cut_after, fail_write;
    std::atomic<int32_t> fail_mount; // the Nth yaffs mount from now fails (EIO)
    std::atomic<int32_t> stall_replies; // no reply leaves B while set (an IN urb never completes)
    std::atomic<int32_t> hold_clock; // device time moves only by advance and board events
    std::atomic<int32_t> a_silenced; // B's class requests a_silent kept from A, or A's answer to (tests: B waits)
    std::atomic<uint32_t> clock_reads[2]; // device clock reads by A and B (tests: B waits on a request)
    // Test hooks: the Nth stock select on A switches the partition and then answers failure;
    // every yaffs unmount fails while fail_unmount is set; the next path body reaches the stock path buffer whole (240 bytes, no NUL
    // added) instead of cut at 239 bytes; the next fail_write_open opens for writing that B sends to A answer EBADF.
    std::atomic<int32_t> fail_select, fail_unmount, full_path, fail_write_open;
    std::atomic<int32_t> fail_boot_read, // B's next N reads of a boot partition's sector 0 fail
        wrong_boot_read; // or come back wrong without an error: not active, each with another wrong byte
    std::atomic<int64_t> space; // bytes yaffs may still write (< 0: unlimited)
    std::atomic<int32_t> statfs_override, statfs_block_bytes, statfs_free_blocks;
    std::atomic<int32_t> storage_ops, play, cuts;
    // Test hook (set hold_after N): A stands still right after its Nth storage operation from now, the disk as a power cut
    // there leaves it (status hold_after: -1), until hold_after is set again (to the next N, or 0).
    std::atomic<int32_t> hold_after;
    std::atomic<int32_t> b_listening; // the USB CDC endpoint is open (TCP port listening)
    std::atomic<uint32_t> usb_bus_resets; // control "unplug": the cable out and in (B closes its client)
    std::atomic<int32_t> log_open_passes; // the menu log's file kept open over more passes (stock.cpp log_kept_open)
    std::atomic<int32_t> ask; // --ask: "Ask before USB control" as settings.json says (else it reads Off)
    // The chip's partition register as A's last stock select left it (0 user area: yaffs; 1, 2 boot
    // partitions), and the yaffs media changes made while a boot partition was selected (on the
    // device they would land on that boot partition).
    std::atomic<int32_t> partition, boot_writes;
    // yaffs's own record across restarts and power cuts: a read-write mount not yet unmounted (no
    // checkpoint written), whether the volume still has none, and the mounts that found it so (on the device: a full
    // scan each, scan_ms MS more of device time here).
    std::atomic<int32_t> rw_open, unsaved, unclean_mounts, scan_ms;
    std::atomic<int32_t> os_scans; // OS starts whose own mount finds no checkpoint (the OS itself is not run)
    std::atomic<int32_t> rw_at_reset; // rw_open as A's last reset found it (the next start may open it again)
    std::atomic<int32_t> object_stats; // stats A answered from a blob's object (its table of blobs)
    std::atomic<int32_t> blob_loads; // files in blobs/ whose header yaffs read (once a mount each)
    std::atomic<int32_t> blob_steps; // names in blobs/ yaffs passed looking for one
    std::atomic<int32_t> rw_mounts; // read-write mounts since the simulator started (window opens)
    // Test hook (control "swap PATH"): the next path or query executor on A finds PATH in the stock
    // path buffer, as if a second request's body had arrived between A's check and the executor.
    std::atomic<int32_t> swap_armed;
    // Test hook (set vanish_marker 1): the next unlink or rmdir on A also removes /yaffs2/bootloader.dev.
    std::atomic<int32_t> vanish_marker;
    // The device clock (host/sim/clock.cpp): clock_ns, which moves only by the board's steps (when both processors
    // are idle and something is due), the link messages it relays and the clock reads of a busy processor.
    // work: what a processor did or was given (a link message, USB data, a control command); idle_work,
    // idle_steps: the main thread was idle at that work and that step, and its wait ends by itself at
    // idle_until (clock_ns; 0: no bound). outflight: link messages a processor sent the board (a link fault is set)
    // that it has not taken yet (those to a processor: its ring). usb_held: B's last USB write found no
    // room (the host is not reading). outside: news from outside the device (USB data or a connection, a control
    // command other than status, inject, injected, settle, advance).
    // wake: pipes that wake processor A, B and the board; news: something for it since it last looked; sleeping: it
    // waits on its pipe (else nobody writes to it).
    std::atomic<int32_t> usb_held;
    std::atomic<uint32_t> outside;
    std::atomic<int32_t> usb_asked; // B took a whole host request and wrote nothing to the host since (2: then asked A)
    std::atomic<uint64_t> clock_ns;
    std::atomic<uint32_t> steps, work[2], idle_work[2], idle_steps[2];
    std::atomic<uint64_t> idle_until[2];
    std::atomic<int32_t> idle_rest[2]; // that wait is at rest (A: any; B: 1 its menu loop's pause, 2 a hang)
    std::atomic<int32_t> outflight[2];
    // The clock's turns (host/sim/clock.cpp clock_turn(), by whichever processor is idle last, or the board): one at a
    // time (turn: role + 1, 3 the board). advance_due, board_due: the nearest "advance" end and board event (clock_ns;
    // 0 none); board_asked: the board acts when the clock stands still; ended: that
    // processor ended or is being stopped or started, and the board has not yet set its next event: no step till then.
    std::atomic<uint32_t> turn;
    std::atomic<uint64_t> advance_due, board_due;
    std::atomic<int32_t> board_asked, ended[2];
    // advance MS reply READ: 1 ms steps, ended once B has sent the host more than the READ bytes it has read
    // (usb_sent: on this connection). reply_past: READ, -1 none.
    std::atomic<int64_t> reply_past, usb_sent;
    struct Clock { // under turn
        uint64_t step_ns = 1000000, quiet_ns = 0; // the next step; device time stepped since the last work
        uint64_t outside_ns = 0; // clock_ns at the last news from outside (outside_any: there was one)
        uint64_t bound = 0; // the last turn's: what a step would go no further than
        uint32_t stepped_work = 0, seen_outside = 0;
        bool outside_any = false, hung = false;
    } clock;
    std::atomic<int32_t> news[3], sleeping[3];
    int wake[3][2];
    // Processor B's OTP as its boot-ROM stand-in answers it (host/sim/stock.cpp: ROM 04000048/04000054):
    // fields by selector, given on the simulator's stdin at start (--otp-stdin; xyf_dev/sim.py takes
    // them from the private area), never from a file or the command line. Test hook (set otp_fail N):
    // 1 the ROM answers nothing, 2 the public key is off the curve, 3 it is another valid key (the
    // P-224 generator), 4 the AES key is wrong, 5 hangs until reset, 6 faults B. Both init/read
    // entries honor 5/6.
    std::atomic<int32_t> otp_fail, otp_reads;
    // host/sim/boot.cpp: per processor, 1 while its stock bootloader
    // stand-in runs (after a reset, until it boots XY Forever).
    std::atomic<int32_t> in_bootloader[2];
    std::atomic<int32_t>
        a_boot_ms; // A's reset delay: ms from a reset until its bootloader is on the link (B's: b_boot_ms)
    // set a_stall_now MS: A's main thread (its loop) stalls MS ms of device time at its next
    // host call (a hung A; the link thread still echoes op-10).
    std::atomic<int32_t> a_stall_now;
    // Test hook (set b_queue N): B's SPI driver is busy from B's Nth file request from now on (command
    // items and keepalives pass): that request and later ones wait in B and are serialized
    // when b_queue is set to 0 (the stock path serializer reads the path buffer, and takes its length,
    // only then). b_queued: requests held that way whose answer has not reached B yet.
    // Test hook (set cut_body N): the next reply body longer than N bytes reaches B cut after N bytes,
    // and then nothing more from A reaches B (the link dropped mid-body) until B restarts.
    std::atomic<int32_t> b_queue, b_queued, cut_body;
    // a reset of B lands in B's bootloader, which probes A (one byte) before the display, USB or the link: an A that reset
    // at most boot_a_window_ms (runtime.cpp) before gets its bootloader and both go on (b_gate, decided at B's reset). Else B
    // waits until a power cycle (b_waits_a: off USB, the screen keeps its last frame), also when A resets later: seen on the
    // OP-XY on 2027-01-01 (docs/hardware/stock-contracts.md). The reset call itself always completes.
    std::atomic<int32_t> b_gate, b_waits_a;
    // Opens of anything under /yaffs2/xy-forever/stage2/ on A (a plain boot makes none), and
    // stage-2 calls through the trampoline stand-in (host/sim/stage2.cpp).
    std::atomic<int32_t> stage2_opens, stage2_calls;
    // bytes A read from the files XYF_SIM_WATCH_READS names ("PATH,PATH,...", at most 4, exact paths), each its
    // own count: a test sees how often a flow reads the same bytes.
    std::atomic<uint32_t> watched_reads[4];
    // set unmount_ms MS: every read-write yaffs unmount on A (the window close; the device's
    // checkpoint after megabytes of writes took 0.3 s to about 17 s) takes MS ms more of device time (set 0:
    // a checkpoint in progress ends).
    std::atomic<int32_t> unmount_ms;
    // set rw_mount_ms MS: every read-write yaffs mount on A (the write window's open: the first after
    // an unclean shutdown is slow on the device) takes MS ms more of device time; set 0: a mount in progress ends.
    std::atomic<int32_t> rw_mount_ms;
    // set needs_repair 1: A's yaffs after an unclean shutdown: every read-only mount wants a
    // media change (it calls the erase callback, dev +0x88) and fails, until a read-write mount is
    // followed by its unmount (the checkpoint; a power cut before that leaves it set).
    std::atomic<int32_t> needs_repair;
    // set no_checkpoint 1: no room for yaffs's checkpoint: an unmount or a sync succeeds without one, and the volume
    // needs_repair.
    std::atomic<int32_t> no_checkpoint;
    // set rename_fault N, rename_fault_kind K: the Nth yaffs rename on A from now fails with EIO
    // (K 1, nothing renamed), is followed by a power cut (K 2) or leaves A silent from then on (K 3: a_silent).
    std::atomic<int32_t> rename_fault, rename_fault_kind;
    // set link_fault N, link_fault_kind K: the Nth hardlink A makes from now is refused (K 1), or made and the power
    // cut right after it (K 2).
    std::atomic<int32_t> link_fault, link_fault_kind;
    // set boot_fault N: what goes wrong in the stock boot partition writer. 1: it encrypts with another key than it was
    // given; 2, 6: a byte of an even or odd word of each piece flips in the staging after the encryption, before it is
    // written; 3: as 1, and the line before the commit is never logged; 4: the flash keeps a wrong byte in one sector in
    // the middle, the staging not; 5, 7: the header has a wrong CRC or size; 8: as 4, in the
    // last sector; 9: the header's version is 2;
    // 10: the flash keeps a wrong byte in sector 0; 11: its first read-back has one, the flash not; 12: as 8, and the
    // line that says so is never logged; 13, 14: as 10, in the header's version (2) or its byte 13;
    // 15: as 10, and the line before the commit is never logged; 16: as 1, and from that line to the writer's end
    // no sector 0 can be read; 17: the first reads of a sector 0 after the writer fail (fail_boot_read 10); 18: as 1, and
    // from that line on the next two reads of a sector 0 are wrong (wrong_boot_read 2).
    std::atomic<int32_t> boot_fault;
    // set read_fault N, read_fault_kind K: the Nth read of a file in xy-forever/tmp/ (an upload, a package's
    // staged file) on A from now fails with EIO (K 1) or comes back with its first byte flipped (K 2): file.write_end's
    // read-back, file.hash. K 3: as 1, of a stored file (xy-forever/blobs/); K 4: as 2, of a stored file's copy
    // (asset.part).
    std::atomic<int32_t> read_fault, read_fault_kind;
    // set write_flip N: the Nth data write on A from now stores its first byte flipped, and says it went well.
    std::atomic<int32_t> write_flip;
    // set fail_dlc_list 1: A's opendir of content/dlc fails with EMFILE (B: storage) while set (a pack's admission)
    std::atomic<int32_t> fail_dlc_list;
    // Test hook (control "knob ID DELTA [COUNT]"): PSoC frames for B's stock receive queue, as the stock UART handler
    // stores them. B's menu loop takes them where the stock poll runs (host/sim/key_ui.cpp knob_deliver).
    static const uint32_t knob_frames = 512, knob_frame_bytes = 7;
    uint8_t knob_frame[knob_frames][knob_frame_bytes];
    std::atomic<uint32_t> knob_head, knob_tail;
    // Test hook (control "realkey K P"): key events from the PSoC (not the host's KEY command), key | P << 8;
    // B's menu loop takes them where the stock poll runs.
    static const uint32_t real_keys = 64;
    uint32_t real_key[real_keys];
    std::atomic<uint32_t> real_head, real_tail;
    // The battery as the PSoC tells it (control "battery"): battery_silent: it answers nothing; led: the side LED's
    // colour as B's last message set it (r << 16 | g << 8 | b; status led; -1: none). battery_turns (control "set"): the
    // 0x96 after which the OP-XY takes power (0: it never does).
    std::atomic<int32_t> battery_silent, battery_percent, battery_ma, battery_supplies, battery_limit_ma, battery_turns,
        led;
    uint8_t otp_field[16][64];
    uint8_t otp_length[16];
    char swap_path[240];
    uint32_t capacity; // boot partition bytes (each of the two)
    int port; // the USB CDC endpoint's TCP port (127.0.0.1)
    std::atomic<int32_t> ble_harness, ble_adapter, ble_owner, ble_trial, ble_fresh, ble_target, display_hangs,
        ble_observe, ble_flush_fail, ble_delay_ms;
    std::atomic<int32_t> emmc_probe, emmc_keys, emmc_status;
    std::atomic<int32_t> ble_uncertain, ble_flush_fault, ble_loss, ble_store_cut, ble_store_fail, ble_store_hold;
    std::atomic<int32_t> ble_off_at, ble_off_pending;
    std::atomic<int32_t> ble_task, ble_fault, ble_cut, ble_result, ble_prepares, ble_chunks, ble_exits, ble_marker;
    alignas(8)
        uint8_t ble_chip[5632]; // the Nordic's RAM (ble_model.hpp Chip): zero at power-on, kept by every other restart
    char root[1024], bootpart[1024];
};
extern Shared* shared;
extern int role; // 0 = processor A, 1 = processor B
extern int link_fd;
extern const char*
    stock_path; // the stock memory image (xyf_dev/sim.py)                              // this processor's end of the link (to the board)
void otp_start(); // the ROM's init flag at cold entry: not initialized
void log(const char* format, ...) __attribute__((format(printf, 1, 2)));
[[noreturn]] void crash(const char* format, ...) __attribute__((format(printf, 1, 2)));
[[noreturn]] void exit_processor(int code);
uint64_t now_us();
void send_message(const Message& m, const void* body); // this processor's: to the other, or to the board
bool deliver(int to, const Message& m, const void* body); // into processor to's ring; false: it hears nothing
// Stock SPI request classes (storage_server.hpp, peer_services.cpp); 0 = generic op.
static const uint32_t cls_partition = 0x11907694u, cls_path = 0x119076b4u, cls_read = 0x11907368u,
                      cls_sector = 0x11907348u, cls_write = 0x11907710u, cls_query = 0x11907388u;
// Link services (host/sim/link.cpp).
void link_start(); // ends this processor with the board
bool link_poll(); // this processor's link interrupts, taken now (main thread; true: it took something)
void link_dropped(int which); // board: processor which ended: what it had not taken is lost, its ring's lock freed
// B: send a request and wait for its answer (stock client RPC: unbounded, as 889f7b12).
uint32_t b_call(uint32_t cls, uint32_t op, uint32_t a0, uint32_t a1, uint32_t a2, const void* body, uint32_t bytes,
                void* out, uint32_t capacity, uint32_t* error = 0);
// B: the session's request object (stock request_ array): builders and submit.
// a2: the slot's +0xc (the simulator's own field); body: sent with the request (path, write data).
void b_build(void* request, uint32_t cls, uint32_t op, uint32_t a0, uint32_t a1, uint32_t a2, const void* body,
             uint32_t bytes, void* out, uint32_t capacity);
void b_submit(void* request);
// B: the master close (889f562e) abandons the requests B sent (or its driver holds)
// with no answer yet: SPI and DMA off, handlers gone, nothing completes them afterwards.
void b_link_closed();
// A: answer the request in a pool slot (stock 889f6508); executors use it too.
void a_respond(uint32_t request);
// A: the request in service sends one body (+0x20, +0x24) and is re-posted at primary + 4 (889f66fc) for A's loop.
void a_stream(uint32_t request);
bool a_service(); // A: deliver a queued request if the slot is free (true: delivered)
// A: fixed buffers in A's SDRAM for request bodies.
static const uint32_t a_in_buffer = 0x8aa70000u, a_out_buffer = 0x8aa80000u, a_buffer_bytes = 0x10000u;
// A: the cold retained state the 1.2.1 bootloader leaves (host/sim/devices.cpp).
static const uint32_t a_driver = 0x88a66000u, b_driver = 0x88a66000u, primary = 0x88a66400u;
uint32_t driver();
// Storage (host/sim/yaffs.cpp): the host folder standing in for /yaffs2, with the mount state.
void storage_op_done(); // one mutating storage operation finished (power-cut hook)
// host/sim/boot.cpp: the stock bootloader after a lone reset.
// host/sim/clock.cpp: the device clock (runtime.hpp: Shared clock_ns).
uint64_t device_cycles(); // this processor's CCLK cycle count (advance included)
void kick(int which); // work for processor which (it wakes)
void wake(int which); // processor which or the board (2) looks again
bool may_sleep(int which); // about to wait on its pipe: false when there is news already
void awake(int which, bool readable); // after that wait (readable: the pipe has a byte)
int ready(pollfd* p, int count, int ms); // poll() by select(): POLLIN (also at the end) and POLLOUT
void active(); // the main thread did something (it is not idle)
// One pause of a wait on the main thread (B's stock request, a bootloader's wait, a fault's delay): idle
// meanwhile. bound: the device_cycles() at which the wait ends by itself (the board steps no further), 0
// none. rest (B): nothing inside the device ends it (the clock may stand still); else B waits on device time.
void idle_pause(uint64_t bound, bool rest = false);
void cdc_wait(int ms, uint64_t event = 0); // B's menu loop pause, woken by USB data (event: its next timer, cycles)
int cdc_fd(); // B: the USB client's socket, else the listener's (-1: USB off)
uint32_t cdc_connection(); // B: changes whenever cdc_fd() may name another socket
bool cdc_request(); // B: it took a whole request from the host and has written nothing to it since
int cdc_next_fd(); // B: the listener while a client is attached (a new host), else -1
// Board: answers what the clock has reached and takes a turn of it (its own next event in board_due); returns how long the board may wait for events (ms; -1: until one comes).
int board_clock();
void board_advance(int client, int64_t ms,
                   int64_t read); // control "advance MS [reply READ]" (read -1: none): answered once the clock is there
void board_settle(int client); // control "settle": answered once the clock stands still
void board_idle_wall(); // --idle-wall: idle device time follows the host's (interactive only)
void board_forget(int client);
std::string input_command(const std::string& line, const char* verb); // host/sim/key_ui.cpp: knob, realkey, battery
void psoc_message(uint32_t type, const uint8_t* payload, uint32_t length); // B to the PSoC (host/sim/key_ui.cpp)
void link_cost(uint32_t bytes); // a link message's transfer time
void header_cost(); // yaffs reads a file's header from the card
void board_reset_flight(int which); // processor which stopped: its link messages are gone
void host_start(); // processor start: this thread is main
void host_poll(); // at host calls on the main thread (A's control stall)
void stock_bootloader(); // after a reset: the stock bootloader's side of the boot
bool hardlink_name(const char* file, const char* name); // from the root: name becomes a yaffs hardlink of file
void power_on_image(); // B at power-on: the image its bootloader read (boot.cpp)
std::string partition_json(); // control "partition" (boot.cpp)
// (host/sim/devices.cpp): the running OS's greet flag in B's SDRAM (usb_menu.hpp greet_sites): the one B's marker names,
// else stock's; os_loaded: B, as the OS starts: its image's data sets the flag to 0, as every OS load does on the device.
uint32_t greet_flag_address(const uint8_t* b_sdram);
void os_loaded();
void a_boot_request(uint32_t request); // A's bootloader: answer one pool request (host/sim/stock.cpp)
}
#endif
