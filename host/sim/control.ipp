// Included by runtime.cpp beside the board state it controls.
std::string command(const std::string& line, bool& quit, int client) {
    char verb[32] = {0}, name[32] = {0};
    long long value = 0;
    const int n = sscanf(line.c_str(), "%31s %31s %lld", verb, name, &value);
    if (n == 2 && !strcmp(verb, "ble")) {
        if (!strcmp(name, "status")) {
            char text[256];
            snprintf(
                text, sizeof(text),
                R"({"ok":true,"result":%d,"prepares":%d,"chunks":%d,"exits":%d,"marker":%d,"uncertain":%d,"held":%d,"off":%d})",
                shared->ble_result.load(), shared->ble_prepares.load(), shared->ble_chunks.load(),
                shared->ble_exits.load(), shared->ble_marker.load(), shared->ble_uncertain.load(),
                shared->ble_store_hold.load(), shared->ble_off_pending.load());
            return text;
        }
        if (!strcmp(name, "session")) {
            ble_open_session();
            return R"({"ok":true})";
        }
        int task = !strcmp(name, "probe")    ? 1 :
                   !strcmp(name, "update")   ? 2 :
                   !strcmp(name, "official") ? 3 :
                   !strcmp(name, "uart")     ? 5 :
                   !strcmp(name, "adapter")  ? 6 :
                   !strcmp(name, "staged")   ? 7 :
                                               0;
        if (!task || !shared->ble_harness || shared->ble_owner || shared->ble_uncertain ||
            (shared->ble_adapter && task < 6) || !shared->b_listening || shared->rw_open || shared->partition)
            return R"({"ok":false})";
        shared->ble_result = -1;
        shared->ble_observe = task == 5;
        shared->ble_adapter = task >= 6;
        shared->ble_task = task >= 6 ? task - 4 : task;
        power_cycle(true, "Bluetooth simulation");
        return R"({"ok":true})";
    }
    if (n >= 1 && !strcmp(verb, "status")) return status_json();
    if (n >= 1 && !strcmp(verb, "quit")) {
        quit = true;
        quit_client = client;
        return "";                                        // answered once both processors have ended (main())
    }
    if (n >= 1 && !strcmp(verb, "power")) { // power [play|plain|fast]: fast is plain with SDRAM kept
        const bool fast = n >= 2 && !strcmp(name, "fast");
        power_cycle(n < 2 || (strcmp(name, "plain") && !fast), fast ? "fast, SDRAM kept" : "control", fast);
        return "{\"ok\": true}";
    }
    if (n == 2 && !strcmp(verb, "advance")) {             // advance MS [reply BYTES]: host/sim/clock.cpp
        const long long ms = strtoll(name, 0, 10);
        if (ms <= 0) return "{\"ok\": false, \"error\": \"advance: MS > 0\"}";
        const size_t reply = line.find(" reply "); // the bytes the host has read on its connection
        board_advance(client, ms, reply == std::string::npos ? -1 : strtoll(&line[reply + 7], 0, 10));
        return "";                                        // answered when the clock is there
    }
    if (n == 1 && !strcmp(verb, "settle")) {
        board_settle(client);
        return "";
    }   // answered at rest: host/sim/clock.cpp
    if (n >= 1 && !strcmp(verb, "cut")) {                 // power cut now, then power on (PLAY)
        ++shared->cuts;
        power_cycle(true, "power cut");
        return "{\"ok\": true}";
    }
    if (n >= 1 && !strcmp(verb, "inject")) { // inject CLASS OP ARG0 ARG2 [BODY-HEX] (hex; class 0: generic)
        unsigned cls = 0, op = 0, a0 = 0, a2 = 0;
        char hex[1100] = "";
        const int k = sscanf(line.c_str(), "inject %x %x %x %x %1099s", &cls, &op, &a0, &a2, hex);
        if (k < 4 || procs[0].fd < 0 || procs[0].state != "running")
            return "{\"ok\": false, \"error\": \"inject: CLASS OP ARG0 ARG2 [BODY-HEX], A running\"}";
        std::vector<uint8_t> body;
        for (size_t i = 0; k == 5 && hex[i] && hex[i + 1]; i += 2) {
            unsigned byte = 0;
            if (sscanf(hex + i, "%2x", &byte) != 1) return "{\"ok\": false, \"error\": \"inject: bad hex\"}";
            body.push_back(uint8_t(byte));
        }
        // The existing ARG2 test input is the write count, or a readdir's page: stock serializes it in RX+8,
        // reconstructed at request+0x18 by 889f8bca -> 889f87d4, never queue linkage +0xc.
        const bool at_18 = cls == cls_write || cls == cls_sector;
        Message m = {message_magic,
                     k_request,
                     inject_bit | ++inject_count,
                     cls,
                     op,
                     a0,
                     at_18 ? a2 : 0,
                     at_18 ? 0 : a2,
                     0,
                     0,
                     uint32_t(body.size())};
        injected[m.tag] = {false, 0, 0, 0};
        log("inject: class %08x op %02x arg %08x (%zu body bytes)", cls, op, a0, body.size());
        deliver(0, m, body.data());
        char text[64];
        snprintf(text, sizeof(text), "{\"ok\": true, \"tag\": %u}", m.tag & ~inject_bit);
        return text;
    }
    if (n == 2 && !strcmp(verb, "reset") && (!strcmp(name, "a") || !strcmp(name, "b"))) {
        const int k = name[0] == 'a' ? 0 : 1;
        if (procs[k].state != "running") return "{\"ok\": false, \"error\": \"processor not running\"}";
        log("control: reset %s alone", names[k]); // reset a|b: no handler, no USB stop
        stop(k);
        resetting(k);
        return "{\"ok\": true}";
    }
    if (n == 2 && !strcmp(verb, "os") && !strcmp(name, "reboot")) { // the OS's own restart (its reboot SysEx)
        if (procs[0].state != "os" || procs[1].state != "os") return "{\"ok\": false, \"error\": \"not in the OS\"}";
        log("control: the OS restarts both processors (SDRAM kept)");
        resetting(0);
        resetting(1);
        return "{\"ok\": true}";
    }
    if (n == 2 && !strcmp(verb, "os") && !strcmp(name, "greet")) { // a host's greet (TE SysEx command 1)
        if (procs[1].state != "os") return "{\"ok\": false, \"error\": \"not in the OS\"}";
        sdram_view[1][greet_flag_address(sdram_view[1]) - 0x80000000u] = 1;
        log("control: a host greets the OS (its greet flag set)");
        return "{\"ok\": true}";
    }
    if (n == 3 && !strcmp(verb, "peek") && (!strcmp(name, "a") || !strcmp(name, "b"))) { // peek a|b ADDR: 4 SDRAM words
        uint32_t w[4] = {0};
        const long long at = value - 0x80000000ll;
        if (at < 0 || at > 0x10000000ll - 16) return "{\"ok\": false, \"error\": \"peek: SDRAM\"}";
        memcpy(w, sdram_view[name[0] == 'b'] + at, 16);
        char text[96];
        snprintf(text, sizeof(text), "{\"ok\": true, \"words\": [%u, %u, %u, %u]}", w[0], w[1], w[2], w[3]);
        return text;
    }
    if (n == 3 && !strcmp(verb, "poke") && (!strcmp(name, "a") || !strcmp(name, "b"))) { // poke a|b ADDR WORD: SDRAM
        unsigned word = 0;
        const long long at = value - 0x80000000ll;
        if (at < 0 || at > 0x10000000ll - 4 || sscanf(line.c_str(), "poke %*s %*d %u", &word) != 1)
            return "{\"ok\": false, \"error\": \"poke: SDRAM ADDR WORD\"}";
        memcpy(sdram_view[name[0] == 'b'] + at, &word, 4);
        return "{\"ok\": true}";
    }
    if (n == 1 && !strcmp(verb, "partition")) return partition_json(); // the active boot partition, opened (boot.cpp)
    if (n == 1 && !strcmp(verb, "unplug")) { // the cable out and in: a bus reset (host/sim/stock.cpp)
        shared->usb_bus_resets.fetch_add(1);
        return "{\"ok\": true}";
    }
    if (n >= 2 && !strcmp(verb, "hardlink")) { // hardlink FILE NAME, from the root: NAME a yaffs hardlink of FILE
        const std::string pair = line.substr(9);
        const size_t space = pair.find(' ');
        if (space == std::string::npos || !hardlink_name(pair.substr(0, space).c_str(), pair.substr(space + 1).c_str()))
            return "{\"ok\": false, \"error\": \"hardlink: not made\"}";
        return "{\"ok\": true}";
    }
    if (n >= 2 && !strcmp(verb, "swap")) { // swap PATH: test hook (runtime.hpp)
        snprintf(shared->swap_path, sizeof(shared->swap_path), "%s", line.c_str() + 5);
        shared->swap_armed = 1;
        return "{\"ok\": true}";
    }
    if (n >= 2 && !strcmp(verb, "knob")) return input_command(line, verb); // host/sim/key_ui.cpp
    if (n >= 2 && !strcmp(verb, "realkey")) return input_command(line, verb);
    if (n >= 2 && !strcmp(verb, "battery")) return input_command(line, verb);
    if (n == 2 && !strcmp(verb, "injected")) { // injected TAG: A's answer, if any
        auto it = injected.find(inject_bit | uint32_t(strtoul(name, 0, 10)));
        if (it == injected.end()) return "{\"ok\": false, \"error\": \"no such injected request\"}";
        char text[160];
        snprintf(text, sizeof(text), "{\"ok\": true, \"done\": %d, \"result\": %d, \"error\": %u, \"body\": %u}",
                 it->second.done ? 1 : 0, int32_t(it->second.result), it->second.error, it->second.body);
        return text;
    }
    if (n == 3 && !strcmp(verb, "set")) {
        struct {
            const char* name;
            std::atomic<int32_t>* field;
        } fields[] = {{"a_silent", &shared->a_silent},
                      {"a_slow_ms", &shared->a_slow_ms},
                      {"drop_request", &shared->drop_request},
                      {"drop_body", &shared->drop_body},
                      {"cable_pull", &shared->cable_pull},
                      {"stall_replies", &shared->stall_replies},
                      {"cut_after", &shared->cut_after},
                      {"hold_after", &shared->hold_after},
                      {"fail_write", &shared->fail_write},
                      {"vanish_marker", &shared->vanish_marker},
                      {"fail_mount", &shared->fail_mount},
                      {"otp_fail", &shared->otp_fail},
                      {"hold_clock", &shared->hold_clock},
                      {"hand_over_halt", &shared->hand_over_halt},
                      {"hand_over_fault", &shared->hand_over_fault},
                      {"fail_select", &shared->fail_select},
                      {"statfs_override", &shared->statfs_override},
                      {"statfs_block_bytes", &shared->statfs_block_bytes},
                      {"statfs_free_blocks", &shared->statfs_free_blocks},
                      {"fail_unmount", &shared->fail_unmount},
                      {"fail_write_open", &shared->fail_write_open},
                      {"fail_boot_read", &shared->fail_boot_read},
                      {"wrong_boot_read", &shared->wrong_boot_read},
                      {"full_path", &shared->full_path},
                      {"a_boot_ms", &shared->a_boot_ms},
                      {"a_stall_now", &shared->a_stall_now},
                      {"b_queue", &shared->b_queue},
                      {"cut_body", &shared->cut_body},
                      {"unmount_ms", &shared->unmount_ms},
                      {"rw_mount_ms", &shared->rw_mount_ms},
                      {"scan_ms", &shared->scan_ms},
                      {"needs_repair", &shared->needs_repair},
                      {"no_checkpoint", &shared->no_checkpoint},
                      {"rename_fault", &shared->rename_fault},
                      {"link_fault", &shared->link_fault},
                      {"link_fault_kind", &shared->link_fault_kind},
                      {"boot_fault", &shared->boot_fault},
                      {"read_fault", &shared->read_fault},
                      {"read_fault_kind", &shared->read_fault_kind},
                      {"write_flip", &shared->write_flip},
                      {"fail_dlc_list", &shared->fail_dlc_list},
                      {"rename_fault_kind", &shared->rename_fault_kind},
                      {"log_open_passes", &shared->log_open_passes},
                      {"ask", &shared->ask},
                      {"ble_flush_fail", &shared->ble_flush_fail},
                      {"ble_flush_fault", &shared->ble_flush_fault},
                      {"ble_loss", &shared->ble_loss},
                      {"ble_store_cut", &shared->ble_store_cut},
                      {"ble_store_fail", &shared->ble_store_fail},
                      {"ble_off_at", &shared->ble_off_at},
                      {"ble_store_hold", &shared->ble_store_hold},
                      {"ble_delay_ms", &shared->ble_delay_ms},
                      {"emmc_probe", &shared->emmc_probe},
                      {"emmc_status", &shared->emmc_status},
                      {"emmc_keys", &shared->emmc_keys},
                      {"ble_trial", &shared->ble_trial},
                      {"ble_fresh", &shared->ble_fresh}, // 2: the sender's new chip has 1.0.2
                      {"ble_target", &shared->ble_target}, // 1, 2: the page's version changes as the hold ends
                      {"display_hangs", &shared->display_hangs},
                      {"ble_fault", &shared->ble_fault},
                      {"ble_cut", &shared->ble_cut},
                      {"battery_turns", &shared->battery_turns}};
        for (auto& f : fields)
            if (!strcmp(f.name, name)) {
                *f.field = int32_t(value);
                return "{\"ok\": true}";
            }
        if (!strcmp(name, "space")) {
            shared->space = value;
            return "{\"ok\": true}";
        }
    }
    return "{\"ok\": false, \"error\": \"unknown command\"}";
}
