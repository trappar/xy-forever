#include <cstring>
#include <stdexcept>
#include <vector>
#include <nanobind/nanobind.h>
#include "native/aes.hpp"

namespace nb = nanobind;

void bind_aes(nb::module_ m) {
    // AES-256 decrypt of one block; raises when a cipher not yet keyed decrypts, or an erased one still does.
    m.def("decrypt", [](nb::bytes key, nb::bytes input) {
        if (key.size() != 32 || input.size() != 16) throw nb::value_error("key: 32 bytes, input: 16");
        const unsigned char* in = static_cast<const unsigned char*>(input.data());
        unsigned char output[16] = {};
        xyf_core::crypto::Aes256 aes;
        if (aes.decrypt(in, output)) throw std::runtime_error("decrypted before a key");
        if (!aes.initialize(static_cast<const unsigned char*>(key.data())) || !aes.decrypt(in, output))
            throw std::runtime_error("decrypt failed");
        nb::bytes plain(reinterpret_cast<const char*>(output), 16);
        aes.erase();
        if (aes.decrypt(in, output)) throw std::runtime_error("decrypted after erase");
        return plain;
    });
    // CBC in code: the first blocks of data in one call, the rest in another.
    m.def("decrypt_cbc", [](nb::bytes key, nb::bytes iv, nb::bytes data, unsigned first) {
        const size_t blocks = data.size() / 16;
        if (key.size() != 32 || iv.size() != 16 || data.size() % 16 || first > blocks)
            throw nb::value_error("key: 32 bytes, iv: 16, data: whole blocks");
        std::vector<uint32_t> words(data.size() / 4 + 1);
        unsigned char chain[16], *const at = reinterpret_cast<unsigned char*>(words.data());
        std::memcpy(at, data.c_str(), data.size());
        std::memcpy(chain, iv.c_str(), 16);
        xyf_core::crypto::Aes256 aes;
        if (!aes.initialize(reinterpret_cast<const unsigned char*>(key.c_str())) ||
            !aes.decrypt_cbc(chain, at, first) || !aes.decrypt_cbc(chain, at + 16 * first, unsigned(blocks - first)))
            throw std::runtime_error("decrypt failed");
        return nb::bytes(reinterpret_cast<const char*>(at), data.size());
    });
}
