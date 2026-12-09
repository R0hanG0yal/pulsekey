package com.pulsekey.unlock.crypto

import android.content.Context
import android.os.Build
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import androidx.biometric.BiometricManager
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

object KeystoreVault {
    private const val ANDROID_KEYSTORE = "AndroidKeyStore"
    private const val IDENTITY_ALIAS = "PulseKeyAppIdentityAesV1"
    private const val BIO_UNLOCK_ALIAS = "PulseKeyBiometricAesV1"
    private const val FALLBACK_UNLOCK_ALIAS = "PulseKeyFallbackAesV1"

    data class WrappedBlob(val ivB64: String, val ctB64: String, val usesStrongBioCrypto: Boolean)

    fun canUseStrongBiometricCrypto(context: Context): Boolean {
        val bm = BiometricManager.from(context)
        return bm.canAuthenticate(BiometricManager.Authenticators.BIOMETRIC_STRONG) ==
            BiometricManager.BIOMETRIC_SUCCESS
    }

    fun canUseAnyBiometric(context: Context): Boolean {
        val bm = BiometricManager.from(context)
        val res = bm.canAuthenticate(
            BiometricManager.Authenticators.BIOMETRIC_STRONG or
                BiometricManager.Authenticators.BIOMETRIC_WEAK
        )
        return res == BiometricManager.BIOMETRIC_SUCCESS
    }

    // Encrypt/decrypt non-biometric app secret (e.g. phone signing private key) using Keystore AES key
    fun wrapAppSecret(plain: ByteArray): Pair<String, String> {
        val key = getOrCreateIdentityKey()
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, key)
        val ct = cipher.doFinal(plain)
        return PulseCrypto.b64UrlEncode(cipher.iv) to PulseCrypto.b64UrlEncode(ct)
    }

    fun unwrapAppSecret(ivB64: String, ctB64: String): ByteArray {
        val key = getOrCreateIdentityKey()
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, PulseCrypto.b64UrlDecode(ivB64)))
        return cipher.doFinal(PulseCrypto.b64UrlDecode(ctB64))
    }

    fun prepareBiometricEncryptCipher(strongBio: Boolean): Cipher {
        val key = if (strongBio) createFreshBiometricKey() else getOrCreateFallbackKey()
        return Cipher.getInstance("AES/GCM/NoPadding").apply {
            init(Cipher.ENCRYPT_MODE, key)
        }
    }

    fun prepareBiometricDecryptCipher(ivB64: String, strongBio: Boolean): Cipher {
        val ks = KeyStore.getInstance(ANDROID_KEYSTORE).apply { load(null) }
        val alias = if (strongBio) BIO_UNLOCK_ALIAS else FALLBACK_UNLOCK_ALIAS
        val key = ks.getKey(alias, null) as SecretKey
        return Cipher.getInstance("AES/GCM/NoPadding").apply {
            init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, PulseCrypto.b64UrlDecode(ivB64)))
        }
    }

    fun wrapWithAuthenticatedCipher(cipher: Cipher, kUnlock: ByteArray, strongBio: Boolean): WrappedBlob {
        val ct = cipher.doFinal(kUnlock)
        return WrappedBlob(
            ivB64 = PulseCrypto.b64UrlEncode(cipher.iv),
            ctB64 = PulseCrypto.b64UrlEncode(ct),
            usesStrongBioCrypto = strongBio
        )
    }

    fun unwrapWithAuthenticatedCipher(cipher: Cipher, ctB64: String): ByteArray {
        return cipher.doFinal(PulseCrypto.b64UrlDecode(ctB64))
    }

    private fun getOrCreateIdentityKey(): SecretKey {
        val ks = KeyStore.getInstance(ANDROID_KEYSTORE).apply { load(null) }
        (ks.getKey(IDENTITY_ALIAS, null) as? SecretKey)?.let { return it }
        val spec = KeyGenParameterSpec.Builder(
            IDENTITY_ALIAS,
            KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT
        )
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .setKeySize(256)
            .build()
        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, ANDROID_KEYSTORE).apply {
            init(spec)
        }.generateKey()
    }

    private fun createFreshBiometricKey(): SecretKey {
        val ks = KeyStore.getInstance(ANDROID_KEYSTORE).apply { load(null) }
        if (ks.containsAlias(BIO_UNLOCK_ALIAS)) {
            ks.deleteEntry(BIO_UNLOCK_ALIAS)
        }
        val builder = KeyGenParameterSpec.Builder(
            BIO_UNLOCK_ALIAS,
            KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT
        )
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .setKeySize(256)
            .setUserAuthenticationRequired(true)
            .setInvalidatedByBiometricEnrollment(true)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            builder.setUserAuthenticationParameters(0, KeyProperties.AUTH_BIOMETRIC_STRONG)
        } else {
            @Suppress("DEPRECATION")
            builder.setUserAuthenticationValidityDurationSeconds(-1)
        }

        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, ANDROID_KEYSTORE).apply {
            init(builder.build())
        }.generateKey()
    }

    private fun getOrCreateFallbackKey(): SecretKey {
        val ks = KeyStore.getInstance(ANDROID_KEYSTORE).apply { load(null) }
        (ks.getKey(FALLBACK_UNLOCK_ALIAS, null) as? SecretKey)?.let { return it }
        val spec = KeyGenParameterSpec.Builder(
            FALLBACK_UNLOCK_ALIAS,
            KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT
        )
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .setKeySize(256)
            .build()
        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, ANDROID_KEYSTORE).apply {
            init(spec)
        }.generateKey()
    }
}
