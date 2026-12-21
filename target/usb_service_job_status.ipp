// Part of usb_service.cpp, included there at this point: not compiled alone.
// JOB_STATUS: u32 job (0: the running or last). Reply: u32 status, then the job_status fields.
void job_status(uint8_t seq, const uint8_t* payload, U32 length) {
    if (package_active) {
        status_only(P::t_job_status, seq, P::s_busy);
        return;
    }
    const U32 want = length == 4 ? P::get32(payload) : 0;
#if defined(XYF_TFW_CHECK)
    if (length == 4 && pack_job_latest()) return pack_job_status(seq, want); // #290: a boot plan's pack step
#endif
#if defined(XYF_CONTENT_SWITCH)
    if (length == 4 && uninstall_owned()) return uninstall_status(seq, want);
    if (length == 4 && job_kind == 2) return config_status(seq, want);
    if (length == 4 && job_kind == 3) return adopt_status(seq, want);
    if (length == 4 && job_kind == 4) return workspace_status(seq, want);
    if (length == 4 && job_kind) return content_status(seq, want);
#endif
    uint8_t* p = files;
    const U32 code = length != 4 ? P::s_bad_request : P::s_not_found; // no job runs or ran
    P::put32(p, code);
    result.last_status = code;
    send(P::t_job_status, seq, p, 4);
}
// JOB_CANCEL: u32 job (0: the running one). Reply: u32 status, u32 debris (0). A running job is
// repaired, not cancelled: s_state; no job: s_not_found.
void job_cancel(uint8_t seq, const uint8_t* payload, U32 length) {
    if (package_active) {
        status_only(P::t_job_cancel, seq, P::s_state);
        return;
    }
    const U32 want = length == 4 ? P::get32(payload) : 0;
#if defined(XYF_CONTENT_SWITCH)
    if (length == 4 && job_kind) {                                       // a switch is repaired, not cancelled
        const U32 running_id = job_kind == 3 ? aslot().id : job_kind == 4 ? wslot().id : cslot().id;
        const U32 code = want && want != running_id ? P::s_not_found : P::s_state;
        uint8_t p[8];
        P::put32(p, code);
        P::put32(p + 4, 0);
        result.last_status = code;
        send(P::t_job_cancel, seq, p, 8);
        return;
    }
#endif
    const U32 code = length != 4 ? P::s_bad_request : P::s_not_found;
    uint8_t p[8];
    P::put32(p, code);
    P::put32(p + 4, 0);
    result.last_status = code;
    send(P::t_job_cancel, seq, p, 8);
}
