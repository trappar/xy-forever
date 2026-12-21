// target/records/menu_log.hpp: the menu log's lines, repeats, wrap, load (the boot number, a cut line) and the file.
#include "doctest.h"
#include "records/menu_log.hpp"
#include <stdio.h>
#include <string>
using namespace xyf::menu_log;

static Log& fresh() {
    static Log l;
    begin(l);
    return l;
}
static void line(Log& l, uint32_t ms, const char* a, const char* b = "") {
    const char* parts[2] = {a, b};
    add(l, ms, parts, 2);
}
static std::string lines(const Log& l) { return std::string(l.lines, l.n); }

TEST_CASE("menu log lines: time, parts, cleaning") {
    Log& l = fresh();
    line(l, 42, "boot: the menu:", "PLAY held");
    line(l, 12345, "caf\xc3\xa9\n", " ");   // not ASCII: '?'; " " alone: no part
    line(l, 1, "", "");                     // nothing: no line
    CHECK(lines(l) == "0.042 boot: the menu: | PLAY held\n12.345 caf???\n");
    std::string longest(400, 'x');
    line(l, 1000, longest.c_str());
    CHECK(lines(l).substr(lines(l).rfind("1.000 ")) == "1.000 " + std::string(text_max, 'x') + "\n");
}

TEST_CASE("menu log repeats: once per text and 30 s, digits ignored") {
    Log& l = fresh();
    CHECK(!repeated(l, key_of("Installing 1/20"), 1000));
    CHECK(repeated(l, key_of("Installing 7/20"), 5000));
    CHECK(!repeated(l, key_of("Install FAILED."), 5000));
    CHECK(!repeated(l, key_of("Installing 9/20"), 31000));
}

TEST_CASE("menu log wrap: the oldest lines go, offsets stay") {
    Log& l = fresh();
    uint32_t total = 0;
    for (uint32_t i = 0; i != 2000; ++i) {
        char text[32];
        snprintf(text, sizeof(text), "line %u", i);
        line(l, i, text);
        total += uint32_t(snprintf(text, sizeof(text), "%u.%03u line %u\n", i / 1000, i % 1000, i));
    }
    CHECK(end(l) == total);
    CHECK(l.n <= lines_max);
    CHECK(l.dropped > 0);
    CHECK(l.lines[l.n - 1] == '\n');
    CHECK(lines(l).find("1.999 line 1999\n") != std::string::npos);
    char out[64];
    uint32_t at = 0;
    CHECK(read(l, 0, out, sizeof(out), at) == sizeof(out));
    CHECK(at == l.base);                    // older than held: from the oldest held
    CHECK(read(l, end(l) + 5, out, sizeof(out), at) == 0);
    CHECK(at == end(l));
}

TEST_CASE("menu log load and file: boot numbers, a cut last line, the size bound") {
    Log& l = fresh();
    const char file[] = "b6 1.000 old\nb7 0.010 start\nb7 2.000 cut sho";   // a cut mid-write
    CHECK(load(l, file, sizeof(file) - 1) == 8);
    line(l, 5, "start: XY Forever");
    uint32_t n = assemble(l);
    CHECK(std::string(l.out, n) == "b6 1.000 old\nb7 0.010 start\nb8 0.005 start: XY Forever\n");
    l.durable = end(l);
    CHECK(load(fresh(), "garbage\n", 8) == 1);                                    // no number: boot 1
    Log& big = fresh();
    std::string old;
    for (uint32_t i = 0; i != 1000; ++i) old += "b3 1.000 an earlier line number " + std::to_string(i) + "\n";
    CHECK(load(big, old.data(), uint32_t(old.size())) == 4);
    CHECK(big.old_n <= file_max);
    CHECK((big.old_n == 0 || big.old[big.old_n - 1] == '\n'));
    for (uint32_t i = 0; i != 300; ++i) line(big, i, "this boot's line");
    n = assemble(big);
    CHECK(n <= file_max);
    const std::string text(big.out, n);
    CHECK(text.substr(text.size() - 26) == "b4 0.299 this boot's line\n");
    CHECK(text.find("b3 ") == 0);                                                // whole lines, oldest kept first
    CHECK(text.find("b4 0.000 this boot's line\n") != std::string::npos);
}
