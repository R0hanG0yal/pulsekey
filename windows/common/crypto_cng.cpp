#include "crypto_cng.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstring>

namespace pulsekey::crypto {

void secure_zero(void* ptr, size_t len) {
    if (ptr && len > 0) {
        SecureZeroMemory(ptr, len);
    }
}

void secure_zero_vec(std::vector<uint8_t>& v) {
    if (!v.empty()) {
        SecureZeroMemory(v.data(), v.size());
        v.clear();
    }
}

void secure_zero_str(std::string& s) {
    if (!s.empty()) {
        SecureZeroMemory(s.data(), s.size());
        s.clear();
    }
}

std::vector<uint8_t> random_bytes(size_t count) {
    std::vector<uint8_t> out(count);
    if (count > 0) {
        BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(count), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    }
    return out;
}

std::string random_hex(size_t num_bytes) {
    static constexpr char hex[] = "0123456789abcdef";
    auto b = random_bytes(num_bytes);
    std::string out;
    out.reserve(num_bytes * 2);
    for (uint8_t v : b) {
        out.push_back(hex[v >> 4]);
        out.push_back(hex[v & 0x0F]);
    }
    return out;
}

std::string base64_encode(const std::vector<uint8_t>& data) {
    if (data.empty()) return "";
    DWORD out_len = 0;
    if (!CryptBinaryToStringA(data.data(), static_cast<DWORD>(data.size()),
                              CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &out_len)) {
        return "";
    }
    std::string out(out_len, '\0');
    if (!CryptBinaryToStringA(data.data(), static_cast<DWORD>(data.size()),
                              CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, out.data(), &out_len)) {
        return "";
    }
    while (!out.empty() && (out.back() == '\0' || out.back() == '\r' || out.back() == '\n')) {
        out.pop_back();
    }
    return out;
}

std::optional<std::vector<uint8_t>> base64_decode(const std::string& b64) {
    if (b64.empty()) return std::vector<uint8_t>{};
    DWORD out_len = 0;
    if (!CryptStringToBinaryA(b64.c_str(), static_cast<DWORD>(b64.size()),
                              CRYPT_STRING_BASE64, nullptr, &out_len, nullptr, nullptr)) {
        return std::nullopt;
    }
    std::vector<uint8_t> out(out_len);
    if (!CryptStringToBinaryA(b64.c_str(), static_cast<DWORD>(b64.size()),
                              CRYPT_STRING_BASE64, out.data(), &out_len, nullptr, nullptr)) {
        return std::nullopt;
    }
    out.resize(out_len);
    return out;
}

std::string base64url_encode(const std::vector<uint8_t>& data) {
    std::string s = base64_encode(data);
    for (char& c : s) {
        if (c == '+') c = '-';
        else if (c == '/') c = '_';
    }
    while (!s.empty() && s.back() == '=') {
        s.pop_back();
    }
    return s;
}

std::optional<std::vector<uint8_t>> base64url_decode(const std::string& b64url) {
    std::string s = b64url;
    for (char& c : s) {
        if (c == '-') c = '+';
        else if (c == '_') c = '/';
    }
    while (s.size() % 4 != 0) {
        s.push_back('=');
    }
    return base64_decode(s);
}

static std::vector<uint8_t> hash_alg(LPCWSTR alg_id, const uint8_t* data, size_t len) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    std::vector<uint8_t> digest;
    if (BCryptOpenAlgorithmProvider(&hAlg, alg_id, nullptr, 0) != 0) return {};
    DWORD hash_len = 0, cb = 0;
    if (BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len), sizeof(hash_len), &cb, 0) == 0) {
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
            if (len == 0 || BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0) {
                digest.resize(hash_len);
                if (BCryptFinishHash(hHash, digest.data(), hash_len, 0) != 0) {
                    digest.clear();
                }
            }
            BCryptDestroyHash(hHash);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return digest;
}

std::vector<uint8_t> sha1(const uint8_t* data, size_t len) {
    return hash_alg(BCRYPT_SHA1_ALGORITHM, data, len);
}

std::vector<uint8_t> sha256(const uint8_t* data, size_t len) {
    return hash_alg(BCRYPT_SHA256_ALGORITHM, data, len);
}

std::vector<uint8_t> hmac_sha256(const std::vector<uint8_t>& key, const uint8_t* data, size_t len) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    std::vector<uint8_t> mac;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) {
        return {};
    }
    if (BCryptCreateHash(hAlg, &hHash, nullptr, 0,
                         const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), 0) == 0) {
        if (len == 0 || BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0) {
            mac.resize(32);
            if (BCryptFinishHash(hHash, mac.data(), 32, 0) != 0) {
                mac.clear();
            }
        }
        BCryptDestroyHash(hHash);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return mac;
}

std::vector<uint8_t> hkdf_sha256(
    const std::vector<uint8_t>& ikm,
    const std::vector<uint8_t>& salt,
    const std::string& info,
    size_t out_len) {
    std::vector<uint8_t> actual_salt = salt.empty() ? std::vector<uint8_t>(32, 0) : salt;
    std::vector<uint8_t> prk = hmac_sha256(actual_salt, ikm.data(), ikm.size());
    if (prk.size() != 32) return {};

    std::vector<uint8_t> okm;
    okm.reserve(out_len);
    std::vector<uint8_t> prev;
    uint8_t counter = 1;
    while (okm.size() < out_len) {
        std::vector<uint8_t> msg;
        msg.reserve(prev.size() + info.size() + 1);
        msg.insert(msg.end(), prev.begin(), prev.end());
        msg.insert(msg.end(), info.begin(), info.end());
        msg.push_back(counter++);
        prev = hmac_sha256(prk, msg.data(), msg.size());
        if (prev.empty()) {
            secure_zero_vec(prk);
            return {};
        }
        size_t take = std::min(prev.size(), out_len - okm.size());
        okm.insert(okm.end(), prev.begin(), prev.begin() + take);
    }
    secure_zero_vec(prk);
    secure_zero_vec(prev);
    return okm;
}

std::optional<std::vector<uint8_t>> aes_gcm_encrypt(
    const std::vector<uint8_t>& key32,
    const std::vector<uint8_t>& iv12,
    const std::vector<uint8_t>& aad,
    const std::vector<uint8_t>& plaintext) {
    if (key32.size() != 32 || iv12.size() != 12) return std::nullopt;

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) {
        return std::nullopt;
    }
    std::optional<std::vector<uint8_t>> result;
    if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                          reinterpret_cast<PUCHAR>(const_cast<LPWSTR>(BCRYPT_CHAIN_MODE_GCM)),
                          static_cast<ULONG>((wcslen(BCRYPT_CHAIN_MODE_GCM) + 1) * sizeof(wchar_t)), 0) == 0) {
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0,
                                       const_cast<PUCHAR>(key32.data()), static_cast<ULONG>(key32.size()), 0) == 0) {
            std::vector<uint8_t> out(plaintext.size() + 16);
            uint8_t tag[16] = {};
            BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
            BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
            authInfo.pbNonce = const_cast<PUCHAR>(iv12.data());
            authInfo.cbNonce = static_cast<ULONG>(iv12.size());
            authInfo.pbAuthData = aad.empty() ? nullptr : const_cast<PUCHAR>(aad.data());
            authInfo.cbAuthData = static_cast<ULONG>(aad.size());
            authInfo.pbTag = tag;
            authInfo.cbTag = sizeof(tag);

            ULONG cbCipher = 0;
            NTSTATUS st = BCryptEncrypt(
                hKey,
                plaintext.empty() ? nullptr : const_cast<PUCHAR>(plaintext.data()),
                static_cast<ULONG>(plaintext.size()),
                &authInfo,
                nullptr, 0,
                out.data(),
                static_cast<ULONG>(plaintext.size()),
                &cbCipher,
                0);
            if (st == 0) {
                std::memcpy(out.data() + cbCipher, tag, 16);
                out.resize(cbCipher + 16);
                result = std::move(out);
            }
            BCryptDestroyKey(hKey);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return result;
}

std::optional<std::vector<uint8_t>> aes_gcm_decrypt(
    const std::vector<uint8_t>& key32,
    const std::vector<uint8_t>& iv12,
    const std::vector<uint8_t>& aad,
    const std::vector<uint8_t>& ciphertext_and_tag16) {
    if (key32.size() != 32 || iv12.size() != 12 || ciphertext_and_tag16.size() < 16) {
        return std::nullopt;
    }
    size_t ct_len = ciphertext_and_tag16.size() - 16;
    const uint8_t* ct_ptr = ciphertext_and_tag16.data();
    const uint8_t* tag_ptr = ciphertext_and_tag16.data() + ct_len;

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) {
        return std::nullopt;
    }
    std::optional<std::vector<uint8_t>> result;
    if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                          reinterpret_cast<PUCHAR>(const_cast<LPWSTR>(BCRYPT_CHAIN_MODE_GCM)),
                          static_cast<ULONG>((wcslen(BCRYPT_CHAIN_MODE_GCM) + 1) * sizeof(wchar_t)), 0) == 0) {
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0,
                                       const_cast<PUCHAR>(key32.data()), static_cast<ULONG>(key32.size()), 0) == 0) {
            std::vector<uint8_t> plain(ct_len);
            BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
            BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
            authInfo.pbNonce = const_cast<PUCHAR>(iv12.data());
            authInfo.cbNonce = static_cast<ULONG>(iv12.size());
            authInfo.pbAuthData = aad.empty() ? nullptr : const_cast<PUCHAR>(aad.data());
            authInfo.cbAuthData = static_cast<ULONG>(aad.size());
            authInfo.pbTag = const_cast<PUCHAR>(tag_ptr);
            authInfo.cbTag = 16;

            ULONG cbPlain = 0;
            NTSTATUS st = BCryptDecrypt(
                hKey,
                ct_len == 0 ? nullptr : const_cast<PUCHAR>(ct_ptr),
                static_cast<ULONG>(ct_len),
                &authInfo,
                nullptr, 0,
                plain.empty() ? nullptr : plain.data(),
                static_cast<ULONG>(plain.size()),
                &cbPlain,
                0);
            if (st == 0) {
                plain.resize(cbPlain);
                result = std::move(plain);
            }
            BCryptDestroyKey(hKey);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return result;
}

static std::optional<EcKeyPair> generate_ecc_p256(LPCWSTR alg_id) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, alg_id, nullptr, 0) != 0) {
        return std::nullopt;
    }
    std::optional<EcKeyPair> out;
    if (BCryptGenerateKeyPair(hAlg, &hKey, 256, 0) == 0) {
        if (BCryptFinalizeKeyPair(hKey, 0) == 0) {
            ULONG cbPub = 0, cbPriv = 0;
            BCryptExportKey(hKey, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &cbPub, 0);
            BCryptExportKey(hKey, nullptr, BCRYPT_ECCPRIVATE_BLOB, nullptr, 0, &cbPriv, 0);
            std::vector<uint8_t> pub_blob(cbPub);
            std::vector<uint8_t> priv_blob(cbPriv);
            if (cbPub == sizeof(BCRYPT_ECCKEY_BLOB) + 64 &&
                cbPriv == sizeof(BCRYPT_ECCKEY_BLOB) + 96 &&
                BCryptExportKey(hKey, nullptr, BCRYPT_ECCPUBLIC_BLOB, pub_blob.data(), cbPub, &cbPub, 0) == 0 &&
                BCryptExportKey(hKey, nullptr, BCRYPT_ECCPRIVATE_BLOB, priv_blob.data(), cbPriv, &cbPriv, 0) == 0) {
                EcKeyPair kp;
                kp.pub_raw65.resize(65);
                kp.pub_raw65[0] = 0x04;
                std::memcpy(kp.pub_raw65.data() + 1, pub_blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), 64);
                kp.priv_bcrypt_blob = std::move(priv_blob);
                out = std::move(kp);
            }
            secure_zero_vec(pub_blob);
        }
        BCryptDestroyKey(hKey);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return out;
}

std::optional<EcKeyPair> generate_ecdsa_p256() {
    return generate_ecc_p256(BCRYPT_ECDSA_P256_ALGORITHM);
}

std::optional<EcKeyPair> generate_ecdh_p256() {
    return generate_ecc_p256(BCRYPT_ECDH_P256_ALGORITHM);
}

std::optional<std::vector<uint8_t>> ecdsa_p256_sign(
    const std::vector<uint8_t>& priv_bcrypt_blob,
    const uint8_t* msg,
    size_t msg_len) {
    std::vector<uint8_t> digest = sha256(msg, msg_len);
    if (digest.size() != 32) return std::nullopt;

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0) {
        return std::nullopt;
    }
    std::optional<std::vector<uint8_t>> sig;
    if (BCryptImportKeyPair(hAlg, nullptr, BCRYPT_ECCPRIVATE_BLOB, &hKey,
                            const_cast<PUCHAR>(priv_bcrypt_blob.data()),
                            static_cast<ULONG>(priv_bcrypt_blob.size()), 0) == 0) {
        ULONG cbSig = 0;
        if (BCryptSignHash(hKey, nullptr, digest.data(), 32, nullptr, 0, &cbSig, 0) == 0) {
            std::vector<uint8_t> buf(cbSig);
            if (BCryptSignHash(hKey, nullptr, digest.data(), 32, buf.data(), cbSig, &cbSig, 0) == 0) {
                buf.resize(cbSig);
                sig = std::move(buf);
            }
        }
        BCryptDestroyKey(hKey);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return sig;
}

bool ecdsa_p256_verify(
    const std::vector<uint8_t>& pub_raw65,
    const uint8_t* msg,
    size_t msg_len,
    const std::vector<uint8_t>& sig64) {
    if (pub_raw65.size() != 65 || pub_raw65[0] != 0x04 || sig64.size() != 64) {
        return false;
    }
    std::vector<uint8_t> digest = sha256(msg, msg_len);
    if (digest.size() != 32) return false;

    std::vector<uint8_t> blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
    auto* hdr = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data());
    hdr->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    hdr->cbKey = 32;
    std::memcpy(blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), pub_raw65.data() + 1, 64);

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptImportKeyPair(hAlg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &hKey,
                                blob.data(), static_cast<ULONG>(blob.size()), 0) == 0) {
            ok = (BCryptVerifySignature(hKey, nullptr, digest.data(), 32,
                                        const_cast<PUCHAR>(sig64.data()), 64, 0) == 0);
            BCryptDestroyKey(hKey);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return ok;
}

std::optional<std::vector<uint8_t>> ecdh_p256_shared_secret(
    const std::vector<uint8_t>& priv_bcrypt_blob,
    const std::vector<uint8_t>& peer_pub_raw65) {
    if (peer_pub_raw65.size() != 65 || peer_pub_raw65[0] != 0x04) {
        return std::nullopt;
    }
    std::vector<uint8_t> peer_blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
    auto* hdr = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(peer_blob.data());
    hdr->dwMagic = BCRYPT_ECDH_PUBLIC_P256_MAGIC;
    hdr->cbKey = 32;
    std::memcpy(peer_blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), peer_pub_raw65.data() + 1, 64);

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hPriv = nullptr;
    BCRYPT_KEY_HANDLE hPub = nullptr;
    BCRYPT_SECRET_HANDLE hSecret = nullptr;
    std::optional<std::vector<uint8_t>> out;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_ECDH_P256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptImportKeyPair(hAlg, nullptr, BCRYPT_ECCPRIVATE_BLOB, &hPriv,
                                const_cast<PUCHAR>(priv_bcrypt_blob.data()),
                                static_cast<ULONG>(priv_bcrypt_blob.size()), 0) == 0 &&
            BCryptImportKeyPair(hAlg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &hPub,
                                peer_blob.data(), static_cast<ULONG>(peer_blob.size()), 0) == 0) {
            if (BCryptSecretAgreement(hPriv, hPub, &hSecret, 0) == 0) {
                ULONG cbOut = 0;
                if (BCryptDeriveKey(hSecret, BCRYPT_KDF_RAW_SECRET, nullptr, nullptr, 0, &cbOut, 0) == 0 && cbOut == 32) {
                    std::vector<uint8_t> raw_le(32);
                    if (BCryptDeriveKey(hSecret, BCRYPT_KDF_RAW_SECRET, nullptr, raw_le.data(), 32, &cbOut, 0) == 0) {
                        // Windows CNG BCRYPT_KDF_RAW_SECRET outputs little-endian; reverse to match X9.63/Java/WebCrypto big-endian
                        std::reverse(raw_le.begin(), raw_le.end());
                        out = std::move(raw_le);
                    }
                }
                BCryptDestroySecret(hSecret);
            }
        }
        if (hPub) BCryptDestroyKey(hPub);
        if (hPriv) BCryptDestroyKey(hPriv);
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return out;
}

std::optional<std::vector<uint8_t>> dpapi_protect_machine(
    const std::vector<uint8_t>& plaintext,
    const std::string& entropy) {
    DATA_BLOB inBlob{ static_cast<DWORD>(plaintext.size()), const_cast<BYTE*>(plaintext.data()) };
    DATA_BLOB entBlob{ static_cast<DWORD>(entropy.size()), reinterpret_cast<BYTE*>(const_cast<char*>(entropy.data())) };
    DATA_BLOB outBlob{};
    if (!CryptProtectData(&inBlob, L"PulseKey", entropy.empty() ? nullptr : &entBlob,
                          nullptr, nullptr, CRYPTPROTECT_LOCAL_MACHINE | CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return std::nullopt;
    }
    std::vector<uint8_t> out(outBlob.pbData, outBlob.pbData + outBlob.cbData);
    SecureZeroMemory(outBlob.pbData, outBlob.cbData);
    LocalFree(outBlob.pbData);
    return out;
}

std::optional<std::vector<uint8_t>> dpapi_unprotect_machine(
    const std::vector<uint8_t>& blob,
    const std::string& entropy) {
    DATA_BLOB inBlob{ static_cast<DWORD>(blob.size()), const_cast<BYTE*>(blob.data()) };
    DATA_BLOB entBlob{ static_cast<DWORD>(entropy.size()), reinterpret_cast<BYTE*>(const_cast<char*>(entropy.data())) };
    DATA_BLOB outBlob{};
    if (!CryptUnprotectData(&inBlob, nullptr, entropy.empty() ? nullptr : &entBlob,
                            nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return std::nullopt;
    }
    std::vector<uint8_t> out(outBlob.pbData, outBlob.pbData + outBlob.cbData);
    SecureZeroMemory(outBlob.pbData, outBlob.cbData);
    LocalFree(outBlob.pbData);
    return out;
}

} // namespace pulsekey::crypto
