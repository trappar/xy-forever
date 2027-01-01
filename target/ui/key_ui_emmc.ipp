// B only. Included in key_ui.cpp and the simulator's equivalent inside key_ui.
// No USB stack is started. A stale or injected key never completes the question.
static __attribute__((noinline)) uint32_t prompt_ms() {
    uint32_t low, high;
    XYF_CYCLES(low, high);
    return xyf::clock::ms_from_cycles(low, high);
}
__attribute__((noinline)) bool emmc_confirm() {
    namespace es = xyf::emmc_status;
    if (emmc_question.phase != es::idle) return false;
    emmc_question.phase = es::clearing;
#if !defined(XYF_SIM)
    Result& r = result;
    r.role = byte(role_byte);
    read_snapshot(r);
    if (!menu_opens(r) || !display_checked()) return false;
    set_key_callback(on_key);
#endif
    const uint32_t start = prompt_ms();
    uint32_t shown_ms = 0;
    bool release_page = false;
    for (uint32_t polls = 0; polls != 2500; ++polls) {
        poll_keys();
        const uint32_t t = prompt_ms();
        if (t - start >= 7500 || (shown_ms && t - shown_ms >= 5000) || emmc_question.phase == es::cancelled) break;
        if (emmc_question.phase == es::confirmed) break;
        if (emmc_question.phase == es::clearing && t - start >= 2500) break;
        if (emmc_question.phase == es::clearing && (!release_page || (t - start >= 500 && !emmc_question.held))) {
#if !defined(XYF_SIM)
            if (!byte(psoc_open)) break;
            if (!byte(psoc_greeted)) {
                delay_us(5000);
                continue;
            }
            const uint32_t frames = r.presents;
#endif
            emmc_result(release_page ? 0 : 4, nullptr);
#if !defined(XYF_SIM)
            if (r.presents == frames || !dma_idle(200)) break;
#endif
            // Drain again after DMA. A key already in the queue cannot answer either page.
            poll_keys();
            if (emmc_question.phase != es::clearing) break;
            if (!release_page) {
                release_page = true;
                emmc_question.held = 3; // require real releases of both startup keys after display
                continue;
            }
            if (emmc_question.held) break;
            shown_ms = prompt_ms();
            emmc_question.phase = es::asking;
        }
#if defined(XYF_SIM)
        xyf_sim::idle_pause(xyf_sim::device_cycles() + 2000000u, true);
#else
        delay_us(5000);
#endif
    }
#if !defined(XYF_SIM)
    set_key_callback(nullptr);
    if (!byte(psoc_open) || !byte(psoc_greeted)) return false;
#endif
    const uint32_t end = prompt_ms();
    return emmc_question.phase == es::confirmed && shown_ms && end - shown_ms < 5000 && end - start < 7500;
}
