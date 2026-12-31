// SPDX-License-Identifier: GPL-2.0-or-later
// What source/extract.cpp takes of libnx, for its test on a PC (preview/nsp_scan_test.cpp): AES, by the game loader's own test's
// (loader/tests/nsp_pc.h, through aes_pc.c), and SHA-256; no game card slot (nothing the test runs asks for one).
#pragma once
#include <cstddef>
#include <cstdint>

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s64 = std::int64_t;
using Result = u32;
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)

extern "C" {
struct Aes128Context { u8 k[11][16]; };
struct Aes128XtsContext { Aes128Context a, b; u8 tw[16]; };
struct Aes128CtrContext { Aes128Context a; u8 c[16]; };
void pc_aes(Aes128Context* c, const void* key);
void pc_aes_block(const Aes128Context* c, void* out, const void* in);
void pc_xts(Aes128XtsContext* c, const void* key, const void* tweak);
void pc_xts_sector(Aes128XtsContext* c, u64 sector);
void pc_xts_decrypt(Aes128XtsContext* c, void* out, const void* in, std::size_t n);
void pc_ctr(Aes128CtrContext* c, const void* key, const void* ctr);
void pc_ctr_crypt(Aes128CtrContext* c, void* out, const void* in, std::size_t n);
}
inline void aes128ContextCreate(Aes128Context* c, const void* key, bool) { pc_aes(c, key); }
inline void aes128DecryptBlock(const Aes128Context* c, void* out, const void* in) { pc_aes_block(c, out, in); }
inline void aes128XtsContextCreate(Aes128XtsContext* c, const void* key, const void* tweak, bool) { pc_xts(c, key, tweak); }
inline void aes128XtsContextResetSector(Aes128XtsContext* c, u64 sector, bool) { pc_xts_sector(c, sector); }
inline void aes128XtsDecrypt(Aes128XtsContext* c, void* out, const void* in, std::size_t n) { pc_xts_decrypt(c, out, in, n); }
inline void aes128CtrContextCreate(Aes128CtrContext* c, const void* key, const void* ctr) { pc_ctr(c, key, ctr); }
inline void aes128CtrCrypt(Aes128CtrContext* c, void* out, const void* in, std::size_t n) { pc_ctr_crypt(c, out, in, n); }

struct Sha256Context { u32 h[8]; u64 size; u8 block[64]; };
inline void pc_sha256_block(u32* h, const u8* p) {
    static const u32 k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    const auto r = [](u32 v, int n) { return v >> n | v << (32 - n); };
    u32 w[64], s[8];
    for (int i = 0; i < 16; ++i) w[i] = static_cast<u32>(p[4 * i]) << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; ++i) w[i] = w[i - 16] + (r(w[i - 15], 7) ^ r(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (r(w[i - 2], 17) ^ r(w[i - 2], 19) ^ w[i - 2] >> 10);
    for (int i = 0; i < 8; ++i) s[i] = h[i];
    for (int i = 0; i < 64; ++i) {
        const u32 a = s[7] + (r(s[4], 6) ^ r(s[4], 11) ^ r(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
        const u32 b = (r(s[0], 2) ^ r(s[0], 13) ^ r(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        for (int n = 7; n; --n) s[n] = s[n - 1];
        s[4] += a, s[0] = a + b;
    }
    for (int i = 0; i < 8; ++i) h[i] += s[i];
}
inline void sha256ContextCreate(Sha256Context* c) {
    *c = {{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}, 0, {}};
}
inline void sha256ContextUpdate(Sha256Context* c, const void* data, std::size_t n) {
    for (const u8* p = static_cast<const u8*>(data); n; --n) {
        c->block[c->size++ % 64] = *p++;
        if (c->size % 64 == 0) pc_sha256_block(c->h, c->block);
    }
}
inline void sha256ContextGetHash(Sha256Context* c, void* out) {
    const u64 bits = c->size * 8;
    const u8 one = 0x80, zero = 0;
    sha256ContextUpdate(c, &one, 1);
    while (c->size % 64 != 56) sha256ContextUpdate(c, &zero, 1);
    u8 end[8];
    for (int i = 0; i < 8; ++i) end[i] = static_cast<u8>(bits >> (56 - 8 * i));
    sha256ContextUpdate(c, end, 8);
    for (int i = 0; i < 32; ++i) static_cast<u8*>(out)[i] = static_cast<u8>(c->h[i / 4] >> (24 - 8 * (i % 4)));
}

// (no game card slot, and no card file system of the console's: each says it failed)
struct Service {};
struct FsStorage { Service s; };
struct FsFileSystem {};
struct FsDeviceOperator {};
struct FsGameCardHandle { u32 value; };
enum { FsGameCardPartition_Secure = 2, FsCreateOption_BigFile = 1, Module_Libnx = 345, LibnxError_NotFound = 2 };
#define MAKERESULT(module, description) ((module) | (description) << 9)
#define R_MODULE(rc) ((rc) & 0x1FF)
#define R_DESCRIPTION(rc) ((rc) >> 9 & 0x1FFF)
#define serviceDispatchIn(...) (static_cast<void>(in), static_cast<void>(out), 1u)
inline Result fsOpenDeviceOperator(FsDeviceOperator*) { return 1; }
inline Result fsDeviceOperatorIsGameCardInserted(FsDeviceOperator*, bool*) { return 1; }
inline Result fsDeviceOperatorGetGameCardHandle(FsDeviceOperator*, FsGameCardHandle*) { return 1; }
inline Result fsOpenGameCardFileSystem(FsFileSystem*, const FsGameCardHandle*, int) { return 1; }
inline Result fsStorageGetSize(FsStorage*, s64*) { return 1; }
inline Result fsStorageRead(FsStorage*, s64, void*, u64) { return 1; }
inline void fsStorageClose(FsStorage*) {}
inline void fsFsClose(FsFileSystem*) {}
inline void fsDeviceOperatorClose(FsDeviceOperator*) {}
inline FsFileSystem* fsdevGetDeviceFileSystem(const char*) { return nullptr; }
inline Result fsFsCreateFile(FsFileSystem*, const char*, s64, u32) { return 1; }
