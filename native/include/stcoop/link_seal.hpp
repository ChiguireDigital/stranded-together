#pragma once
// Round 48 (M14 G24): the save channel's seal in UDP mode. The link authenticates every datagram (HMAC-SHA256,
// link_crypto.hpp) but does not encrypt: Steam encrypts its own traffic, plain UDP does not. Channel 4 carries the
// host's save file (STX1), so in UDP mode each channel 4 message is sealed with AES-256-GCM from Windows CNG (BCrypt;
// no cipher of our own).
//
// Keys: SessionKeys::seal_g2h / seal_h2g (Kdf(K_psk, "seal-..", Ng || Nh)): fresh for every link session (both nonces
// are random), one key per direction. Nonce (12 bytes): the direction tag (u32 LE, "G2H1" / "H2G1") then a u64 LE
// message counter that starts at 0 with each key and only goes up, never reused (a message whose queueing failed
// still used its counter). The receiver opens only a counter above the last one it opened (no replay inside a session).
//
//   sealed message = counter (u64 LE) | ciphertext (n bytes) | tag (16 bytes)      (n + 24 bytes)
//   AAD            = "STSEAL1" | channel (1 byte)
//
// Not thread safe: the caller serializes (link.cpp holds g_tx). Keys are never logged; Stop() destroys the key objects.
#include <cstddef>
#include <cstdint>

#include "stcoop/link_crypto.hpp"

namespace stcoop::link {

inline constexpr std::size_t kSealTagSize = 16;
inline constexpr std::size_t kSealCounterSize = 8;
inline constexpr std::size_t kSealOverhead = kSealCounterSize + kSealTagSize;  // 24
inline constexpr std::size_t kSealNonceSize = 12;
inline constexpr std::uint32_t kSealDirG2H = 0x31483247u;  // "G2H1" as LE bytes
inline constexpr std::uint32_t kSealDirH2G = 0x31473248u;  // "H2G1"

// One AES-256-GCM key (CNG). Init again replaces the key.
class Aead {
public:
    Aead() = default;
    ~Aead() { Clear(); }
    Aead(const Aead&) = delete;
    Aead& operator=(const Aead&) = delete;
    bool Init(const std::uint8_t (&key)[kSealKeyBytes]) noexcept;
    void Clear() noexcept;
    bool ready() const noexcept { return key_ != nullptr; }
    // out may not overlap in. n may be 0.
    bool Encrypt(const std::uint8_t (&nonce)[kSealNonceSize], const void* aad, std::size_t aad_size, const std::uint8_t* in,
                 std::size_t n, std::uint8_t* out, std::uint8_t (&tag)[kSealTagSize]) noexcept;
    // False when the tag does not match (out is then zeroed).
    bool Decrypt(const std::uint8_t (&nonce)[kSealNonceSize], const void* aad, std::size_t aad_size, const std::uint8_t* in,
                 std::size_t n, std::uint8_t* out, const std::uint8_t (&tag)[kSealTagSize]) noexcept;

private:
    void* alg_ = nullptr;  // BCRYPT_ALG_HANDLE
    void* key_ = nullptr;  // BCRYPT_KEY_HANDLE
};

enum class OpenResult : std::uint8_t { ok, not_started, too_short, too_large, replay, bad_tag };
const char* OpenResultName(OpenResult r) noexcept;

// The sealed channel of one link session.
class ChannelSeal {
public:
    // host: we send with h2g (tx = seal_h2g) and open g2h (rx = seal_g2h); the guest the other way round. Counters restart.
    bool Start(const std::uint8_t (&tx_key)[kSealKeyBytes], const std::uint8_t (&rx_key)[kSealKeyBytes], bool host,
               std::uint8_t channel) noexcept;
    void Stop() noexcept;
    bool active() const noexcept { return tx_.ready() && rx_.ready(); }
    // out (cap >= n + kSealOverhead) = the sealed message; its size, 0 on failure (not started, cap, CNG).
    std::size_t Seal(const std::uint8_t* in, std::size_t n, std::uint8_t* out, std::size_t cap) noexcept;
    // Opens a sealed message into out (cap >= n - kSealOverhead); `size` its plaintext size.
    OpenResult Open(const std::uint8_t* in, std::size_t n, std::uint8_t* out, std::size_t cap, std::size_t& size) noexcept;
    std::uint64_t sealed() const noexcept { return sealed_; }
    std::uint64_t opened() const noexcept { return opened_; }
    std::uint64_t failed() const noexcept { return failed_; }

private:
    void Aad(std::uint8_t (&aad)[8]) const noexcept;
    Aead tx_, rx_;
    std::uint32_t tx_dir_ = 0, rx_dir_ = 0;
    std::uint8_t channel_ = 0;
    std::uint64_t next_tx_ = 0;
    bool have_rx_ = false;
    std::uint64_t last_rx_ = 0;
    std::uint64_t sealed_ = 0, opened_ = 0, failed_ = 0;
};

}  // namespace stcoop::link
