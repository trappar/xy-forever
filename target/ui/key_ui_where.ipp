// Part of key_ui.cpp and of the simulator's B menu (host/sim/key_ui.cpp): B's where codes (where.hpp, key_ui.hpp
// Where), included in place (in the anonymous namespace; the public functions at the end leave it and come back).
// One word (where.hpp). where_screen: the menu has the screen and its present works, from crash_on to crash_off
// (key_ui_crash.ipp): the span in which a wait may draw (key_ui_menu.ipp job_frame).
volatile uint32_t where_word_now XYF_DATA = 0;
volatile uint32_t where_screen XYF_DATA = 0;
}
namespace xy_forever { namespace key_ui {
uint32_t where_enter(uint32_t code) {
    const uint32_t before = where_word_now;
    where_word_now = xyf::where::entered(code);
    return before;
}
uint32_t where_clock() { return cycles_div1024(); }
void where_leave(uint32_t before, uint32_t since) {
    const uint32_t code = xyf::where::current(where_word_now), ms = ms_since(since);
    where_word_now = xyf::where::current(before) | (where_word_now & 0xffff0000u);
    if (ms > xyf::where::long_ms && !in_interrupt()) xy_forever::usb_menu::menu_log_waited(code, ms);
}
}}
namespace {
