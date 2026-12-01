#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

// The AI models ship encrypted (".kitnap" files), so they can't simply be copied out of the install
// and used elsewhere: KITNAP decrypts them in memory when it loads them, and the decrypted model
// never touches the disk. Each build has its own random key, built into the plugin (ModelKey.h,
// made by cmake/KitnapAI.cmake), and tools/kitnap_pack.cpp encrypts the models with it while
// building. Like any protection that ships its key, it stops copying, not a determined reverse
// engineer.
//
// The cipher is ChaCha20 (RFC 8439). A .kitnap file is:
//   "KITNAPM1" | 12-byte nonce | model size (64-bit little-endian) | 32 check bytes | encrypted model
// The check bytes are 32 zeros encrypted with block 0, so a wrong key shows up straight away; the
// model itself is encrypted from block 1.
namespace kitnap::modelcipher
{
constexpr char magic[8] = { 'K', 'I', 'T', 'N', 'A', 'P', 'M', '1' };
constexpr size_t nonceSize = 12, checkSize = 32;
constexpr size_t headerSize = sizeof (magic) + nonceSize + 8 + checkSize;

namespace detail
{
inline uint32_t load32 (const uint8_t* p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

inline uint32_t rotl (uint32_t v, int c) { return (v << c) | (v >> (32 - c)); }

inline void quarterRound (uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d)
{
    a += b; d ^= a; d = rotl (d, 16);
    c += d; b ^= c; b = rotl (b, 12);
    a += b; d ^= a; d = rotl (d, 8);
    c += d; b ^= c; b = rotl (b, 7);
}

inline void block (const uint32_t in[16], uint8_t out[64])
{
    uint32_t x[16];
    std::memcpy (x, in, sizeof (x));
    for (int i = 0; i < 10; ++i)
    {
        quarterRound (x[0], x[4], x[8], x[12]);
        quarterRound (x[1], x[5], x[9], x[13]);
        quarterRound (x[2], x[6], x[10], x[14]);
        quarterRound (x[3], x[7], x[11], x[15]);
        quarterRound (x[0], x[5], x[10], x[15]);
        quarterRound (x[1], x[6], x[11], x[12]);
        quarterRound (x[2], x[7], x[8], x[13]);
        quarterRound (x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; ++i)
    {
        const uint32_t v = x[i] + in[i];
        out[4 * i] = (uint8_t) v;
        out[4 * i + 1] = (uint8_t) (v >> 8);
        out[4 * i + 2] = (uint8_t) (v >> 16);
        out[4 * i + 3] = (uint8_t) (v >> 24);
    }
}
} // namespace detail

// XORs `size` bytes with the ChaCha20 key stream, starting at block `counter`. Encrypts and
// decrypts alike.
inline void xorStream (const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t* data, size_t size)
{
    using detail::load32;
    uint32_t state[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574,
                           load32 (key), load32 (key + 4), load32 (key + 8), load32 (key + 12),
                           load32 (key + 16), load32 (key + 20), load32 (key + 24), load32 (key + 28),
                           counter, load32 (nonce), load32 (nonce + 4), load32 (nonce + 8) };
    uint8_t stream[64];
    for (size_t offset = 0; offset < size; offset += 64)
    {
        detail::block (state, stream);
        const size_t n = std::min<size_t> (64, size - offset);
        for (size_t i = 0; i < n; ++i)
            data[offset + i] ^= stream[i];
        ++state[12];
    }
}

inline bool isEncrypted (const uint8_t* data, size_t size)
{
    return size >= headerSize && std::memcmp (data, magic, sizeof (magic)) == 0;
}

// The header for a model of `modelSize` bytes encrypted with `key` and `nonce`.
inline void writeHeader (uint8_t header[headerSize], const uint8_t key[32], const uint8_t nonce[12], uint64_t modelSize)
{
    std::memcpy (header, magic, sizeof (magic));
    std::memcpy (header + sizeof (magic), nonce, nonceSize);
    for (size_t i = 0; i < 8; ++i)
        header[sizeof (magic) + nonceSize + i] = (uint8_t) (modelSize >> (8 * i));
    uint8_t* check = header + headerSize - checkSize;
    std::memset (check, 0, checkSize);
    xorStream (key, nonce, 0, check, checkSize);
}

// Decrypts a whole .kitnap file in place. On success the model is the `modelSize` bytes at
// data + headerSize. Fails when it isn't a .kitnap file, is cut short, or was made with another key.
inline bool decrypt (uint8_t* data, size_t size, const uint8_t key[32], size_t& modelSize)
{
    if (! isEncrypted (data, size))
        return false;
    const uint8_t* nonce = data + sizeof (magic);
    uint64_t length = 0;
    for (size_t i = 0; i < 8; ++i)
        length |= (uint64_t) data[sizeof (magic) + nonceSize + i] << (8 * i);
    if (length != size - headerSize)
        return false;

    uint8_t check[checkSize];
    std::memcpy (check, data + headerSize - checkSize, checkSize);
    xorStream (key, nonce, 0, check, checkSize);
    for (auto b : check)
        if (b != 0)
            return false;

    xorStream (key, nonce, 1, data + headerSize, (size_t) length);
    modelSize = (size_t) length;
    return true;
}
} // namespace kitnap::modelcipher
