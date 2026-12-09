package com.pulsekey.unlock.network

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.Uri
import android.net.wifi.WifiManager
import com.pulsekey.unlock.crypto.KeystoreVault
import com.pulsekey.unlock.crypto.PulseCrypto
import com.pulsekey.unlock.data.IncomingChallenge
import com.pulsekey.unlock.data.PairedLaptop
import com.pulsekey.unlock.data.PairingStore
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response
import okhttp3.WebSocket
import okhttp3.WebSocketListener
import org.json.JSONArray
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.util.Collections
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.abs

data class QrPairPayload(
    val pcId: String,
    val pcName: String,
    val pcSignPubB64: String,
    val pairId: String,
    val pairSecretB64: String,
    val lanPort: Int,
    val udpPort: Int,
    val relayUrl: String,
    val lanIps: List<String>
)

object PulseKeyConnectionManager {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    private val client = OkHttpClient.Builder()
        .connectTimeout(5, TimeUnit.SECONDS)
        .readTimeout(0, TimeUnit.MILLISECONDS)
        .pingInterval(20, TimeUnit.SECONDS)
        .build()

    private var appContext: Context? = null
    private var challengeCallback: ((IncomingChallenge) -> Unit)? = null
    private var cancelCallback: ((String) -> Unit)? = null

    private val running = AtomicBoolean(false)
    private var relayJob: Job? = null
    private var lanJob: Job? = null
    private var udpWakeJob: Job? = null
    private var netCallback: ConnectivityManager.NetworkCallback? = null

    @Volatile
    private var relayWs: WebSocket? = null

    @Volatile
    private var lanWs: WebSocket? = null

    private val seenRequestIds = Collections.synchronizedSet(LinkedHashSet<String>())

    private val httpClient = OkHttpClient.Builder()
        .connectTimeout(15, TimeUnit.SECONDS)
        .readTimeout(20, TimeUnit.SECONDS)
        .build()

    fun buildRelayHealthUrl(relayUrl: String): String? {
        val trimmed = relayUrl.trim()
        if (trimmed.isEmpty()) return null
        val httpBase = when {
            trimmed.startsWith("wss://", ignoreCase = true) -> "https://" + trimmed.substring(6)
            trimmed.startsWith("ws://", ignoreCase = true) -> "http://" + trimmed.substring(5)
            trimmed.startsWith("https://", ignoreCase = true) || trimmed.startsWith("http://", ignoreCase = true) -> trimmed
            else -> return null
        }
        val uri = Uri.parse(httpBase)
        val scheme = uri.scheme ?: return null
        val authority = uri.encodedAuthority ?: return null
        return "$scheme://$authority/health"
    }

    fun pingRelayHealthBlocking(context: Context): Boolean {
        val laptop = PairingStore.loadLaptop(context) ?: return false
        val healthUrl = buildRelayHealthUrl(laptop.relayUrl) ?: return false
        return try {
            val req = Request.Builder().url(healthUrl).get().build()
            httpClient.newCall(req).execute().use { resp ->
                val ok = resp.isSuccessful
                if (ok) {
                    PairingStore.appendLog("Relay keep-alive ping OK (200)")
                } else {
                    PairingStore.appendLog("Relay keep-alive ping HTTP ${resp.code}")
                }
                ok
            }
        } catch (e: Exception) {
            PairingStore.appendLog("Relay keep-alive failed: ${e.message}")
            false
        }
    }

    fun parseQrUri(rawInput: String): QrPairPayload? {
        return try {
            val trimmed = rawInput.trim()
            val jsonStr = when {
                trimmed.startsWith("pulsekey://", ignoreCase = true) -> {
                    val uri = Uri.parse(trimmed)
                    val d = uri.getQueryParameter("d") ?: return null
                    String(PulseCrypto.b64UrlDecode(d), Charsets.UTF_8)
                }
                trimmed.startsWith("{") -> trimmed
                else -> String(PulseCrypto.b64UrlDecode(trimmed), Charsets.UTF_8)
            }
            val obj = JSONObject(jsonStr)
            val arr = obj.optJSONArray("lanIps") ?: JSONArray()
            val ips = buildList {
                for (i in 0 until arr.length()) add(arr.getString(i))
            }
            QrPairPayload(
                pcId = obj.getString("pcId"),
                pcName = obj.optString("pcName", "Windows Laptop"),
                pcSignPubB64 = obj.getString("pcSignPub"),
                pairId = obj.getString("pairId"),
                pairSecretB64 = obj.getString("pairSecret"),
                lanPort = obj.optInt("lanPort", 49820),
                udpPort = obj.optInt("udpPort", 49821),
                relayUrl = obj.optString("relayUrl", ""),
                lanIps = ips
            )
        } catch (_: Exception) {
            null
        }
    }

    fun start(
        context: Context,
        onChallenge: (IncomingChallenge) -> Unit,
        onCancelled: (String) -> Unit
    ) {
        appContext = context.applicationContext
        challengeCallback = onChallenge
        cancelCallback = onCancelled
        PairingStore.init(context.applicationContext)

        if (running.compareAndSet(false, true)) {
            registerNetworkCallback(context.applicationContext)
            restartLoops()
        } else if (relayJob?.isActive != true && lanJob?.isActive != true) {
            restartLoops()
        }
    }

    fun restartLoops() {
        val ctx = appContext ?: return
        relayJob?.cancel()
        lanJob?.cancel()
        udpWakeJob?.cancel()
        closeSockets()

        val laptop = PairingStore.loadLaptop(ctx) ?: return
        val identity = PairingStore.getOrCreatePhoneIdentity(ctx)

        if (laptop.relayUrl.isNotBlank()) {
            relayJob = scope.launch { runRelayLoop(ctx, laptop, identity.phoneId) }
        } else {
            PairingStore.setRelayState(false, false)
        }
        lanJob = scope.launch { runLanLoop(ctx, laptop, identity.phoneId) }
        udpWakeJob = scope.launch { runUdpWakeListener(ctx, laptop) }
    }

    fun stop() {
        running.set(false)
        relayJob?.cancel()
        lanJob?.cancel()
        udpWakeJob?.cancel()
        closeSockets()
        appContext?.let { ctx ->
            netCallback?.let { cb ->
                runCatching {
                    val cm = ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
                    cm.unregisterNetworkCallback(cb)
                }
            }
        }
        netCallback = null
    }

    private fun closeSockets() {
        runCatching { relayWs?.close(1000, "restarting") }
        runCatching { lanWs?.close(1000, "restarting") }
        relayWs = null
        lanWs = null
        PairingStore.setLanConnected(false)
        PairingStore.setRelayState(false, false)
    }

    private fun registerNetworkCallback(ctx: Context) {
        val cm = ctx.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
        val cb = object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: Network) {
                val laptop = PairingStore.loadLaptop(ctx) ?: return
                PairingStore.appendLog("Network changed/available — reconnecting")
                if (relayWs == null && laptop.relayUrl.isNotBlank()) {
                    relayJob?.cancel()
                    val id = PairingStore.getOrCreatePhoneIdentity(ctx)
                    relayJob = scope.launch { runRelayLoop(ctx, laptop, id.phoneId) }
                }
                if (lanWs == null) {
                    lanJob?.cancel()
                    val id = PairingStore.getOrCreatePhoneIdentity(ctx)
                    lanJob = scope.launch { runLanLoop(ctx, laptop, id.phoneId) }
                }
            }
        }
        val req = NetworkRequest.Builder()
            .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
            .build()
        runCatching { cm.registerNetworkCallback(req, cb) }
        netCallback = cb
    }

    fun completePairing(
        context: Context,
        qr: QrPairPayload,
        wrappedBlob: KeystoreVault.WrappedBlob,
        kUnlock: ByteArray,
        onFinished: (Result<PairedLaptop>) -> Unit
    ) {
        scope.launch {
            val identity = PairingStore.getOrCreatePhoneIdentity(context)
            val pairSecret = PulseCrypto.b64UrlDecode(qr.pairSecretB64)
            val iv = PulseCrypto.randomBytes(12)
            val innerJson = JSONObject().apply {
                put("phoneId", identity.phoneId)
                put("phoneName", identity.phoneName)
                put("phoneSignPub", identity.signPubB64)
                put("kUnlock", PulseCrypto.b64UrlEncode(kUnlock))
            }.toString()
            val ct = PulseCrypto.aesGcmEncrypt(
                pairSecret,
                iv,
                "PULSEKEY_PAIR_V1|${qr.pairId}".toByteArray(Charsets.UTF_8),
                innerJson.toByteArray(Charsets.UTF_8)
            )
            kUnlock.fill(0)
            pairSecret.fill(0)

            val packet = JSONObject().apply {
                put("type", "PAIR_COMPLETE")
                put("pairId", qr.pairId)
                put("iv", PulseCrypto.b64UrlEncode(iv))
                put("ct", PulseCrypto.b64UrlEncode(ct))
            }.toString()

            val confirmed = AtomicBoolean(false)
            val fatalError = AtomicReference<String?>(null)
            val sockets = Collections.synchronizedList(mutableListOf<WebSocket>())

            fun finishSuccess() {
                if (!confirmed.compareAndSet(false, true)) return
                val laptop = PairedLaptop(
                    pcId = qr.pcId,
                    pcName = qr.pcName,
                    pcSignPubB64 = qr.pcSignPubB64,
                    lanIps = qr.lanIps,
                    lanPort = qr.lanPort,
                    udpPort = qr.udpPort,
                    relayUrl = PairingStore.normalizeRelayUrl(qr.relayUrl),
                    wrappedKUnlockIvB64 = wrappedBlob.ivB64,
                    wrappedKUnlockCtB64 = wrappedBlob.ctB64,
                    usesStrongBioCrypto = wrappedBlob.usesStrongBioCrypto
                )
                PairingStore.saveLaptop(context, laptop)
                PairingStore.appendLog("Paired with ${qr.pcName} (${qr.pcId})")
                sockets.forEach { runCatching { it.close(1000, "paired") } }
                onFinished(Result.success(laptop))
            }

            fun openPairSocket(url: String, isRelay: Boolean) {
                PairingStore.appendLog("Pairing via ${if (isRelay) "Relay" else url}...")
                val req = Request.Builder().url(url).build()
                val ws = client.newWebSocket(req, object : WebSocketListener() {
                    override fun onOpen(webSocket: WebSocket, response: Response) {
                        if (isRelay) {
                            val reg = JSONObject().apply {
                                put("type", "REGISTER")
                                put("role", "phone")
                                put("phoneId", identity.phoneId)
                                put("pcIds", JSONArray().put(qr.pcId))
                            }.toString()
                            webSocket.send(reg)
                        }
                        webSocket.send(packet)
                    }

                    override fun onMessage(webSocket: WebSocket, text: String) {
                        val obj = runCatching { JSONObject(text) }.getOrNull() ?: return
                        when (obj.optString("type")) {
                            "PAIR_CONFIRMED" -> {
                                if (obj.optString("pcId") == qr.pcId) {
                                    finishSuccess()
                                }
                            }
                            "PAIR_ERROR" -> {
                                val reason = obj.optString("error", "Laptop rejected pairing session.")
                                PairingStore.appendLog("PAIR_ERROR: $reason")
                                fatalError.set(reason)
                            }
                        }
                    }

                    override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) {
                        PairingStore.appendLog("Pair socket failed ($url): ${t.message}")
                    }
                })
                sockets.add(ws)
            }

            // Try all LAN IPs + UDP discovery + Internet Relay simultaneously
            val discoveredIps = discoverLanPcIps(context, qr.pcId, qr.udpPort)
            val allLanIps = (qr.lanIps + discoveredIps).distinct()
            allLanIps.forEach { ip ->
                openPairSocket("ws://$ip:${qr.lanPort}", isRelay = false)
            }
            val normRelay = PairingStore.normalizeRelayUrl(qr.relayUrl)
            if (normRelay.isNotBlank()) {
                openPairSocket(normRelay, isRelay = true)
            }

            val deadline = System.currentTimeMillis() + 15_000L
            while (!confirmed.get() && fatalError.get() == null && System.currentTimeMillis() < deadline) {
                delay(150)
            }
            if (!confirmed.get()) {
                sockets.forEach { runCatching { it.close(1000, "done") } }
                val msg = fatalError.get() ?: "Pairing timed out. Ensure phone & laptop share Wi-Fi or both use Internet Relay."
                onFinished(Result.failure(IllegalStateException(msg)))
            }
        }
    }

    fun sendUnlockResponse(
        context: Context,
        challenge: IncomingChallenge,
        kUnlock: ByteArray?,
        approve: Boolean
    ) {
        scope.launch {
            val laptop = PairingStore.loadLaptop(context) ?: return@launch
            val identity = PairingStore.getOrCreatePhoneIdentity(context)

            val ephPhone = PulseCrypto.generateEcP256KeyPair()
            val ephPhonePubB64 = PulseCrypto.b64UrlEncode(PulseCrypto.ecPublicKeyToRaw65(ephPhone.public))
            val shared = PulseCrypto.ecdhSharedSecret(
                ephPhone.private,
                PulseCrypto.b64UrlDecode(challenge.ephPcPubB64)
            )
            val nonceBytes = PulseCrypto.b64UrlDecode(challenge.nonceB64)
            val aesKey = PulseCrypto.hkdfSha256(
                shared,
                nonceBytes,
                "pulsekey-unlock-v1".toByteArray(Charsets.UTF_8),
                32
            )
            shared.fill(0)

            val inner = JSONObject().apply {
                put("requestId", challenge.requestId)
                put("nonce", challenge.nonceB64)
                put("approve", approve)
                if (approve && kUnlock != null) {
                    put("kUnlock", PulseCrypto.b64UrlEncode(kUnlock))
                }
            }.toString()
            kUnlock?.fill(0)

            val iv = PulseCrypto.randomBytes(12)
            val aad = "${challenge.requestId}|${challenge.pcId}|${challenge.phoneId}".toByteArray(Charsets.UTF_8)
            val ct = PulseCrypto.aesGcmEncrypt(aesKey, iv, aad, inner.toByteArray(Charsets.UTF_8))
            aesKey.fill(0)

            val ivB64 = PulseCrypto.b64UrlEncode(iv)
            val ctB64 = PulseCrypto.b64UrlEncode(ct)
            val sigInput = "PULSEKEY_RESPONSE_V1|${challenge.pcId}|${challenge.phoneId}|${challenge.requestId}|${challenge.nonceB64}|$ephPhonePubB64|$ivB64|$ctB64"
            val sig = PulseCrypto.ecdsaSignP1363(identity.signPriv, sigInput.toByteArray(Charsets.UTF_8))

            val envelope = JSONObject().apply {
                put("type", "UNLOCK_RESPONSE")
                put("version", 1)
                put("pcId", challenge.pcId)
                put("phoneId", challenge.phoneId)
                put("requestId", challenge.requestId)
                put("ephPhonePub", ephPhonePubB64)
                put("iv", ivB64)
                put("ct", ctB64)
                put("sig", PulseCrypto.b64UrlEncode(sig))
            }.toString()

            var sent = false
            if (lanWs?.send(envelope) == true) sent = true
            if (relayWs?.send(envelope) == true) sent = true

            if (!sent && laptop.relayUrl.isNotBlank()) {
                // One-shot fallback send over Relay if persistent socket was transitioning
                val req = Request.Builder().url(laptop.relayUrl).build()
                client.newWebSocket(req, object : WebSocketListener() {
                    override fun onOpen(webSocket: WebSocket, response: Response) {
                        webSocket.send(envelope)
                        scope.launch {
                            delay(2000)
                            webSocket.close(1000, "done")
                        }
                    }
                })
            }

            PairingStore.setActiveChallenge(null)
            PairingStore.appendLog(
                if (approve) "Sent biometric approval for ${challenge.pcName}" else "Denied unlock for ${challenge.pcName}"
            )
        }
    }

    private suspend fun runRelayLoop(ctx: Context, laptop: PairedLaptop, phoneId: String) {
        var backoffMs = 1000L
        while (scope.isActive && running.get()) {
            val closed = AtomicBoolean(false)
            val req = Request.Builder().url(laptop.relayUrl).build()
            val ws = client.newWebSocket(req, object : WebSocketListener() {
                override fun onOpen(webSocket: WebSocket, response: Response) {
                    backoffMs = 1000L
                    relayWs = webSocket
                    val reg = JSONObject().apply {
                        put("type", "REGISTER")
                        put("role", "phone")
                        put("phoneId", phoneId)
                        put("pcIds", JSONArray().put(laptop.pcId))
                    }.toString()
                    webSocket.send(reg)
                    PairingStore.setRelayState(true)
                    PairingStore.appendLog("Connected to Internet Relay")
                }

                override fun onMessage(webSocket: WebSocket, text: String) {
                    handleIncomingText(ctx, text, "Internet Relay")
                }

                override fun onClosed(webSocket: WebSocket, code: Int, reason: String) {
                    if (relayWs === webSocket) relayWs = null
                    PairingStore.setRelayState(false, false)
                    closed.set(true)
                }

                override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) {
                    if (relayWs === webSocket) relayWs = null
                    PairingStore.setRelayState(false, false)
                    closed.set(true)
                }
            })

            var ticks = 0
            while (scope.isActive && running.get() && !closed.get()) {
                delay(1000)
                ticks++
                if (ticks % 25 == 0 && !closed.get()) {
                    runCatching { ws.send("""{"type":"PING"}""") }
                }
                if (ticks % 780 == 0 && !closed.get()) {
                    scope.launch { pingRelayHealthBlocking(ctx) }
                }
            }
            runCatching { ws.cancel() }
            if (!scope.isActive || !running.get()) break
            delay(backoffMs)
            backoffMs = minOf(backoffMs * 2, 10_000L)
        }
    }

    private suspend fun runLanLoop(ctx: Context, laptop: PairedLaptop, phoneId: String) {
        while (scope.isActive && running.get()) {
            val discovered = discoverLanPcIps(ctx, laptop.pcId, laptop.udpPort)
            if (discovered.isNotEmpty()) {
                PairingStore.updateLanIps(ctx, discovered)
            }
            val candidates = (discovered + (PairingStore.loadLaptop(ctx)?.lanIps ?: laptop.lanIps)).distinct()
            var connectedSuccessfully = false

            for (ip in candidates) {
                if (!scope.isActive || !running.get()) break
                val closed = AtomicBoolean(false)
                val opened = AtomicBoolean(false)
                val req = Request.Builder().url("ws://$ip:${laptop.lanPort}").build()
                val ws = client.newWebSocket(req, object : WebSocketListener() {
                    override fun onOpen(webSocket: WebSocket, response: Response) {
                        opened.set(true)
                        lanWs = webSocket
                        val hello = JSONObject().apply {
                            put("type", "LAN_HELLO")
                            put("phoneId", phoneId)
                        }.toString()
                        webSocket.send(hello)
                        PairingStore.setLanConnected(true)
                        PairingStore.appendLog("Connected directly on LAN ($ip)")
                    }

                    override fun onMessage(webSocket: WebSocket, text: String) {
                        handleIncomingText(ctx, text, "LAN ($ip)")
                    }

                    override fun onClosed(webSocket: WebSocket, code: Int, reason: String) {
                        if (lanWs === webSocket) lanWs = null
                        PairingStore.setLanConnected(false)
                        closed.set(true)
                    }

                    override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) {
                        if (lanWs === webSocket) lanWs = null
                        PairingStore.setLanConnected(false)
                        closed.set(true)
                    }
                })

                val waitStart = System.currentTimeMillis()
                while (!opened.get() && !closed.get() && System.currentTimeMillis() - waitStart < 2500) {
                    delay(100)
                }
                if (opened.get()) {
                    connectedSuccessfully = true
                    while (scope.isActive && running.get() && !closed.get()) {
                        delay(1000)
                    }
                    runCatching { ws.cancel() }
                    break
                } else {
                    runCatching { ws.cancel() }
                }
            }
            delay(if (connectedSuccessfully) 2000L else 6000L)
        }
    }

    private suspend fun runUdpWakeListener(ctx: Context, laptop: PairedLaptop) {
        val wifi = ctx.applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager
        val lock = wifi?.createMulticastLock("PulseKeyUdpWake")?.apply { setReferenceCounted(false) }
        runCatching { lock?.acquire() }
        var sock: DatagramSocket? = null
        try {
            sock = DatagramSocket(null).apply {
                reuseAddress = true
                bind(InetSocketAddress(laptop.udpPort))
                soTimeout = 3000
            }
            val buf = ByteArray(1024)
            while (scope.isActive && running.get()) {
                val pkt = DatagramPacket(buf, buf.size)
                try {
                    sock.receive(pkt)
                    val msg = String(pkt.data, 0, pkt.length, Charsets.UTF_8)
                    if (msg.startsWith("PULSEKEY_WAKE|") && lanWs == null) {
                        val ip = pkt.address?.hostAddress
                        if (!ip.isNullOrBlank()) {
                            PairingStore.updateLanIps(ctx, listOf(ip))
                        }
                        lanJob?.cancel()
                        val id = PairingStore.getOrCreatePhoneIdentity(ctx)
                        lanJob = scope.launch { runLanLoop(ctx, PairingStore.loadLaptop(ctx) ?: laptop, id.phoneId) }
                    }
                } catch (_: Exception) {
                    // socket timeout, loop cleanly
                }
            }
        } catch (_: Exception) {
        } finally {
            runCatching { sock?.close() }
            runCatching { if (lock?.isHeld == true) lock.release() }
        }
    }

    private fun discoverLanPcIps(ctx: Context, targetPcId: String, udpPort: Int): List<String> {
        val found = mutableListOf<String>()
        var sock: DatagramSocket? = null
        try {
            sock = DatagramSocket().apply {
                broadcast = true
                soTimeout = 900
            }
            val payload = "PULSEKEY_DISCOVER".toByteArray(Charsets.UTF_8)
            val targets = getBroadcastAddresses(ctx) + InetAddress.getByName("255.255.255.255")
            for (addr in targets.distinct()) {
                runCatching {
                    sock.send(DatagramPacket(payload, payload.size, addr, udpPort))
                }
            }
            val buf = ByteArray(2048)
            val deadline = System.currentTimeMillis() + 900L
            while (System.currentTimeMillis() < deadline) {
                val pkt = DatagramPacket(buf, buf.size)
                try {
                    sock.receive(pkt)
                    val obj = JSONObject(String(pkt.data, 0, pkt.length, Charsets.UTF_8))
                    if (obj.optString("type") == "DISCOVER_REPLY" &&
                        obj.optString("pcId") == targetPcId
                    ) {
                        pkt.address?.hostAddress?.let { found.add(it) }
                    }
                } catch (_: Exception) {
                    break
                }
            }
        } catch (_: Exception) {
        } finally {
            runCatching { sock?.close() }
        }
        return found.distinct()
    }

    private fun getBroadcastAddresses(ctx: Context): List<InetAddress> {
        val out = mutableListOf<InetAddress>()
        runCatching {
            val interfaces = NetworkInterface.getNetworkInterfaces() ?: return@runCatching
            for (ni in Collections.list(interfaces)) {
                if (ni.isLoopback || !ni.isUp) continue
                for (ia in ni.interfaceAddresses) {
                    ia.broadcast?.let { out.add(it) }
                }
            }
        }
        return out
    }

    private fun handleIncomingText(ctx: Context, text: String, viaTransport: String) {
        val obj = runCatching { JSONObject(text) }.getOrNull() ?: return
        when (obj.optString("type")) {
            "REGISTERED" -> {
                val onlineArr = obj.optJSONArray("onlinePcs") ?: JSONArray()
                val laptop = PairingStore.loadLaptop(ctx)
                var online = false
                if (laptop != null) {
                    for (i in 0 until onlineArr.length()) {
                        if (onlineArr.optString(i) == laptop.pcId) online = true
                    }
                }
                PairingStore.setPcOnline(online)
            }

            "PEER_STATUS" -> {
                val laptop = PairingStore.loadLaptop(ctx)
                if (laptop != null && obj.optString("pcId") == laptop.pcId) {
                    PairingStore.setPcOnline(obj.optBoolean("online", false))
                }
            }

            "UNLOCK_CANCELLED" -> {
                val reqId = obj.optString("requestId")
                if (PairingStore.state.value.activeChallenge?.requestId == reqId) {
                    PairingStore.setActiveChallenge(null)
                    cancelCallback?.invoke(reqId)
                }
            }

            "UNLOCK_CHALLENGE" -> {
                val laptop = PairingStore.loadLaptop(ctx) ?: return
                val identity = PairingStore.getOrCreatePhoneIdentity(ctx)

                val pcId = obj.optString("pcId")
                val phoneId = obj.optString("phoneId")
                val requestId = obj.optString("requestId")
                val nonce = obj.optString("nonce")
                val ephPcPub = obj.optString("ephPcPub")
                val ts = obj.optLong("ts", 0L)
                val sigB64 = obj.optString("sig")

                if (pcId != laptop.pcId || phoneId != identity.phoneId || requestId.isBlank()) return
                if (abs(System.currentTimeMillis() - ts) > 180_000L) {
                    PairingStore.appendLog("Ignored expired challenge ($requestId)")
                    return
                }

                val sigInput = "PULSEKEY_CHALLENGE_V1|$pcId|$phoneId|$requestId|$nonce|$ephPcPub|$ts"
                val sigValid = PulseCrypto.ecdsaVerifyP1363(
                    PulseCrypto.b64UrlDecode(laptop.pcSignPubB64),
                    sigInput.toByteArray(Charsets.UTF_8),
                    PulseCrypto.b64UrlDecode(sigB64)
                )
                if (!sigValid) {
                    PairingStore.appendLog("WARNING: Invalid PC signature on $requestId!")
                    return
                }

                synchronized(seenRequestIds) {
                    if (!seenRequestIds.add(requestId)) return
                    if (seenRequestIds.size > 128) {
                        val first = seenRequestIds.firstOrNull()
                        if (first != null) seenRequestIds.remove(first)
                    }
                }

                val challenge = IncomingChallenge(
                    pcId = pcId,
                    pcName = obj.optString("pcName", laptop.pcName),
                    phoneId = phoneId,
                    username = obj.optString("username", ""),
                    requestId = requestId,
                    nonceB64 = nonce,
                    ephPcPubB64 = ephPcPub,
                    reason = obj.optString("reason", "Lock screen"),
                    isTest = obj.optBoolean("isTest", false),
                    viaTransport = viaTransport,
                    receivedAtMs = System.currentTimeMillis()
                )
                PairingStore.setActiveChallenge(challenge)
                PairingStore.appendLog("Unlock prompt (${challenge.reason}) via $viaTransport")
                challengeCallback?.invoke(challenge)
            }
        }
    }
}
