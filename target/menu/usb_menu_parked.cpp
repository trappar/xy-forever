// XY Forever USB service (usb_menu.hpp): XY Forever up to 0.7 kept a workspace of its own for each firmware. The ones it
// had set aside become ordinary projects, once (docs/architecture/boot/convergence.md).
//
// parked_sets/<id>/ held the workspace files of each firmware but the one whose were live, parked_record said whose
// those are, or that they were being changed. The record goes last: while it is there, the next start goes on
// (converge.hpp doubt_parked). No name is ever replaced, and a rename a cut left with both names is ended by A
// (storage_server_fat.ipp fat_rename), so every step can run again.
#include "menu/usb_menu_rename_job.hpp"
#include "menu/usb_menu_file_write.hpp"
#include "boot/converge.hpp"
namespace usb_service {
static const char parked_root[] = "/fat32/xy-forever", parked_sets[] = "/fat32/xy-forever/workspaces",
                  live[] = "/fat32/projects/workspace", projects[] = "/fat32/projects/user";
// The project first when a set goes live, last when it is named: its name says what its companions' is.
static const char* const ends[3] = {".xy", ".oxy", "@players.oxy"};
typedef char Path[file_engine::max_path];

enum Moved : int { move_failed = -1, moved = 0, move_none, move_taken };
static int move(ContentIo& io, const char* from, const char* to, U32 which) {
    Path a, b;
    uint32_t error = 0;
    if (!join(a, from, ends[which]) || !join(b, to, ends[which])) return move_failed;
    const U32 code = file_client::rename(a, b, error, mounted);
    if (code == P::s_ok) return moved;
    if (code == P::s_not_found) return move_none;
    if (code == P::s_state && error == file_client::eexist) return move_taken;
    if (code == P::s_link || code == P::s_state) io.link = 1;
    return move_failed;
}

// The firmware whose files a cut left half live, half in its folder; empty when none.
static int cut_owner(ContentIo& io, char (&id)[32]) {
    namespace json = xyf_core::json;
    char text[257];
    uint32_t bytes = 0;
    id[0] = 0;
    U32 code = P::s_not_found;
    for (U32 i = 0; i != 2 && code == P::s_not_found; ++i)
        code = file_client::read_file(xyf::converge::parked_records[i], 0, false, reinterpret_cast<uint8_t*>(text),
                                      sizeof(text) - 1, bytes, mounted);
    if (code == P::s_link) io.link = 1;
    if (code != P::s_ok) return code == P::s_link || code == P::s_storage ? -1 : 0;
    json_t pool[json::small_count];
    const json::Document d = json::parse_in_place(text, bytes, pool, json::small_count, "xy-forever.workspace-state");
    const char* const state = d.status == json::ok ? json::text_field(d.root, "state", 16) : 0;
    const char* const whose = !state                         ? 0 :
                              json::same(state, "parking")   ? "from" :
                              json::same(state, "restoring") ? "to" :
                                                               0;
    const char* const owner = whose ? json::text_field(d.root, whose, sizeof(id) - 1) : 0;
    if (owner) join(id, owner, "");
    return 0;
}
// Its files together again, live, unless something else has become the live project since.
static int end_cut(ContentIo& io) {
    char id[32];
    Path from;
    if (cut_owner(io, id)) return -1;
    if (!id[0] || !join(from, parked_sets, "/", id) || !join(from, from, "/workspace")) return 0;
    for (U32 i = 0; i != 3; ++i) {
        const int r = move(io, from, live, i);
        if (r < 0) return r;
        if (!i && r == move_taken) return 0;
    }
    return 0;
}

// Whether to is free for the set at from, or is where a cut left some of it already. Open-XY's project file takes it too.
static int free_name(ContentIo& io, const char* from, const char* to) {
    Path open_xy;
    const int other = join(open_xy, to, ".openxy") ? there(io, open_xy) : -1;
    if (other != 1) return other;
    for (U32 i = 0; i != 3; ++i) {
        Path name;
        if (!join(name, to, ends[i])) return -1;
        const int t = there(io, name);
        if (t < 0) return t;
        const int r = t ? int(moved) : move(io, from, to, i);
        if (r < 0) return r;
        if (r == move_taken || (r == move_none && !i)) return 0;
    }
    return 1;
}
static int name_set(ContentIo& io, const char* id) {
    char label[64], number[12];
    Path from, folder, to;
    join(label, entry_label(label, 48, id, id), " workspace");
    for (char* c = label; *c; ++c) // the OS's file transfer lists only names of these: no dot
        if (!((*c >= '0' && *c <= '9') || (*c >= '@' && *c <= '[') || (*c >= 'a' && *c <= 'z') ||
              (*c >= ' ' && *c <= ')' && *c != '"') || *c == ']' || *c == '_' || *c == '+' || *c == '-'))
            *c = '-';
    if (!join(folder, parked_sets, "/", id) || !join(from, folder, "/workspace")) return -1;
    for (U32 n = 0; n != 100; ++n) {
        number[0] = ' ';
        number[n ? 1 + decimal_text(number + 1, n) : 0] = 0;
        if (!join(to, projects, "/", label) || !join(to, to, number)) return -1;
        const int free = free_name(io, from, to);
        if (free < 0) return free;
        if (!free) continue;
        bool any = false;
        for (U32 i = 3; i--;) {
            const int r = move(io, from, to, i);
            if (r < 0) return r;
            any |= r == moved;
        }
        if (any) menu_log_event("parked workspace saved as:", to);
        return file_client::rmdir(folder).outcome ? -1 : 0; // (left when it holds something else)
    }
    return -1;
}

int parked_step(RenameSlot& w) {
    ContentIo& io = w.io;
    if (!w.at) {
        if (file_client::make_folders("/fat32/projects/user/", mounted) != P::s_ok || there(io, projects)) return -1;
        if (end_cut(io)) return -1;
        w.at = 1;
        return 0;
    }
    char id[file_client::max_name + 1];
    uint32_t kind = 0;
    const int r = io.list_one(parked_sets, w.which, id, kind);
    if (r < 0) return r;
    if (r) {
        if (kind != 1) return ++w.which, 0;
        if (name_set(io, id)) return -1;
        Path folder;
        const int left = join(folder, parked_sets, "/", id) ? there(io, folder) : -1;
        w.which += left == 0;
        return left < 0 ? -1 : 0;
    }
    if (file_client::rmdir(parked_sets).outcome || file_client::rmdir(parked_root).outcome) return -1;
    for (U32 i = 2; i--;)
        if (io.unlink(xyf::converge::parked_records[i]) < 0) return -1;
    return 1;
}

static volatile U32 parked_looked XYF_DATA = 0;
void parked_turn() {
    if (parked_looked) return;
    parked_looked = 1; // one try a start
    ContentIo io = {};
    if (there(io, xyf::converge::parked_records[0]) && there(io, xyf::converge::parked_records[1])) return;
    if (there(io, parked_sets) >= 0) rename_begin(rw_parked); // (user storage that cannot be read: as it is)
}
}
