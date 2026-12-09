#include "../common/crypto_cng.hpp"
#include "../common/json.hpp"
#include "../common/vault.hpp"

#include <cassert>
#include <iostream>
#include <filesystem>

using namespace pulsekey;

int main(int argc, char** argv) {
    // 1. Test JSON parse & dump
    {
        std::string raw = R"({"hello":"world","num":42,"ok":true,"arr":[1,"two",null]})";
        json::Value val;
        assert(json::parse(raw, val));
        assert(val.get_string("hello") == "world");
        assert(val.get_int("num") == 42);
        assert(val.get_bool("ok") == true);
        assert(val.get("arr")->as_array()->size() == 3);
    }

    // 2. Test AES-256-GCM + HKDF
    {
        auto key = crypto::random_bytes(32);
        auto iv = crypto::random_bytes(12);
        std::string aad_s = "pulsekey-aad";
        std::vector<uint8_t> aad(aad_s.begin(), aad_s.end());
        std::string pt_s = "SuperSecretWindowsPassword!@#123";
        std::vector<uint8_t> pt(pt_s.begin(), pt_s.end());

        auto ct = crypto::aes_gcm_encrypt(key, iv, aad, pt);
        assert(ct.has_value());
        auto dec = crypto::aes_gcm_decrypt(key, iv, aad, *ct);
        assert(dec.has_value());
        assert(*dec == pt);

        // Tampered tag must fail
        auto bad = *ct;
        bad.back() ^= 0x01;
        assert(!crypto::aes_gcm_decrypt(key, iv, aad, bad).has_value());
    }

    // 3. Test ECDSA P-256 sign/verify & ECDH P-256 shared secret
    {
        auto sig_kp = crypto::generate_ecdsa_p256();
        assert(sig_kp.has_value());
        std::string msg = "challenge-nonce-123";
        auto sig = crypto::ecdsa_p256_sign(sig_kp->priv_bcrypt_blob,
                                           reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
        assert(sig.has_value());
        assert(sig->size() == 64);
        assert(crypto::ecdsa_p256_verify(sig_kp->pub_raw65,
                                         reinterpret_cast<const uint8_t*>(msg.data()), msg.size(), *sig));
        std::string tampered = "challenge-nonce-124";
        assert(!crypto::ecdsa_p256_verify(sig_kp->pub_raw65,
                                          reinterpret_cast<const uint8_t*>(tampered.data()), tampered.size(), *sig));

        auto alice = crypto::generate_ecdh_p256();
        auto bob = crypto::generate_ecdh_p256();
        assert(alice && bob);
        auto s1 = crypto::ecdh_p256_shared_secret(alice->priv_bcrypt_blob, bob->pub_raw65);
        auto s2 = crypto::ecdh_p256_shared_secret(bob->priv_bcrypt_blob, alice->pub_raw65);
        assert(s1 && s2 && s1->size() == 32 && *s1 == *s2);
    }

    // 4. Test DPAPI + AES-GCM Vault round-trip in temp directory
    {
        auto tmp = std::filesystem::temp_directory_path() / "pulsekey_vault_test.dat";
        auto k_unlock = crypto::random_bytes(32);
        auto phone_kp = crypto::generate_ecdsa_p256();
        assert(phone_kp.has_value());

        bool saved = vault::save_paired_vault(
            "phone_test_1", "Pixel 9", phone_kp->pub_raw65,
            "LAPTOP", "rohan", "S-1-5-21-100-200-300-1001", "MyWinPass#2026",
            k_unlock, tmp.wstring(), false);
        assert(saved);

        auto loaded = vault::load_paired_vault(tmp.wstring());
        assert(loaded.has_value());
        assert(loaded->phone_id == "phone_test_1");

        auto creds = vault::decrypt_vault_credentials(*loaded, k_unlock);
        assert(creds.has_value());
        assert(creds->password == "MyWinPass#2026");

        auto wrong_key = crypto::random_bytes(32);
        assert(!vault::decrypt_vault_credentials(*loaded, wrong_key).has_value());

        std::error_code ec;
        std::filesystem::remove(tmp, ec);
    }

    // 5. Optional cross-language vector mode for Node.js interop check
    if (argc >= 2 && std::string(argv[1]) == "--interop") {
        auto pc_ecdh = crypto::generate_ecdh_p256();
        auto pc_ecdsa = crypto::generate_ecdsa_p256();
        assert(pc_ecdh && pc_ecdsa);
        std::string payload = "interop-check-v1";
        auto sig = crypto::ecdsa_p256_sign(pc_ecdsa->priv_bcrypt_blob,
                                           reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
        assert(sig.has_value());

        // Read JSON line from stdin with Node peer_pub, node_ecdsa_pub, node_sig, ct, iv, aad
        json::Object out;
        out["pc_ecdh_pub"] = crypto::base64url_encode(pc_ecdh->pub_raw65);
        out["pc_ecdsa_pub"] = crypto::base64url_encode(pc_ecdsa->pub_raw65);
        out["pc_sig"] = crypto::base64url_encode(*sig);
        std::cout << json::dump(json::Value(std::move(out))) << std::endl;

        std::string line;
        if (std::getline(std::cin, line)) {
            json::Value in;
            assert(json::parse(line, in));
            auto peer_ecdh_pub = crypto::base64url_decode(in.get_string("peer_ecdh_pub"));
            auto peer_ecdsa_pub = crypto::base64url_decode(in.get_string("peer_ecdsa_pub"));
            auto peer_sig = crypto::base64url_decode(in.get_string("peer_sig"));
            auto iv = crypto::base64url_decode(in.get_string("iv"));
            auto ct = crypto::base64url_decode(in.get_string("ct"));
            auto salt = crypto::base64url_decode(in.get_string("salt"));
            assert(peer_ecdh_pub && peer_ecdsa_pub && peer_sig && iv && ct && salt);

            std::string verify_msg = "node-to-cpp-msg";
            assert(crypto::ecdsa_p256_verify(*peer_ecdsa_pub,
                                             reinterpret_cast<const uint8_t*>(verify_msg.data()), verify_msg.size(),
                                             *peer_sig));
            auto shared = crypto::ecdh_p256_shared_secret(pc_ecdh->priv_bcrypt_blob, *peer_ecdh_pub);
            assert(shared.has_value());
            auto aes_key = crypto::hkdf_sha256(*shared, *salt, "pulsekey-unlock-v1", 32);
            std::string aad_s = "aad-1";
            std::vector<uint8_t> aad(aad_s.begin(), aad_s.end());
            auto pt = crypto::aes_gcm_decrypt(aes_key, *iv, aad, *ct);
            assert(pt.has_value());
            std::string dec_str(pt->begin(), pt->end());
            assert(dec_str == "k_unlock_from_node_verified");
            std::cout << "INTEROP_OK" << std::endl;
        }
        return 0;
    }

    std::cout << "CPP_CRYPTO_VAULT_TESTS_OK" << std::endl;
    return 0;
}
