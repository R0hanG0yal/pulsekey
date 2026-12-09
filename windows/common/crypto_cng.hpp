#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pulsekey::crypto {

struct EcKeyPair {
    // Uncompressed X9.62 public point: 0x04 || X(32) || Y(32) (65 bytes)
    std::vector<uint8_t> pub_raw65;
    // Windows BCRYPT_ECCKEY_BLOB private key blob (8-byte header + X(32) + Y(32) + d(32) = 104 bytes)
    std::vector<uint8_t> priv_bcrypt_blob;
};

void secure_zero(void* ptr, size_t len);
void secure_zero_vec(std::vector<uint8_t>& v);
void secure_zero_str(std::string& s);

std::vector<uint8_t> random_bytes(size_t count);
std::string random_hex(size_t num_bytes);

std::string base64_encode(const std::vector<uint8_t>& data);
std::optional<std::vector<uint8_t>> base64_decode(const std::string& b64);

std::string base64url_encode(const std::vector<uint8_t>& data);
std::optional<std::vector<uint8_t>> base64url_decode(const std::string& b64url);

std::vector<uint8_t> sha1(const uint8_t* data, size_t len);
std::vector<uint8_t> sha256(const uint8_t* data, size_t len);
std::vector<uint8_t> hmac_sha256(const std::vector<uint8_t>& key, const uint8_t* data, size_t len);

std::vector<uint8_t> hkdf_sha256(
    const std::vector<uint8_t>& ikm,
    const std::vector<uint8_t>& salt,
    const std::string& info,
    size_t out_len);

std::optional<std::vector<uint8_t>> aes_gcm_encrypt(
    const std::vector<uint8_t>& key32,
    const std::vector<uint8_t>& iv12,
    const std::vector<uint8_t>& aad,
    const std::vector<uint8_t>& plaintext);

std::optional<std::vector<uint8_t>> aes_gcm_decrypt(
    const std::vector<uint8_t>& key32,
    const std::vector<uint8_t>& iv12,
    const std::vector<uint8_t>& aad,
    const std::vector<uint8_t>& ciphertext_and_tag16);

// Generates an ECDSA P-256 signing keypair
std::optional<EcKeyPair> generate_ecdsa_p256();
// Generates an ECDH P-256 key-agreement keypair
std::optional<EcKeyPair> generate_ecdh_p256();

// Signs message (hashes internally with SHA-256), outputs raw 64-byte (r[32] || s[32]) signature
std::optional<std::vector<uint8_t>> ecdsa_p256_sign(
    const std::vector<uint8_t>& priv_bcrypt_blob,
    const uint8_t* msg,
    size_t msg_len);

// Verifies raw 64-byte (r[32] || s[32]) ECDSA P-256 signature against 65-byte (0x04||X||Y) public key
bool ecdsa_p256_verify(
    const std::vector<uint8_t>& pub_raw65,
    const uint8_t* msg,
    size_t msg_len,
    const std::vector<uint8_t>& sig64);

// Computes 32-byte big-endian ECDH P-256 shared Z coordinate matching Java/WebCrypto/OpenSSL
std::optional<std::vector<uint8_t>> ecdh_p256_shared_secret(
    const std::vector<uint8_t>& priv_bcrypt_blob,
    const std::vector<uint8_t>& peer_pub_raw65);

// Windows DPAPI local-machine encryption/decryption with optional entropy
std::optional<std::vector<uint8_t>> dpapi_protect_machine(
    const std::vector<uint8_t>& plaintext,
    const std::string& entropy);

std::optional<std::vector<uint8_t>> dpapi_unprotect_machine(
    const std::vector<uint8_t>& blob,
    const std::string& entropy);

} // namespace pulsekey::crypto
