package com.pulsekey.unlock.crypto

import java.math.BigInteger
import java.security.AlgorithmParameters
import java.security.KeyFactory
import java.security.KeyPair
import java.security.KeyPairGenerator
import java.security.PrivateKey
import java.security.PublicKey
import java.security.SecureRandom
import java.security.Signature
import java.security.interfaces.ECPublicKey
import java.security.spec.ECGenParameterSpec
import java.security.spec.ECParameterSpec
import java.security.spec.ECPoint
import java.security.spec.ECPublicKeySpec
import java.security.spec.PKCS8EncodedKeySpec
import java.util.Base64
import javax.crypto.Cipher
import javax.crypto.KeyAgreement
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

object PulseCrypto {
    private val rng = SecureRandom()

    fun randomBytes(count: Int): ByteArray = ByteArray(count).also { rng.nextBytes(it) }

    fun b64UrlEncode(bytes: ByteArray): String =
        Base64.getUrlEncoder().withoutPadding().encodeToString(bytes)

    fun b64UrlDecode(str: String): ByteArray =
        Base64.getUrlDecoder().decode(str)

    fun generateEcP256KeyPair(): KeyPair {
        val kpg = KeyPairGenerator.getInstance("EC")
        kpg.initialize(ECGenParameterSpec("secp256r1"), rng)
        return kpg.generateKeyPair()
    }

    fun ecPublicKeyToRaw65(pub: PublicKey): ByteArray {
        val ecPub = pub as ECPublicKey
        val x = bigIntTo32Bytes(ecPub.w.affineX)
        val y = bigIntTo32Bytes(ecPub.w.affineY)
        return ByteArray(65).apply {
            this[0] = 0x04
            System.arraycopy(x, 0, this, 1, 32)
            System.arraycopy(y, 0, this, 33, 32)
        }
    }

    fun raw65ToEcPublicKey(raw65: ByteArray): ECPublicKey {
        require(raw65.size == 65 && raw65[0] == 0x04.toByte()) { "Invalid raw65 EC point" }
        val x = BigInteger(1, raw65.copyOfRange(1, 33))
        val y = BigInteger(1, raw65.copyOfRange(33, 65))
        val params = AlgorithmParameters.getInstance("EC").apply {
            init(ECGenParameterSpec("secp256r1"))
        }.getParameterSpec(ECParameterSpec::class.java)
        val spec = ECPublicKeySpec(ECPoint(x, y), params)
        return KeyFactory.getInstance("EC").generatePublic(spec) as ECPublicKey
    }

    fun pkcs8ToEcPrivateKey(pkcs8: ByteArray): PrivateKey =
        KeyFactory.getInstance("EC").generatePrivate(PKCS8EncodedKeySpec(pkcs8))

    fun ecdhSharedSecret(priv: PrivateKey, peerPubRaw65: ByteArray): ByteArray {
        val peerPub = raw65ToEcPublicKey(peerPubRaw65)
        val ka = KeyAgreement.getInstance("ECDH")
        ka.init(priv)
        ka.doPhase(peerPub, true)
        val secret = ka.generateSecret()
        return if (secret.size == 32) secret else bigIntTo32Bytes(BigInteger(1, secret))
    }

    fun ecdsaSignP1363(priv: PrivateKey, message: ByteArray): ByteArray {
        val sig = Signature.getInstance("SHA256withECDSA")
        sig.initSign(priv, rng)
        sig.update(message)
        val der = sig.sign()
        return derToP1363(der)
    }

    fun ecdsaVerifyP1363(pubRaw65: ByteArray, message: ByteArray, sig64: ByteArray): Boolean {
        if (sig64.size != 64 || pubRaw65.size != 65) return false
        return try {
            val pub = raw65ToEcPublicKey(pubRaw65)
            val der = p1363ToDer(sig64)
            val sig = Signature.getInstance("SHA256withECDSA")
            sig.initVerify(pub)
            sig.update(message)
            sig.verify(der)
        } catch (_: Exception) {
            false
        }
    }

    fun hkdfSha256(ikm: ByteArray, salt: ByteArray, info: ByteArray, outLen: Int): ByteArray {
        val actualSalt = if (salt.isEmpty()) ByteArray(32) else salt
        val macExtract = Mac.getInstance("HmacSHA256").apply {
            init(SecretKeySpec(actualSalt, "HmacSHA256"))
        }
        val prk = macExtract.doFinal(ikm)

        val okm = ByteArray(outLen)
        var t = ByteArray(0)
        var offset = 0
        var counter = 1
        while (offset < outLen) {
            val macExpand = Mac.getInstance("HmacSHA256").apply {
                init(SecretKeySpec(prk, "HmacSHA256"))
            }
            macExpand.update(t)
            macExpand.update(info)
            macExpand.update(counter.toByte())
            t = macExpand.doFinal()
            val copyLen = minOf(t.size, outLen - offset)
            System.arraycopy(t, 0, okm, offset, copyLen)
            offset += copyLen
            counter++
        }
        prk.fill(0)
        t.fill(0)
        return okm
    }

    fun aesGcmEncrypt(key32: ByteArray, iv12: ByteArray, aad: ByteArray, plaintext: ByteArray): ByteArray {
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, SecretKeySpec(key32, "AES"), GCMParameterSpec(128, iv12))
        if (aad.isNotEmpty()) cipher.updateAAD(aad)
        return cipher.doFinal(plaintext)
    }

    fun aesGcmDecrypt(key32: ByteArray, iv12: ByteArray, aad: ByteArray, ctWithTag: ByteArray): ByteArray {
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.DECRYPT_MODE, SecretKeySpec(key32, "AES"), GCMParameterSpec(128, iv12))
        if (aad.isNotEmpty()) cipher.updateAAD(aad)
        return cipher.doFinal(ctWithTag)
    }

    private fun bigIntTo32Bytes(v: BigInteger): ByteArray {
        val raw = v.toByteArray()
        val out = ByteArray(32)
        if (raw.size >= 32) {
            System.arraycopy(raw, raw.size - 32, out, 0, 32)
        } else {
            System.arraycopy(raw, 0, out, 32 - raw.size, raw.size)
        }
        return out
    }

    internal fun derToP1363(der: ByteArray): ByteArray {
        require(der.size >= 8 && der[0] == 0x30.toByte()) { "Invalid ECDSA DER" }
        var idx = 2
        if ((der[1].toInt() and 0x80) != 0) {
            idx = 2 + (der[1].toInt() and 0x7F)
        }
        require(der[idx] == 0x02.toByte()) { "Expected INTEGER r" }
        val rLen = der[idx + 1].toInt() and 0xFF
        val rBytes = der.copyOfRange(idx + 2, idx + 2 + rLen)
        idx += 2 + rLen
        require(der[idx] == 0x02.toByte()) { "Expected INTEGER s" }
        val sLen = der[idx + 1].toInt() and 0xFF
        val sBytes = der.copyOfRange(idx + 2, idx + 2 + sLen)

        val out = ByteArray(64)
        val rFixed = bigIntTo32Bytes(BigInteger(1, rBytes))
        val sFixed = bigIntTo32Bytes(BigInteger(1, sBytes))
        System.arraycopy(rFixed, 0, out, 0, 32)
        System.arraycopy(sFixed, 0, out, 32, 32)
        return out
    }

    internal fun p1363ToDer(sig64: ByteArray): ByteArray {
        val r = unsignedToDerInteger(sig64.copyOfRange(0, 32))
        val s = unsignedToDerInteger(sig64.copyOfRange(32, 64))
        val bodyLen = 2 + r.size + 2 + s.size
        val seqHeader = if (bodyLen < 128) {
            byteArrayOf(0x30, bodyLen.toByte())
        } else {
            byteArrayOf(0x30, 0x81.toByte(), bodyLen.toByte())
        }
        return seqHeader + byteArrayOf(0x02, r.size.toByte()) + r + byteArrayOf(0x02, s.size.toByte()) + s
    }

    private fun unsignedToDerInteger(bytes: ByteArray): ByteArray {
        var firstNonZero = 0
        while (firstNonZero < bytes.size - 1 && bytes[firstNonZero] == 0.toByte()) {
            firstNonZero++
        }
        val trimmed = bytes.copyOfRange(firstNonZero, bytes.size)
        return if ((trimmed[0].toInt() and 0x80) != 0) {
            byteArrayOf(0x00) + trimmed
        } else {
            trimmed
        }
    }
}
