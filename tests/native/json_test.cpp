// native/json.hpp under the sanitizers: every prefix of each shared fixture (tests/native-json.json), read as a
// package record and a configuration, and each byte of it with its top bit flipped, never reads out of bounds nor
// changes the source.
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "doctest.h"
#include "json.hpp"
#include "records/package_record.hpp"

namespace {

namespace j = xyf_core::json;

void read(const char* raw, unsigned length, bool config) {
    static j::Workspace workspace;
    static xyf::package_record::Workspace package;
    j::ConfigRecord record;
    if (config) j::config_read(j::parse(raw, length, workspace, j::config_schema), record);
    else xyf::package_record::parse(raw, length, package);
}

// The "source" strings of the fixture file (JSON string escapes decoded; \u only below 0x80, as the file uses).
std::vector<std::string> fixture_sources() {
    std::string path = __FILE__;
    path = path.substr(0, path.rfind('/')) + "/../native-json.json";
    std::string text;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char chunk[4096];
        for (size_t n; (n = std::fread(chunk, 1, sizeof chunk, f)) > 0;) text.append(chunk, n);
        std::fclose(f);
    }
    std::vector<std::string> sources;
    const std::string key = "\"source\": \"";
    for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at)) {
        std::string value;
        for (at += key.size(); at < text.size() && text[at] != '"'; ++at) {
            char c = text[at];
            if (c == '\\') {
                c = text[++at];
                if (c == 'n') c = '\n';
                else if (c == 't') c = '\t';
                else if (c == 'u') {
                    const unsigned code = static_cast<unsigned>(std::stoul(text.substr(at + 1, 4), nullptr, 16));
                    REQUIRE(code < 0x80);
                    c = static_cast<char>(code);
                    at += 4;
                }
            }
            value += c;
        }
        sources.push_back(value);
    }
    return sources;
}

}  // namespace

TEST_CASE("json: truncated and mutated fixtures stay in bounds and leave the source unchanged") {
    const std::vector<std::string> sources = fixture_sources();
    REQUIRE(sources.size() >= 20);
    for (const std::string& source : sources) {
        CAPTURE(source);
        REQUIRE(source.size() <= j::document_bytes);
        std::vector<char> raw(source.begin(), source.end());
        const unsigned bytes = static_cast<unsigned>(raw.size());
        for (unsigned n = 0; n <= bytes; ++n) {
            // Each prefix in a buffer of exactly its size, so ASan sees a read past it.
            std::unique_ptr<char[]> prefix(new char[n ? n : 1]);
            std::memcpy(prefix.get(), raw.data(), n);
            for (int config = 0; config != 2; ++config) read(prefix.get(), n, config != 0);
            CHECK(std::memcmp(prefix.get(), raw.data(), n) == 0);
        }
        for (unsigned n = 0; n != bytes; ++n) {
            raw[n] ^= char(0x80);
            read(raw.data(), bytes, false);
            raw[n] ^= char(0x80);
            CHECK(std::memcmp(raw.data(), source.data(), bytes) == 0);
        }
    }
}

TEST_CASE("json: config_document writes the packs and the delete marks; config_read reads them back (#290, #413)") {
    static char out[1024];
    static j::Workspace workspace;
    const char lines[] = "format=1\nbase=opxy-121\npacks:opxy-125=old\npacks=snaps,opxy_content_dc_1_0_0.tfw\n"
                         "deleted=old pack\nmods=\n"; // a packs:<base>= line of before: skipped
    const j::Config c = {"opxy-121", "", "", false, false, false, "", nullptr, lines, "old pack\nmods=\n", "theirs\n"};
    uint32_t bytes = 0;
    REQUIRE(j::config_document(c, out, sizeof out, bytes) == j::ok);
    CHECK(std::string(out, bytes) ==
          "{\"schema\":\"xy-forever.config\",\"schema_version\":1,\"desired\":{\"base\":\"opxy-121\",\"profile\":\"\","
          "\"generation\":\"\",\"memory\":\"standard\",\"unverified\":false,\"mods\":[],\"packs\":"
          "[\"snaps\",\"opxy_content_dc_1_0_0.tfw\"],\"deleted\":[\"old pack\"],\"off\":[\"theirs\"]},"
          "\"built\":null}\n");
    j::ConfigRecord record = {};
    REQUIRE(j::config_read(j::parse(out, bytes, workspace, j::config_schema), record) == j::ok);
    CHECK(std::string(record.base) == "opxy-121");
    const auto names = [](const json_t* list) {
        std::string joined;
        for (const json_t* p = list ? list->u.c.child : nullptr; p; p = p->sibling)
            joined += (joined.empty() ? "" : ",") + std::string(p->u.value);
        return joined;
    };
    CHECK(names(record.packs) == "snaps,opxy_content_dc_1_0_0.tfw");
    CHECK(names(record.deleted) == "old pack");
    CHECK(names(record.off) == "theirs");
    const j::Config bad = {"opxy-121", "", "", false, false, false, "", nullptr, "packs=a/b\n", "", ""};
    CHECK(j::config_document(bad, out, sizeof out, bytes) == j::value);
    const j::Config none = {"opxy-121", "", "", false, false, false, "", nullptr, nullptr, nullptr, nullptr};
    REQUIRE(j::config_document(none, out, sizeof out, bytes) == j::ok);
    CHECK(std::string(out, bytes).find("packs") == std::string::npos);
    REQUIRE(j::config_read(j::parse(out, bytes, workspace, j::config_schema), record) == j::ok);
    CHECK((record.packs == nullptr && record.deleted == nullptr && record.off == nullptr));
}
