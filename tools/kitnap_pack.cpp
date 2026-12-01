// Encrypts an AI model for shipping: kitnap_pack <model.onnx> <model.kitnap>
// The key is this build's (ModelKey.h, made by cmake/KitnapAI.cmake); see ModelCipher.h for the
// format. Before encrypting, the cipher is checked against the ChaCha20 test vector in RFC 8439.
//
// kitnap_pack --check <model.kitnap> decrypts a packed model in memory and says whether it opens
// with this build's key.

#include "separation/ModelCipher.h"
#include "ModelKey.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace
{
namespace mc = kitnap::modelcipher;

bool cipherWorks()
{
    // RFC 8439, section 2.4.2.
    uint8_t key[32], nonce[12] = { 0, 0, 0, 0, 0, 0, 0, 0x4a, 0, 0, 0, 0 };
    for (int i = 0; i < 32; ++i)
        key[i] = (uint8_t) i;
    std::string text = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, "
                       "sunscreen would be it.";
    std::vector<uint8_t> data (text.begin(), text.end());
    mc::xorStream (key, nonce, 1, data.data(), data.size());
    const uint8_t start[] = { 0x6e, 0x2e, 0x35, 0x9a, 0x25, 0x68, 0xf9, 0x80, 0x41, 0xba, 0x07, 0x28, 0xdd, 0x0d, 0x69, 0x81 };
    const uint8_t end[] = { 0x87, 0x4d };
    return data.size() == 114 && std::equal (std::begin (start), std::end (start), data.begin())
        && std::equal (std::begin (end), std::end (end), data.end() - 2);
}

int check (const char* path)
{
    std::ifstream in (path, std::ios::binary);
    std::vector<uint8_t> data ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    uint8_t key[32];
    kitnap::modelkey::get (key);
    size_t size = 0;
    if (! mc::decrypt (data.data(), data.size(), key, size))
    {
        std::cerr << path << " doesn't open with this build's key\n";
        return 1;
    }
    std::cout << path << ": " << size << " bytes, opens with this build's key\n";
    return 0;
}
} // namespace

int main (int argc, char** argv)
{
    if (! cipherWorks())
    {
        std::cerr << "kitnap_pack: ChaCha20 doesn't match RFC 8439\n";
        return 2;
    }
    if (argc == 3 && std::string (argv[1]) == "--check")
        return check (argv[2]);
    if (argc != 3)
    {
        std::cerr << "Usage: kitnap_pack <model.onnx> <model.kitnap> | kitnap_pack --check <model.kitnap>\n";
        return 2;
    }

    std::ifstream in (argv[1], std::ios::binary | std::ios::ate);
    if (! in)
    {
        std::cerr << "kitnap_pack: can't read " << argv[1] << "\n";
        return 1;
    }
    const auto size = (uint64_t) in.tellg();
    in.seekg (0);

    uint8_t key[32], nonce[12], header[mc::headerSize];
    kitnap::modelkey::get (key);
    std::random_device random;
    for (auto& b : nonce)
        b = (uint8_t) random();
    mc::writeHeader (header, key, nonce, size);

    const std::string partial = std::string (argv[2]) + ".part";
    {
        std::ofstream out (partial, std::ios::binary | std::ios::trunc);
        out.write ((const char*) header, (std::streamsize) mc::headerSize);
        std::vector<uint8_t> chunk (64 * 65536); // a whole number of ChaCha20 blocks
        uint64_t done = 0;
        while (done < size)
        {
            const auto n = (size_t) std::min<uint64_t> (chunk.size(), size - done);
            in.read ((char*) chunk.data(), (std::streamsize) n);
            if ((size_t) in.gcount() != n)
            {
                std::cerr << "kitnap_pack: reading " << argv[1] << " failed\n";
                return 1;
            }
            mc::xorStream (key, nonce, (uint32_t) (1 + done / 64), chunk.data(), n);
            out.write ((const char*) chunk.data(), (std::streamsize) n);
            done += n;
        }
        if (! out)
        {
            std::cerr << "kitnap_pack: writing " << partial << " failed\n";
            return 1;
        }
    }
    std::remove (argv[2]);
    if (std::rename (partial.c_str(), argv[2]) != 0)
    {
        std::cerr << "kitnap_pack: can't write " << argv[2] << "\n";
        return 1;
    }
    return check (argv[2]);
}
