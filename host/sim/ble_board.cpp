// Only the simulator provides journal storage and a Nordic transport. Sidecars next to
// the simulated boot partition survive board restarts and aren't reachable through MTP.
#include "ble_model.hpp"
#include "../../native/ble_evidence.hpp"
#include "runtime.hpp"
#include "link/ble_journal.hpp"
#include "link/ble_flush.hpp"
#include <algorithm>
#include "ui/ble_uart.hpp"
#include "ui/ble_sender.hpp"
#include "ui/battery.hpp"
#include "boot/boot.hpp"
#include "menu/usb_menu.hpp"
#include "ui/frame.hpp"
#include <cstdlib>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace xyf_sim {
namespace {
using namespace bluetooth;

const char* blocked = nullptr; // why no OS starts
bool offered = false;          // button 4 on Home repairs the chip
const U32 address = 0x11b0128c;

// A delivered switch notice, not a cut. Both processors share it until the board powers on.
void switch_off_at(int stage) {
    if (shared->ble_owner && shared->ble_off_at == stage) {
        shared->ble_off_pending = 1;
        shared->ble_off_at = 0;
        log("Bluetooth: shutdown pending at step %d", stage);
    }
}

Load read_file(const std::string& path, Bytes& out, size_t max, bool empty = false) {
    int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT ? Load::missing : Load::failed;
    struct stat st;
    bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1 && (empty || st.st_size > 0) &&
              uint64_t(st.st_size) <= max;
    if (ok) {
        out.resize(size_t(st.st_size));
        Byte last;
        ok = read(fd, out.data(), out.size()) == ssize_t(out.size()) && read(fd, &last, 1) == 0;
    }
    return close(fd) == 0 && ok ? Load::present : Load::failed;
}

// A synced replacement and a directory barrier. The old file remains authoritative until rename.
bool publish(const std::string& path, const Bytes& data, Model* observer = nullptr) {
    std::string tmp = path + ".XXXXXX";
    int fd = mkstemp(&tmp[0]);
    if (fd < 0) return false;
    const size_t half = data.size() / 2;
    bool ok = write(fd, data.data(), half) == ssize_t(half);
    if (ok && observer) observer->point("temporary", observer->writes);
    ok = ok && (data.empty() || write(fd, data.data() + half, data.size() - half) == ssize_t(data.size() - half)) &&
         fsync(fd) == 0;
    if (ok && observer) observer->point("synced", observer->writes);
    if (close(fd) != 0 || !ok || rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    if (observer) observer->point("renamed", observer->writes);
    const size_t sep = path.rfind('/');
    std::string parent = sep == std::string::npos ? "." : path.substr(0, sep ? sep : 1);
    fd = open(parent.c_str(), O_RDONLY | O_DIRECTORY);
    if (fd < 0) return false;
    ok = fsync(fd) == 0;
    return close(fd) == 0 && ok;
}

#include "ble_media.ipp"
#include "ble_original.ipp"
static_assert(sizeof(Chip) <= sizeof(Shared::ble_chip) && alignof(Chip) <= 4 && std::is_trivially_copyable<Chip>::value,
              "the chip's RAM in the board's shared memory");
extern Model* peer;
struct Board : Model {
    Byte room[xyf::ble_uart::batch_bytes];
    xyf::ble_uart::Port port = {room};
    U32 now_ms() override { return port.writing ? port.now_ms() : Model::now_ms(); }
    bool send(const Wire& wire) override {
        if (shared->ble_owner) {
            Frame f = {};
            if (!decode(wire, f)) return false;
            if (f.type == 13 && f.size && f.data[0] == 2) {
                // Spend the decision even on error. Check after the journal and evidence reads.
                if (!hold || !hold->consume() || !evidence.holds(saved)) return false;
                switch_off_at(2);
                if (shared->ble_off_pending || !powered()) return false;
            }
            // Finish an accepted transfer while healthy. Block both exits once off is pending.
            if (f.type == 13 && f.size && f.data[0] == 0x18) {
                if (writes && !Model::chip.session) switch_off_at(5); // inject only at the target jump
                if (shared->ble_off_pending) return false;
            }
        }
        return port.writing ? port.send(wire) : Model::send(wire);
    }
    bool receive(Wire& wire, U32 timeout) override {
        return port.writing ? port.receive(wire, timeout) : Model::receive(wire, timeout);
    }
    Original saved = {};
    RecoveryEvidence evidence;
    owner::OneAttempt* hold;
    bool compared = false, receipt = false;
    int check = 0;
    bool protocol_harness() override { return shared->ble_harness && !shared->ble_owner; }
    bool corroborates_receipt() override { return receipt; }
    bool backup_original(const Byte* data, U32 n) override { return shared->ble_owner && evidence.capture(data, n); }
    bool matches_original(const Byte* data, U32 n) override {
        Original current = {};
        compared = shared->ble_owner && identity_digest(data, n, App::v102, current) &&
                   RecoveryEvidence::same(current, saved) && evidence.holds(current);
        return compared;
    }
    Original* original_identity() override { return shared->ble_owner ? &saved : nullptr; }
    std::string job, chip;
    Release want = synthetic();
    explicit Board(Media& storage, const std::string& path, owner::OneAttempt* fresh = nullptr)
        : Model(storage, reinterpret_cast<Chip*>(shared->ble_chip)), hold(fresh), job(path + ".ble-job"),
          chip(path + ".ble-chip") {}
    bool whole(const Byte* application) const override { return approved(application, want); }
    bool powered() override {
        return Model::powered() && !shared->battery_silent &&
               xyf::battery::update_allowed(shared->battery_percent, shared->battery_ma, shared->battery_supplies,
                                            shared->battery_limit_ma / 10 * 10);
    }
    U32 marker() override { return r32(address); }
    void mark(U32 value) override {
        Model::mark(value);
        w32(address, flag);
        shared->ble_marker = flag;
    }
    void show(const char* line) override {
        log("screen: %s", line);
        xy_forever::usb_menu::progress(line, "");
        // Same framebuffer capture as the simulator's menu, before the OS decision.
        if (const char* path = std::getenv("XYF_SIM_PICTURES")) {
            static uint16_t fb[xyf::gfx::framebuffer_halfwords];
            xyf::ui::draw_message(fb, "Bluetooth", blocked ? xyf::ui::picture_wrong : xyf::ui::picture_wait, line,
                                  blocked ? "OS start stopped." : "", nullptr, nullptr, nullptr);
            const uint32_t stamp[2] = {uint32_t(shared->clock_ns.load() / 1000000), 0};
            if (FILE* file = std::fopen(path, "ab")) {
                std::fwrite(stamp, sizeof(stamp), 1, file);
                std::fwrite(fb, sizeof(fb), 1, file);
                std::fclose(file);
            }
        }
    }
    Load load(Record& r, Byte* image, U32& size) override {
        if (port.writing) {
            receipt = false;
            card::Checkpoint checkpoint;
            const Load state = checkpoint.load();
            if (ble_uncertain() || state == Load::failed || checkpoint.active() || !checkpoint.safe())
                return Load::failed;
            if (shared->ble_owner) {
                Original evidence_digest = {};
                const auto got = xy_forever::ble_journal::load(r, image, size, &evidence_digest);
                if (got != Load::present) {
                    // A missing public job is a clean start only if there is no other evidence.
                    if (!saved.size && (state != Load::missing || !card::regular(evidence.compared, true) ||
                                        !card::regular(std::string(shared->bootpart) + ".ble-owner", true))) {
                        saved.size = 0xff;
                        return Load::failed;
                    }
                    return got;
                }
                if (r.bytes[4] == 2 && !RecoveryEvidence::same(saved, evidence_digest)) {
                    if (!saved.size) saved.size = 0xff; // identity evidence lost, never permission for a new capture
                    return Load::failed;
                }
                if (r.bytes[4] == 3 && saved.size) return Load::failed;
                if (state == Load::present && (!checkpoint.h.owner || checkpoint.h.stage != card::stable))
                    return Load::failed;
                if (r.bytes[5] == 3) receipt = evidence.receipt(r, saved);
            } else {
                Bytes ticket;
                const Load auth = read_file(job, ticket, card::max_ticket);
                const Load got = xy_forever::ble_journal::load(r, image, size);
                if (state == Load::missing && auth == Load::missing && got == Load::missing) return Load::missing;
                if (state != Load::present || checkpoint.h.owner || auth != Load::present ||
                    ticket.size() != sizeof(r) || ticket[4] != 1 ||
                    !hash::equal(card::digest(ticket), checkpoint.h.head) || checkpoint.h.stage != card::stable ||
                    got != Load::present || std::memcmp(ticket.data(), r.bytes, sizeof(r)))
                    return Load::failed;
            }
            if (check) {
                if (!ble_storage_step(check + 10) || fault == Fault::bad_readback) {
                    shared->ble_uncertain = 1;
                    return Load::failed;
                }
                check = 0;
            }
            return Load::present;
        }
        media.journal.clear();
        auto got = read_file(job, media.journal, sizeof(Record) + image_room);
        return got == Load::present ? Model::load(r, image, size) : got;
    }
    bool replace(const Record& r, const Byte* image, U32 size) override {
        if (!port.writing) return Model::replace(r, image, size) && publish(job, media.journal, this);
        const bool ok = commit(r, image, size);
        if (!ok) shared->ble_uncertain = 1;
        return ok;
    }
    bool commit(const Record& r, const Byte* image, U32 size) {
        ++writes;
        const int step = r.bytes[5] * 100;
        Bytes proposed(r.bytes, r.bytes + sizeof(r));
        Bytes ticket = proposed;
        if (shared->ble_owner) {
            if (!evidence.holds(saved)) return false;
            if (r.bytes[5] == 3) {
                if (!compared) return false;
            } else if (!evidence.invalidate()) return false;
            Byte public_digest[owner::digest_bytes];
            if (!owner::encode_digest(public_digest, r, saved)) return false;
            proposed.insert(proposed.end(), public_digest, public_digest + sizeof(public_digest));
        }
        if (size) proposed.insert(proposed.end(), image, image + size);
        card::Checkpoint checkpoint;
        if (!checkpoint.begin(proposed, ticket) || !ble_storage_step(step + 1) ||
            !xy_forever::ble_journal::replace(r, image, size, original_identity()) || !ble_storage_step(step + 6))
            return false;
        point("renamed", r.bytes[5] == 3 ? 2 : r.bytes[5] == 1 ? 1 : 0);
        // Verify the actual public file on B before the card checkpoint is closed. The test
        // harness alone uses a grant. Native save reads the public file again before prepare.
        Record record;
        Original readback = {};
        Bytes back(image_room);
        U32 length = 0;
        card::Checkpoint committed;
        if (xy_forever::ble_journal::load(record, back.data(), length, shared->ble_owner ? &readback : nullptr) !=
                Load::present ||
            length != size || std::memcmp(record.bytes, r.bytes, sizeof(r)) ||
            (size && std::memcmp(back.data(), image, size)) || !ble_storage_step(step + 7))
            return false;
        if (shared->ble_owner) {
            if (!RecoveryEvidence::same(readback, saved) || committed.load() != Load::present ||
                committed.h.stage != card::renamed || !committed.h.owner)
                return false;
            if (r.bytes[5] == 3 && (!publish(evidence.compared, proposed) || !evidence.receipt(r, saved))) return false;
            if (!ble_storage_step(step + 8) || !committed.settle(true)) return false;
            // The peer model's assertion uses the logical record and image with no transport trailer.
            proposed.erase(proposed.begin() + sizeof(Record), proposed.begin() + owner::header_bytes);
        } else if (!committed.grant(ticket) || !ble_storage_step(step + 8) || !committed.finish()) return false;
        if (!ble_storage_step(step + 9)) return false;
        check = step;
        media.journal.swap(proposed);
        return true;
    }
    bool persist_flash() override { return publish(chip, media.flash); }
    void point(const char* what, U32 index) override {
        if (shared->ble_off_at) {
            if (!std::strcmp(what, "prepare")) switch_off_at(3);
            if (!std::strcmp(what, "record") && index == 16) switch_off_at(4);
            if (!std::strcmp(what, "accepted")) switch_off_at(1000 + int(index));
        }
        const int cut = shared->ble_cut;
        if (!cut) return;
        // Positive: any data chunk, on the chip before ACK. Negative: one-based
        // selection of a non-chunk boundary, including actual temporary file writes.
        static const struct {
            const char* name;
            U32 number;
        } extra[] = {{"temporary", 1}, {"synced", 1},         {"renamed", 1},     {"marker", 0}, {"invalid", 0},
                     {"header", 0},    {"erased", 29},        {"half", 29},       {"finish", 0}, {"record", 4},
                     {"record", 8},    {"record", 16},        {"exit", 0},        {"jump", 0},   {"app_greeting", 0},
                     {"temporary", 2}, {"synced", 2},         {"renamed", 2},     {"clear", 0},  {"session", 0},
                     {"prepare", 0},   {"record_erasing", 1}, {"record_word", 32}};
        bool match = cut > 0 && U32(cut) == index && !std::strcmp(what, "accepted");
        if (cut < 0 && cut >= -int(sizeof(extra) / sizeof(extra[0]))) {
            const auto& item = extra[-cut - 1];
            match = index == item.number && !std::strcmp(what, item.name);
        }
        if (match) {
            shared->ble_cut = 0;
            if (!persist_flash()) crash("could not preserve Nordic flash");
            log("Bluetooth: cutting power at %s %u", what, index);
            Message m = {message_magic, k_event, 0, 0, e_cut, 0, 0, 0, 0, 0, 0};
            send_message(m, 0);
            for (;;) idle_pause(0, true); // board stops both processors (as for storage_op_done)
        }
    }
};

enum Action { inventory = -1, resume = 0, probe = 1, update = 2, official = 3, repair = 4 };
Result start(Board& board, int action, const Byte* candidate) {
    if (candidate) switch_off_at(1);
    if (shared->ble_off_pending) return Result::power_cycle;
    Media& media = board.media;
    const std::string input = std::string(shared->bootpart) + ".ble-input";
    if (shared->ble_owner && !board.evidence.outside_volume()) return Result::identity;
    const Load journal = shared->ble_owner ? board.evidence.read(board.saved) :
                                             read_file(board.job, media.journal, sizeof(Record) + image_room);
    if (shared->ble_owner && journal == Load::failed) return Result::identity;
    if (shared->ble_owner && candidate && !board.evidence.invalidate()) return Result::media;
    const Load chip = read_file(board.chip, media.flash, media.flash.size());
    if (ble_uncertain() || chip == Load::failed || media.flash.size() != Media().flash.size()) return Result::media;
    // No fixture yet means a new board only before the first transaction. Never synthesize
    // an original application for a board that may already have lost it.
    if (chip == Load::missing && (journal != Load::missing || card::Checkpoint().load() != Load::missing))
        return Result::media;
    bool real = journal == Load::present && media.journal.size() > 24 && media.journal[24] == 1;
    if (action >= update) real = action == official || (action == repair && (real || access(input.c_str(), F_OK) == 0));
    if (real || shared->ble_owner) board.want = release(App::v102);
    Bytes scratch(image_room);
    Task task = Task::startup;
    if (action == inventory) task = Task::inventory;
    if (action == probe) task = Task::probe;
    if (action >= update) {
        task = candidate && ble_needs_launch() ? Task::verify : candidate && !offered ? Task::install : Task::update;
        if (candidate) std::memcpy(scratch.data(), candidate, image_room);
        else if (!real) scratch = sample();
        else if (read_file(input, scratch, image_room) != Load::present || scratch.size() != image_room)
            return Result::corrupt;
        if (chip == Load::missing && !board.persist_flash()) return Result::media;
    }
    board.fault = Fault(shared->ble_fault.load());
    if (ble_adapter()) {
        if (xy_forever::xyf_boot::storage_start.phase != 2) return Result::media;
        board.port.writing = true;
        peer = &board;
        if (!xyf::ble_uart::begin(board.port)) {
            peer = nullptr;
            return Result::peer;
        }
        const Result r = run(board, task, scratch.data(), U32(scratch.size()), board.want, 0);
        const bool closed = board.port.end();
        peer = nullptr;
        log("Bluetooth adapter: %u keepalives", xy_forever::xyf_boot::link_keepalives());
        return closed ? r : Result::power_cycle;
    }
    board.pass(1600); // the chip has greeted since power-on, as in the captures of an OP-XY
    return run(board, task, scratch.data(), U32(scratch.size()), board.want, 0);
}
void work(int action, const Byte* candidate = nullptr, owner::OneAttempt* hold = nullptr) {
    Media media;
    Board board(media, shared->bootpart, hold);
    const Result attempt = start(board, action, candidate);
    if (shared->ble_off_pending && attempt == Result::verified) crash("Bluetooth completed during shutdown");
    const Result result = shared->ble_off_pending ? Result::power_cycle : attempt;
    if (board.unsafe) crash("unsafe simulated Bluetooth command");
    if (shared->ble_owner && result == Result::identity && board.receipt && !board.evidence.invalidate())
        shared->ble_uncertain = 1;
    if (result == Result::verified && shared->ble_owner && !board.saved.size)
        crash("owner verification without a backed-up identity");
    // What only the simulator can look at: the flash itself.
    if (result == Result::verified && !(board.updated() && board.whole(media.flash.data() + 16)))
        crash("Bluetooth reported done without the whole application");
    // The pages written stay on the chip whatever restarts next (a cut stores them itself).
    if ((board.chunks || board.prepares) && !board.persist_flash()) crash("could not preserve Nordic flash");
    shared->ble_prepares = board.prepares;
    shared->ble_chunks = board.chunks;
    shared->ble_exits = board.exits;
    shared->ble_marker = board.marker();
    shared->ble_result = int(result);
    log("Bluetooth: %s, %u prepares, %u chunks, %u exits", message(result), board.prepares, board.chunks, board.exits);
    if (ble_uncertain()) {
        offered = false;
        blocked = message(Result::power_cycle);
        board.show(blocked);
        return;
    }
    offered = repairable(result);
    if (result == Result::current) {
        blocked = nullptr;
        return;
    }
    blocked =
        result == Result::idle || result == Result::probed || result == Result::verified ? nullptr : message(result);
    if (shared->ble_owner && offered)
        blocked =
            result == Result::launch_confirmation ? "Bluetooth start: open About" : "Bluetooth repair: open About";
    if (blocked) board.show(blocked);
}
}
namespace {
// The chip on the sender's line, from one opening to the next. Its flash is the same file the other model keeps.
struct SenderChip : Model {
    Media& storage;
    std::string path = std::string(shared->bootpart) + ".ble-chip";
    explicit SenderChip(Media& kept) : Model(kept, reinterpret_cast<Chip*>(shared->ble_chip)), storage(kept) {
        settles = true;
        mac = "C0_00_00_00_00_01";
        serial = shared->ble_trial == 5 ? "OTHER-01" : "DRY-RUN1;product_serial:FAKE0001";
        Bytes flash;
        const Load got = read_file(path, flash, kept.flash.size());
        if (got == Load::failed || (got == Load::present && flash.size() != kept.flash.size())) crash("Nordic flash");
        if (got == Load::present) kept.flash = flash;
        else if (shared->ble_fresh == 2) kept.flash[8] = 2;
        look();
        // Without a saved progress a loader's own version is what a check or a repair is about, else the other one.
        if (storage.journal.empty() && !chip.application && kept.flash[8] == 1) target = App::v102;
        else if (storage.journal.empty() && kept.flash[8] == 2) target = App::v101;
    }
    bool whole(const Byte* application) const override { return approved(application, release(target)); }
    bool earlier(const Byte* application) const override {
        return approved(application, release(other(target))) || Model::earlier(application);
    }
    U32 marker() override { return r32(address); }
    bool persist_flash() override { return publish(path, storage.flash); }
    // The model wants to see the saved progress before anything that erases: what the card really holds, without the
    // digest behind the record.
    void look() {
        Bytes file;
        storage.journal.clear();
        if (read_file(std::string(shared->root) + "/xy-forever/bluetooth.job", file,
                      owner::header_bytes + image_room) != Load::present ||
            file.size() < owner::header_bytes)
            return;
        storage.journal.assign(file.begin(), file.begin() + sizeof(Record));
        storage.journal.insert(storage.journal.end(), file.begin() + owner::header_bytes, file.end());
        target = storage.journal[21] == 1 ? App::v101 : App::v102;
    }
};
Media sender_media;
SenderChip* sender_chip = nullptr;
}
void ble_open_session() {
    Chip& chip = *reinterpret_cast<Chip*>(shared->ble_chip);
    chip = {};
    chip.session = true;
}
bool display_hangs() { return shared->display_hangs != 0; }
bool ble_sender() { return shared->ble_trial >= 3; }
int ble_target() { return shared->ble_target; }
bool ble_sending() { return shared->ble_trial >= 4; }
// Exercise the same raw binding as Blackfin. Split every reply, even the greeting.
namespace {
// Ordinary boots (and processor A) need no diagnostic flash or chip RAM.
Model& probe_peer() {
    static Media media;
    static Model model(media);
    return model;
}
Model* peer = nullptr;
Wire incoming;
uint64_t late = 0; // the line says nothing before this device time
U32 offset = 0;
bool stray = false; // a byte in the chip's receiver since the last close
}
const char* ble_inventory() {
    if (shared->ble_harness) return "Protocol harness active";
    if (blocked) return offered ? nullptr : blocked;
    const int adapter = shared->ble_adapter;
    shared->ble_adapter = 1;
    Media media;
    Board board(media, shared->bootpart);
    const Result r = start(board, inventory, nullptr);
    shared->ble_adapter = adapter;
    if (board.unsafe || board.changes) crash("Bluetooth inventory changed the chip");
    return r == Result::original ? nullptr : message(r);
}
uint32_t pulse_frames = 0;
// The menu asks in every pass: the file is looked for twice a second of device time.
bool ble_staged() {
    static uint64_t again = 0;
    static bool there = false;
    const uint64_t now = shared->clock_ns.load();
    if (now >= again) {
        there = access((std::string(shared->root) + (release(App::v102).file + 7)).c_str(), F_OK) == 0;
        again = now + 500000000;
    }
    return there;
}
bool ble_needs_launch() { return offered && shared->ble_result == int(Result::launch_confirmation); }
const char* ble_install(const uint8_t* data, owner::OneAttempt& hold) {
    if (shared->ble_harness || ble_uncertain() || ble_sender() || shared->rw_open || shared->partition ||
        !approved(data, release(App::v102)))
        return "Bluetooth update refused";
    if (blocked && !offered) return blocked;
    shared->ble_owner = shared->ble_adapter = 1;
    if (offered) w32(address, 0);
    const bool verify = ble_needs_launch();
    if (verify && !hold.consume()) return "No new confirmation";
    blocked = nullptr;
    work(official, data, verify ? nullptr : &hold);
    return blocked ? blocked : message(Result(shared->ble_result.load()));
}
bool ble_observe() { return shared->ble_observe != 0; }
bool ble_adapter() { return shared->ble_adapter != 0 || ble_sender(); }
bool ble_uncertain() { return shared->ble_uncertain != 0; }
void ble_power() {
    shared->ble_off_pending = 0;
    shared->ble_uncertain = 0;
    if (shared->ble_store_hold < 0) shared->ble_store_hold = 0;
    card::Checkpoint checkpoint;
    const auto load = checkpoint.load();
    if (load == Load::missing) return;
    shared->ble_adapter = 1;
    if (load == Load::failed || bool(shared->ble_owner) != bool(checkpoint.h.owner)) {
        shared->ble_uncertain = 1; // a different model's checkpoint never opts an owner into automatic retries
        return;
    }
    if (!checkpoint.recover(checkpoint.h.loss) || checkpoint.stray()) shared->ble_uncertain = 1;
}
bool ble_storage_step(int stage) {
    if (stage / 100 == 1 || stage / 100 == 4) switch_off_at(stage);
    if (shared->ble_store_hold == stage) {
        shared->ble_store_hold = -stage;
        wake(2);
        while (shared->ble_store_hold < 0) usleep(200);
    }
    if (shared->ble_store_cut == stage) {
        shared->ble_store_cut = 0;
        log("Bluetooth: cutting power at storage step %d", stage);
        Message m = {message_magic, k_event, 0, 0, e_cut, 0, 0, 0, 0, 0, 0};
        send_message(m, 0);
        for (;;) idle_pause(0, true);
    }
    if (shared->ble_store_fail != stage) return true;
    shared->ble_store_fail = 0;
    log("Bluetooth: I/O failure at storage step %d", stage);
    return false;
}
bool ble_flush() {
    if (role || shared->rw_open || shared->partition || !ble_adapter()) crash("unsafe Bluetooth barrier");
    static xyf::ble_flush::Session session = {};
    const bool fail = shared->ble_flush_fail > 0 && --shared->ble_flush_fail == 0;
    const U32 fault = fail ? 3u : U32(shared->ble_flush_fault.load());
    card::Checkpoint checkpoint;
    bool ok = !ble_uncertain() && xyf::ble_flush::simulate(fault, session) && checkpoint.flush();
    if (ok) ok = ble_storage_step(checkpoint.next[5] * 100 + (checkpoint.h.stage == card::data ? 11 : 12));
    if (!ok) shared->ble_uncertain = 1;
    log("Bluetooth: eMMC flush %s", ok ? "accepted" : "failed");
    return ok;
}
uint64_t ble_serial(uint32_t address, const uint64_t* args) {
    constexpr U32 u = 0x88a3e014u + 0x80f8;
    if (role != 1 || args[0] != u) crash("wrong Bluetooth port");
    if (address == 0x11a049aau) {
        if (r8(u + 12) || args[1] != 1 || args[2] != 1000000 || args[3] != 1) crash("bad Bluetooth open");
        incoming.size = offset = 0;
        if (stray) { // opened in the middle of a greeting: its end comes first
            incoming.size = 4;
            std::memcpy(incoming.data, "\x01\xbb\x4c", 4);
        }
        w8(u + 12, 1);
        log("Bluetooth line opens: pulse=%u", pulse_frames);
        if (ble_sender()) {
            delete sender_chip;
            sender_media = Media();
            peer = sender_chip = new SenderChip(sender_media);
        }
        if (!peer) {
            if (!ble_observe()) crash("unexpected UART1 open");
            peer = &probe_peer();
        }
        peer->fault = Fault(shared->ble_fault.load());
        if (peer->fault == Fault::lost_question) {
            peer->fault = Fault::silence;
            shared->ble_fault = 0;
        }
        if (peer->fault == Fault::stuck_later) {
            peer->fault = Fault::none;
            shared->ble_fault = int(Fault::stuck_send);
        }
        peer->pass(5100);
        return 1;
    }
    if (!r8(u + 12)) crash("Bluetooth UART closed");
    if (address == 0x11a04c80u) {
        w8(u + 12, 0);
        stray = true;
        log("Bluetooth line closes: pulse=%u", pulse_frames);
        if (sender_chip) {
            if (sender_chip->changes && !sender_chip->persist_flash()) crash("could not preserve Nordic flash");
            shared->ble_prepares += sender_chip->prepares;
            shared->ble_chunks += sender_chip->chunks;
            shared->ble_exits += sender_chip->exits;
            shared->ble_marker = sender_chip->marker();
            log("Bluetooth line: %u frames, %u prepares, %u chunks, %u exits", sender_chip->commands,
                sender_chip->prepares, sender_chip->chunks, sender_chip->exits);
        }
        return 0;
    }
    if (address == 0x11a04b42u) {
        Wire tx;
        if (args[3] || args[2] > sizeof(tx.data)) crash("invalid Bluetooth enqueue");
        tx.size = U32(args[2]);
        std::memcpy(tx.data, reinterpret_cast<const Byte*>(args[1]), tx.size);
        const U32 zeros = U32(std::find_if(tx.data, tx.data + tx.size, [](Byte b) { return b != 0; }) - tx.data);
        std::memmove(tx.data, tx.data + zeros, tx.size -= zeros);
        const bool lost = stray && zeros < 2; // as on the real chip: the byte and what follows it are one broken frame
        stray = false;
        if (!tx.size || lost) return 0;
        if (ble_adapter() && shared->rw_open) crash("Bluetooth transmission with the write window open");
        Frame f;
        if (sender_chip && tx.size < 32 && decode(tx, f) && f.type == 13 && f.data[0] == 2) sender_chip->look();
        late = sender_chip && peer->fault == Fault::late_chunk && peer->chunks == 493 ?
                   device_cycles() + 1500 * 400000ull :
                   0;
        if (!peer->Model::send(tx) || peer->unsafe) crash("unsafe UART command");
        return 0;
    }
    if (offset == incoming.size) {
        if (device_cycles() < late || !peer->Model::receive(incoming, 1)) {
            // To the chip's next event in one go, at most 10 ms: every ms on its own wakes both processors.
            const U32 quiet = device_cycles() < late ? 0 : peer->quiet(9);
            peer->pass(quiet);
            const uint64_t deadline = device_cycles() + 400000ull * (1 + quiet);
            while (device_cycles() < deadline) idle_pause(deadline);
            return 0;
        }
        if (ble_adapter() && shared->ble_delay_ms > 0) {
            const uint64_t deadline = device_cycles() + 400000ull * uint32_t(shared->ble_delay_ms);
            while (device_cycles() < deadline) idle_pause(deadline);
        }
        offset = 0;
    }
    const U32 n = incoming.size - offset < 5 ? incoming.size - offset : 5;
    Byte* buffer = static_cast<Byte*>(host(r32(u + 0x24)));
    std::memcpy(buffer, incoming.data + offset, n);
    *reinterpret_cast<const Byte**>(args[1]) = buffer;
    *reinterpret_cast<U32*>(args[2]) = n;
    offset += n;
    if (peer->fault == Fault::stuck_send) w8(u + 4, 1);
    return 0;
}
void ble_diagnostic(int result, uint32_t sent) {
    const Model& diagnostic = probe_peer();
    if (diagnostic.prepares || diagnostic.chunks || diagnostic.chip.application || diagnostic.exits > 1 ||
        diagnostic.commands != sent || r8(0x88a3e014u + 0x80f8 + 12))
        crash("Bluetooth mode check left an unsafe state");
    log("Bluetooth UART: %d after %u commands", result, sent);
    shared->ble_result = result;
    shared->ble_prepares = diagnostic.prepares;
    shared->ble_chunks = diagnostic.chunks;
    shared->ble_exits = diagnostic.exits;
    shared->ble_marker = r32(address);
}
const char* ble_blocked() {
    if (ble_sender()) return xyf::ble_sender::blocked();
    // The link can fail before startup reads the journal on a processor reset.
    return shared->ble_off_pending ? message(Result::power_cycle) : blocked;
}
const char* ble_repair() {
    if (!offered || ble_uncertain()) return blocked;
    if (!shared->ble_harness || shared->ble_owner || ble_sender()) return blocked;
    blocked = nullptr;
    w32(address, 0); // set by this boot's own try
    work(repair);
    return blocked ? blocked : message(Result::verified);
}

void ble_startup() {
    if (ble_sender()) return xyf::ble_sender::startup();
    const int action = shared->ble_task.exchange(0);
    if (action == 5) return; // the physical chord in devices.cpp requests the diagnostic
    const std::string path = shared->bootpart;
    // Ordinary simulator boots without Bluetooth fixtures have no serial or storage side effects.
    struct stat st;
    if (!action && !ble_adapter() && lstat((path + ".ble-job").c_str(), &st) < 0 && errno == ENOENT &&
        lstat((path + ".ble-chip").c_str(), &st) < 0 && errno == ENOENT)
        return;
    work(action);
}
}
