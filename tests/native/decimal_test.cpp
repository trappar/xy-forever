#include "doctest.h"
#include "platform/decimal.hpp"
#include <string>

TEST_CASE("decimal fields and strings at every change of digit count") {
    auto check = [](uint32_t v) {
        const std::string expected = std::to_string(v);
        char field[] = "...........", text[] = "............";
        CHECK(xyf::decimal_digits(field, v) == expected.size());
        CHECK(std::string(field) == expected + std::string(11 - expected.size(), '.'));
        CHECK(xyf::decimal_text(text, v) == expected.size());
        CHECK(std::string(text) == expected);
        CHECK(text[expected.size() + 1] == '.');
    };
    for (uint32_t power = 1;; power *= 10) {
        check(power - 1);
        check(power);
        check(power + 1);
        if (power == 1000000000u) break;
    }
    check(UINT32_MAX);
}

TEST_CASE("step counts keep the menu log's four-digit limit") {
    char text[10];
    xyf::decimal_steps(text, 2, 12);
    CHECK(std::string(text) == "2/12");
    xyf::decimal_steps(text, 9999, 10000);
    CHECK(std::string(text) == "9999/9999");
    xyf::decimal_steps(text, UINT32_MAX, 0);
    CHECK(std::string(text) == "9999/0");
}
