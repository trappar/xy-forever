#include "doctest.h"
#include "ui/frame.hpp"
#include <string>

TEST_CASE("menu labels keep both ends and trim spaces and periods beside the ellipsis") {
    using namespace xyf::ui::font;
    using xyf::ui::ellipsis_text;
    char out[text_bytes];
    for (Face face : {body, small, tiny}) {
        const char* name = "abc...   def";
        CHECK(fit(out, name, face, width(name, face)) == name);
        const std::string shortened = std::string("abc") + ellipsis_text + "ef";
        const int room = width(shortened.c_str(), face);
        CHECK(fit(out, name, face, room) == shortened);
        CHECK(fit(out, name, face, room - 1) == std::string("abc") + ellipsis_text + "f");
        CHECK(fit(out, name, face, 1) == std::string(ellipsis_text));
    }
}
