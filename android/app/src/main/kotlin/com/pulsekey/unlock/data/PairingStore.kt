package com.pulsekey.unlock.data

import android.content.Context
import android.os.Build
import com.pulsekey.unlock.crypto.KeystoreVault
import com.pulsekey.unlock.crypto.PulseCrypto
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject
import java.security.PrivateKey
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.UUID

data class PairedLaptop(
    val pcId: String,
    val pcName: String,
    val pcSignPubB64: String,
    val lanIps: List<String>,
    val lanPort: Int,
    val udpPort: Int,
    val relayUrl: String,
    val wrappedKUnlockIvB64: String,
    val wrappedKUnlockCtB64: String,
    val usesStrongBioCrypto: Boolean
)

data class PhoneIdentity(
    val phoneId: String,
    val phoneName: String,
    val signPubB64: String,
    val signPriv: PrivateKey
)

data class IncomingChallenge(
    val pcId: String,
    val pcName: String,
    val phoneId: String,
    val username: String,
    val requestId: String,
    val nonceB64: String,
    val ephPcPubB64: String,
    val reason: String,
    val isTest: Boolean,
    val viaTransport: String,
    val receivedAtMs: Long
)

data class ConnectionUiState(
    val pairedLaptop: PairedLaptop? = null,
    val lanConnected: Boolean = false,
    val relayConnected: Boolean = false,
    val pcOnlineOnRelay: Boolean = false,
    val activeChallenge: IncomingChallenge? = null,
    val logs: List<String> = emptyList(),
    val darkTheme: Boolean = true,
    val keepAliveEnabled: Boolean = true
)

object PairingStore {
    private const val PREFS = "pulsekey_store_v1"
    private const val KEY_PHONE_ID = "phone_id"
    private const val KEY_PHONE_PUB = "phone_pub"
    private const val KEY_PHONE_PRIV_IV = "phone_priv_iv"
    private const val KEY_PHONE_PRIV_CT = "phone_priv_ct"
    private const val KEY_LAPTOP_JSON = "laptop_json"
    private const val KEY_XIAOMI_HINT_DISMISSED = "xiaomi_hint_dismissed"
    private const val KEY_DARK_THEME = "dark_theme"
    private const val KEY_KEEP_ALIVE_ENABLED = "keep_alive_enabled"

    fun isDarkTheme(context: Context): Boolean =
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .getBoolean(KEY_DARK_THEME, true)

    fun setDarkTheme(context: Context, dark: Boolean) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .edit()
            .putBoolean(KEY_DARK_THEME, dark)
            .apply()
        _state.value = _state.value.copy(darkTheme = dark)
    }

    fun isKeepAliveEnabled(context: Context): Boolean =
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .getBoolean(KEY_KEEP_ALIVE_ENABLED, true)

    fun setKeepAliveEnabled(context: Context, enabled: Boolean) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .edit()
            .putBoolean(KEY_KEEP_ALIVE_ENABLED, enabled)
            .apply()
        _state.value = _state.value.copy(keepAliveEnabled = enabled)
    }

    fun isXiaomiHintDismissed(context: Context): Boolean =
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .getBoolean(KEY_XIAOMI_HINT_DISMISSED, false)

    fun setXiaomiHintDismissed(context: Context, dismissed: Boolean) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .edit()
            .putBoolean(KEY_XIAOMI_HINT_DISMISSED, dismissed)
            .apply()
    }

    fun normalizeRelayUrl(raw: String): String {
        val trimmed = raw.trim().trimEnd('/')
        if (trimmed.isEmpty()) return ""
        return when {
            trimmed.startsWith("https://", ignoreCase = true) -> "wss://" + trimmed.substring(8)
            trimmed.startsWith("http://", ignoreCase = true) -> "ws://" + trimmed.substring(7)
            trimmed.startsWith("wss://", ignoreCase = true) || trimmed.startsWith("ws://", ignoreCase = true) -> trimmed
            else -> "wss://$trimmed"
        }
    }

    private val _state = MutableStateFlow(ConnectionUiState())
    val state: StateFlow<ConnectionUiState> = _state.asStateFlow()

    @Synchronized
    fun init(context: Context) {
        val dark = isDarkTheme(context)
        val keepAlive = isKeepAliveEnabled(context)
        val cur = _state.value
        val laptop = cur.pairedLaptop ?: loadLaptop(context)
        if (cur.pairedLaptop != laptop || cur.darkTheme != dark || cur.keepAliveEnabled != keepAlive) {
            _state.value = cur.copy(
                pairedLaptop = laptop,
                darkTheme = dark,
                keepAliveEnabled = keepAlive
            )
        }
    }

    @Synchronized
    fun getOrCreatePhoneIdentity(context: Context): PhoneIdentity {
        val prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        val existingId = prefs.getString(KEY_PHONE_ID, null)
        val existingPub = prefs.getString(KEY_PHONE_PUB, null)
        val existingIv = prefs.getString(KEY_PHONE_PRIV_IV, null)
        val existingCt = prefs.getString(KEY_PHONE_PRIV_CT, null)
        val phoneName = "${Build.MANUFACTURER.replaceFirstChar { it.uppercase() }} ${Build.MODEL}"

        if (existingId != null && existingPub != null && existingIv != null && existingCt != null) {
            try {
                val pkcs8 = KeystoreVault.unwrapAppSecret(existingIv, existingCt)
                val priv = PulseCrypto.pkcs8ToEcPrivateKey(pkcs8)
                pkcs8.fill(0)
                return PhoneIdentity(existingId, phoneName, existingPub, priv)
            } catch (_: Exception) {
                // Regenerate if keystore was wiped
            }
        }

        val kp = PulseCrypto.generateEcP256KeyPair()
        val pubB64 = PulseCrypto.b64UrlEncode(PulseCrypto.ecPublicKeyToRaw65(kp.public))
        val pkcs8 = kp.private.encoded
        val (ivB64, ctB64) = KeystoreVault.wrapAppSecret(pkcs8)
        pkcs8.fill(0)
        val newId = "phone_" + UUID.randomUUID().toString().replace("-", "").take(20)

        prefs.edit()
            .putString(KEY_PHONE_ID, newId)
            .putString(KEY_PHONE_PUB, pubB64)
            .putString(KEY_PHONE_PRIV_IV, ivB64)
            .putString(KEY_PHONE_PRIV_CT, ctB64)
            .apply()

        return PhoneIdentity(newId, phoneName, pubB64, kp.private)
    }

    fun saveLaptop(context: Context, laptop: PairedLaptop) {
        val arr = JSONArray()
        laptop.lanIps.forEach { arr.put(it) }
        val json = JSONObject().apply {
            put("pcId", laptop.pcId)
            put("pcName", laptop.pcName)
            put("pcSignPubB64", laptop.pcSignPubB64)
            put("lanIps", arr)
            put("lanPort", laptop.lanPort)
            put("udpPort", laptop.udpPort)
            put("relayUrl", laptop.relayUrl)
            put("wrappedKUnlockIvB64", laptop.wrappedKUnlockIvB64)
            put("wrappedKUnlockCtB64", laptop.wrappedKUnlockCtB64)
            put("usesStrongBioCrypto", laptop.usesStrongBioCrypto)
        }
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .edit()
            .putString(KEY_LAPTOP_JSON, json.toString())
            .apply()
        _state.value = _state.value.copy(pairedLaptop = laptop)
    }

    fun updateRelayUrl(context: Context, newRelayUrl: String) {
        val cur = loadLaptop(context) ?: return
        saveLaptop(context, cur.copy(relayUrl = normalizeRelayUrl(newRelayUrl)))
    }

    fun updateLanIps(context: Context, ips: List<String>) {
        val cur = loadLaptop(context) ?: return
        val merged = (ips + cur.lanIps).distinct().take(6)
        if (merged != cur.lanIps) {
            saveLaptop(context, cur.copy(lanIps = merged))
        }
    }

    fun clearLaptop(context: Context) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .edit()
            .remove(KEY_LAPTOP_JSON)
            .apply()
        _state.value = _state.value.copy(
            pairedLaptop = null,
            lanConnected = false,
            relayConnected = false,
            pcOnlineOnRelay = false,
            activeChallenge = null
        )
    }

    fun loadLaptop(context: Context): PairedLaptop? {
        val raw = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            .getString(KEY_LAPTOP_JSON, null) ?: return null
        return try {
            val obj = JSONObject(raw)
            val arr = obj.optJSONArray("lanIps") ?: JSONArray()
            val ips = buildList {
                for (i in 0 until arr.length()) add(arr.getString(i))
            }
            PairedLaptop(
                pcId = obj.getString("pcId"),
                pcName = obj.getString("pcName"),
                pcSignPubB64 = obj.getString("pcSignPubB64"),
                lanIps = ips,
                lanPort = obj.optInt("lanPort", 49820),
                udpPort = obj.optInt("udpPort", 49821),
                relayUrl = obj.optString("relayUrl", ""),
                wrappedKUnlockIvB64 = obj.getString("wrappedKUnlockIvB64"),
                wrappedKUnlockCtB64 = obj.getString("wrappedKUnlockCtB64"),
                usesStrongBioCrypto = obj.optBoolean("usesStrongBioCrypto", true)
            )
        } catch (_: Exception) {
            null
        }
    }

    fun setLanConnected(connected: Boolean) {
        _state.value = _state.value.copy(lanConnected = connected)
    }

    fun setRelayState(connected: Boolean, pcOnline: Boolean = _state.value.pcOnlineOnRelay) {
        _state.value = _state.value.copy(relayConnected = connected, pcOnlineOnRelay = pcOnline)
    }

    fun setPcOnline(online: Boolean) {
        _state.value = _state.value.copy(pcOnlineOnRelay = online)
    }

    fun setActiveChallenge(challenge: IncomingChallenge?) {
        _state.value = _state.value.copy(activeChallenge = challenge)
    }

    fun appendLog(msg: String) {
        val ts = SimpleDateFormat("HH:mm:ss", Locale.US).format(Date())
        val line = "[$ts] $msg"
        val updated = (_state.value.logs + line).takeLast(60)
        _state.value = _state.value.copy(logs = updated)
    }
}
