package com.pulsekey.unlock

import com.pulsekey.unlock.crypto.PulseCrypto
import com.pulsekey.unlock.data.PairingStore
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class PulseCryptoTest {
    @Test
    fun aesGcmAndHkdfRoundTrip() {
        val alice = PulseCrypto.generateEcP256KeyPair()
        val bob = PulseCrypto.generateEcP256KeyPair()

        val alicePub65 = PulseCrypto.ecPublicKeyToRaw65(alice.public)
        val bobPub65 = PulseCrypto.ecPublicKeyToRaw65(bob.public)
        assertEquals(65, alicePub65.size)
        assertEquals(0x04.toByte(), alicePub65[0])

        val s1 = PulseCrypto.ecdhSharedSecret(alice.private, bobPub65)
        val s2 = PulseCrypto.ecdhSharedSecret(bob.private, alicePub65)
        assertEquals(32, s1.size)
        assertArrayEquals(s1, s2)

        val salt = PulseCrypto.randomBytes(32)
        val key = PulseCrypto.hkdfSha256(s1, salt, "pulsekey-unlock-v1".toByteArray(), 32)
        val iv = PulseCrypto.randomBytes(12)
        val aad = "req_1|pc_1|phone_1".toByteArray()
        val pt = "k_unlock_secret_payload".toByteArray()

        val ct = PulseCrypto.aesGcmEncrypt(key, iv, aad, pt)
        val dec = PulseCrypto.aesGcmDecrypt(key, iv, aad, ct)
        assertArrayEquals(pt, dec)
    }

    @Test
    fun ecdsaP1363SignAndVerify() {
        val kp = PulseCrypto.generateEcP256KeyPair()
        val pub65 = PulseCrypto.ecPublicKeyToRaw65(kp.public)
        val msg = "PULSEKEY_CHALLENGE_V1|pc|phone|req|nonce|eph|12345".toByteArray()
        val sig = PulseCrypto.ecdsaSignP1363(kp.private, msg)
        assertEquals(64, sig.size)
        assertTrue(PulseCrypto.ecdsaVerifyP1363(pub65, msg, sig))

        val tampered = "PULSEKEY_CHALLENGE_V1|pc|phone|req|nonce|eph|12346".toByteArray()
        assertFalse(PulseCrypto.ecdsaVerifyP1363(pub65, tampered, sig))
    }

    @Test
    fun normalizeRelayUrlConvertsHttpAndHost() {
        assertEquals("wss://pulsekey-relay.onrender.com", PairingStore.normalizeRelayUrl("https://pulsekey-relay.onrender.com/"))
        assertEquals("ws://localhost:8787", PairingStore.normalizeRelayUrl("http://localhost:8787"))
        assertEquals("wss://pulsekey-relay.onrender.com", PairingStore.normalizeRelayUrl("pulsekey-relay.onrender.com"))
        assertEquals("", PairingStore.normalizeRelayUrl("   "))
    }
}
