// Included by runtime.cpp inside its board namespace.
int outstanding_count() {
    int n = 0;
    for (auto& o : shared->outstanding) n += o.tag.load() != 0;
    return n;
}
std::string status_json() {
    char text[2304], clock[640];
    snprintf(
        clock, sizeof(clock),
        "\"held\": %d, \"steps\": %u, \"work\": [%u, %u], \"idle\": [%d, %d], \"pids\": [%d, %d], \"pid\": %d, \"watched_reads\": [%u, %u, %u, %u]",
        shared->usb_held.load(), shared->steps.load(), shared->work[0].load(), shared->work[1].load(),
        shared->idle_work[0] == shared->work[0] && shared->idle_steps[0] == shared->steps,
        shared->idle_work[1] == shared->work[1] && shared->idle_steps[1] == shared->steps, procs[0].pid, procs[1].pid,
        getpid(), shared->watched_reads[0].load(), shared->watched_reads[1].load(), shared->watched_reads[2].load(),
        shared->watched_reads[3].load());
    snprintf(
        text, sizeof(text),
        "{\"a\": \"%s\", \"b\": \"%s\", \"a_boots\": %d, \"b_boots\": %d, \"power_ons\": %d, \"listening\": %d, "
        "\"storage_ops\": %d, \"cuts\": %d, \"hold_after\": %d, \"a_silent\": %d, \"a_slow_ms\": %d, \"drop_request\": %d, "
        "\"drop_body\": %d, \"cable_pull\": %d, \"cut_after\": %d, \"fail_write\": %d, \"space\": %lld, "
        "\"partition\": %d, \"boot_writes\": %d, \"rw_open\": %d, \"unclean_mounts\": %d, "
        "\"to_a\": %u, \"otp_fields\": %d, \"otp_fail\": %d, \"otp_reads\": %d, "
        "\"a_bootloader\": %d, \"clock_ms\": %lld, "
        "\"b_sent_ms\": %lld, \"outstanding\": %d, \"a_delayed\": %zu, \"port\": %d, "
        "\"b_queue\": %d, \"b_queued\": %d, \"cut_body\": %d, "
        "\"b_waits_a\": %d, \"rw_mounts\": %d, \"object_stats\": %d, \"blob_loads\": %d, \"blob_steps\": %d, \"folder_reads\": %d, "
        "\"stage2_opens\": %d, \"stage2_calls\": %d, \"a_silenced\": %d, \"b_clock_reads\": %u, \"needs_repair\": %d, \"led\": %d, \"rw_at_reset\": %d, %s}",
        procs[0].state.c_str(), procs[1].state.c_str(), procs[0].boots, procs[1].boots, power_ons,
        shared->b_listening.load(), shared->storage_ops.load(), shared->cuts.load(), shared->hold_after.load(),
        shared->a_silent.load(), shared->a_slow_ms.load(), shared->drop_request.load(), shared->drop_body.load(),
        shared->cable_pull.load(), shared->cut_after.load(), shared->fail_write.load(), (long long)shared->space.load(),
        shared->partition.load(), shared->boot_writes.load(), shared->rw_open.load(), shared->unclean_mounts.load(),
        shared->relayed[0].load(), otp_fields(), shared->otp_fail.load(), shared->otp_reads.load(),
        shared->in_bootloader[0].load(), (long long)board_ms(), (long long)shared->b_sent_ms.load(),
        outstanding_count(), to_a.size(), shared->port, shared->b_queue.load(), shared->b_queued.load(),
        shared->cut_body.load(), shared->b_waits_a.load(), shared->rw_mounts.load(), shared->object_stats.load(),
        shared->blob_loads.load(), shared->blob_steps.load(), shared->folder_reads.load(), shared->stage2_opens.load(),
        shared->stage2_calls.load(), shared->a_silenced.load(), shared->clock_reads[1].load(),
        shared->needs_repair.load(), shared->led.load(), shared->rw_at_reset.load(), clock);
    return text;
}
