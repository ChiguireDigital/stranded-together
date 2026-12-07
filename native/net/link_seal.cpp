// Round 48 (M14 G24): AES-256-GCM through Windows CNG for the save channel in UDP mode (link_seal.hpp).
#include "stcoop/link_seal.hpp"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include <cstring>

namespace stcoop::link {

void Aead::Clear() noexcept {
    if (key_) BCryptDestroyKey(static_cast<BCRYPT_KEY_HANDLE>(key_));
    if (alg_) BCryptCloseAlgorithmProvider(static_cast<BCRYPT_ALG_HANDLE>(alg_), 0);
    key_ = nullptr;
    alg_ = nullptr;
}

bool Aead::Init(const std::uint8_t (&key)[kSealKeyBytes]) noexcept {
    Clear();
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0))) return false;
    if (!BCRYPT_SUCCESS(BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                                          static_cast<ULONG>(sizeof(BCRYPT_CHAIN_MODE_GCM)), 0))) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return false;
    }
    BCRYPT_KEY_HANDLE k = nullptr;
    // CNG keeps its own copy of the key (the object buffer is allocated by CNG: pbKeyObject null).
    if (!BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(alg, &k, nullptr, 0, const_cast<PUCHAR>(key), static_cast<ULONG>(kSealKeyBytes), 0))) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return false;
    }
    alg_ = alg;
    key_ = k;
    return true;
}

namespace {
void FillInfo(BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO& info, const std::uint8_t (&nonce)[kSealNonceSize], const void* aad,
              std::size_t aad_size, std::uint8_t* tag) noexcept {
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = const_cast<PUCHAR>(nonce);
    info.cbNonce = static_cast<ULONG>(kSealNonceSize);
    info.pbAuthData = static_cast<PUCHAR>(const_cast<void*>(aad));
    info.cbAuthData = static_cast<ULONG>(aad_size);
    info.pbTag = tag;
    info.cbTag = static_cast<ULONG>(kSealTagSize);
}
}  // namespace

bool Aead::Encrypt(const std::uint8_t (&nonce)[kSealNonceSize], const void* aad, std::size_t aad_size, const std::uint8_t* in,
                   std::size_t n, std::uint8_t* out, std::uint8_t (&tag)[kSealTagSize]) noexcept {
    if (!key_ || (n && (!in || !out))) return false;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    FillInfo(info, nonce, aad, aad_size, tag);
    ULONG done = 0;
    const NTSTATUS st = BCryptEncrypt(static_cast<BCRYPT_KEY_HANDLE>(key_), const_cast<PUCHAR>(in), static_cast<ULONG>(n), &info, nullptr, 0,
                                      out, static_cast<ULONG>(n), &done, 0);
    return BCRYPT_SUCCESS(st) && done == n;
}

bool Aead::Decrypt(const std::uint8_t (&nonce)[kSealNonceSize], const void* aad, std::size_t aad_size, const std::uint8_t* in,
                   std::size_t n, std::uint8_t* out, const std::uint8_t (&tag)[kSealTagSize]) noexcept {
    if (!key_ || (n && (!in || !out))) return false;
    std::uint8_t tag_copy[kSealTagSize];
    std::memcpy(tag_copy, tag, kSealTagSize);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    FillInfo(info, nonce, aad, aad_size, tag_copy);
    ULONG done = 0;
    const NTSTATUS st = BCryptDecrypt(static_cast<BCRYPT_KEY_HANDLE>(key_), const_cast<PUCHAR>(in), static_cast<ULONG>(n), &info, nullptr, 0,
                                      out, static_cast<ULONG>(n), &done, 0);
    if (!BCRYPT_SUCCESS(st) || done != n) {
        if (n && out) SecureZero(out, n);
        return false;
    }
    return true;
}

const char* OpenResultName(OpenResult r) noexcept {
    switch (r) {
    case OpenResult::ok: return "ok";
    case OpenResult::not_started: return "not_started";
    case OpenResult::too_short: return "too_short";
    case OpenResult::too_large: return "too_large";
    case OpenResult::replay: return "replay";
    case OpenResult::bad_tag: return "bad_tag";
    }
    return "?";
}

namespace {
void Nonce(std::uint32_t dir, std::uint64_t counter, std::uint8_t (&out)[kSealNonceSize]) noexcept {
    for (unsigned i = 0; i < 4; ++i) out[i] = static_cast<std::uint8_t>(dir >> (8 * i));
    for (unsigned i = 0; i < 8; ++i) out[4 + i] = static_cast<std::uint8_t>(counter >> (8 * i));
}
}  // namespace

void ChannelSeal::Aad(std::uint8_t (&aad)[8]) const noexcept {
    std::memcpy(aad, "STSEAL1", 7);
    aad[7] = channel_;
}

bool ChannelSeal::Start(const std::uint8_t (&tx_key)[kSealKeyBytes], const std::uint8_t (&rx_key)[kSealKeyBytes], bool host,
                        std::uint8_t channel) noexcept {
    Stop();
    tx_dir_ = host ? kSealDirH2G : kSealDirG2H;
    rx_dir_ = host ? kSealDirG2H : kSealDirH2G;
    channel_ = channel;
    if (!tx_.Init(tx_key) || !rx_.Init(rx_key)) {
        Stop();
        return false;
    }
    return true;
}

void ChannelSeal::Stop() noexcept {
    tx_.Clear();
    rx_.Clear();
    next_tx_ = 0;
    have_rx_ = false;
    last_rx_ = 0;
    sealed_ = opened_ = failed_ = 0;
}

std::size_t ChannelSeal::Seal(const std::uint8_t* in, std::size_t n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!active() || !out || cap < kSealOverhead || n > cap - kSealOverhead || (n && !in)) return 0;
    const std::uint64_t counter = next_tx_++;  // used even when CNG fails below: never reused
    std::uint8_t nonce[kSealNonceSize];
    Nonce(tx_dir_, counter, nonce);
    for (unsigned i = 0; i < 8; ++i) out[i] = static_cast<std::uint8_t>(counter >> (8 * i));
    std::uint8_t aad[8];
    Aad(aad);
    std::uint8_t tag[kSealTagSize];
    if (!tx_.Encrypt(nonce, aad, sizeof(aad), in, n, out + kSealCounterSize, tag)) return 0;
    std::memcpy(out + kSealCounterSize + n, tag, kSealTagSize);
    ++sealed_;
    return n + kSealOverhead;
}

OpenResult ChannelSeal::Open(const std::uint8_t* in, std::size_t n, std::uint8_t* out, std::size_t cap, std::size_t& size) noexcept {
    size = 0;
    OpenResult r = OpenResult::ok;
    std::uint64_t counter = 0;
    if (!active()) r = OpenResult::not_started;
    else if (!in || n < kSealOverhead) r = OpenResult::too_short;
    else if (n - kSealOverhead > cap || !out) r = OpenResult::too_large;
    if (r == OpenResult::ok) {
        for (unsigned i = 0; i < 8; ++i) counter |= static_cast<std::uint64_t>(in[i]) << (8 * i);
        if (have_rx_ && counter <= last_rx_) r = OpenResult::replay;
    }
    if (r == OpenResult::ok) {
        const std::size_t body = n - kSealOverhead;
        std::uint8_t nonce[kSealNonceSize];
        Nonce(rx_dir_, counter, nonce);
        std::uint8_t aad[8];
        Aad(aad);
        std::uint8_t tag[kSealTagSize];
        std::memcpy(tag, in + kSealCounterSize + body, kSealTagSize);
        if (!rx_.Decrypt(nonce, aad, sizeof(aad), in + kSealCounterSize, body, out, tag)) r = OpenResult::bad_tag;
        else {
            have_rx_ = true;
            last_rx_ = counter;
            size = body;
            ++opened_;
        }
    }
    if (r != OpenResult::ok) ++failed_;
    return r;
}

}  // namespace stcoop::link
