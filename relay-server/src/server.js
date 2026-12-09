import http from 'node:http';
import crypto from 'node:crypto';
import { WebSocketServer, WebSocket } from 'ws';

const MAX_PAYLOAD_BYTES = 64 * 1024;
const HEARTBEAT_INTERVAL_MS = 20_000;
const CHALLENGE_TTL_MS = 60_000;
const RESPONSE_TTL_MS = 30_000;
const PAIR_TTL_MS = 120_000;

function nowMs() {
  return Date.now();
}

function safeJsonParse(raw) {
  try {
    const parsed = JSON.parse(raw);
    return parsed && typeof parsed === 'object' ? parsed : null;
  } catch {
    return null;
  }
}

function sanitizeId(value) {
  if (typeof value !== 'string') return null;
  const trimmed = value.trim();
  if (trimmed.length < 4 || trimmed.length > 128) return null;
  if (!/^[a-zA-Z0-9_-]+$/.test(trimmed)) return null;
  return trimmed;
}

/**
 * Creates a self-contained PulseKey blind relay server instance.
 * All sensitive unlock data (ECDH keys, signatures, AES-GCM ciphertexts)
 * stays end-to-end encrypted between the paired PC and Phone.
 */
export function createRelayServer(options = {}) {
  const challengeTtlMs = options.challengeTtlMs ?? CHALLENGE_TTL_MS;
  const responseTtlMs = options.responseTtlMs ?? RESPONSE_TTL_MS;
  const pairTtlMs = options.pairTtlMs ?? PAIR_TTL_MS;
  const heartbeatMs = options.heartbeatMs ?? HEARTBEAT_INTERVAL_MS;
  const startedAt = nowMs();

  // Active WebSocket endpoints indexed by sanitized IDs
  const pcSockets = new Map();     // pcId -> Set<WebSocket>
  const phoneSockets = new Map();  // phoneId -> Set<WebSocket>
  const pairSockets = new Map();   // pairId -> Set<WebSocket>

  // Short-lived buffered envelopes for sleep/wake/network handoff resilience
  const pendingChallenges = new Map(); // `${phoneId}:${pcId}` -> { envelope, expiresAt }
  const pendingResponses = new Map();  // `${pcId}:${requestId}` -> { envelope, expiresAt }
  const pendingPairMsgs = new Map();   // pairId -> { envelope, expiresAt }

  function addToSetMap(map, key, ws) {
    if (!key) return;
    let set = map.get(key);
    if (!set) {
      set = new Set();
      map.set(key, set);
    }
    set.add(ws);
  }

  function removeFromSetMap(map, key, ws) {
    if (!key) return;
    const set = map.get(key);
    if (!set) return;
    set.delete(ws);
    if (set.size === 0) {
      map.delete(key);
    }
  }

  function sendJson(ws, obj) {
    if (ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify(obj));
      return true;
    }
    return false;
  }

  function broadcastToSet(set, obj) {
    if (!set || set.size === 0) return 0;
    const serialized = JSON.stringify(obj);
    let sent = 0;
    for (const sock of set) {
      if (sock.readyState === WebSocket.OPEN) {
        sock.send(serialized);
        sent++;
      }
    }
    return sent;
  }

  function cleanupExpired() {
    const t = nowMs();
    for (const [k, v] of pendingChallenges) {
      if (v.expiresAt <= t) pendingChallenges.delete(k);
    }
    for (const [k, v] of pendingResponses) {
      if (v.expiresAt <= t) pendingResponses.delete(k);
    }
    for (const [k, v] of pendingPairMsgs) {
      if (v.expiresAt <= t) pendingPairMsgs.delete(k);
    }
  }

  const httpServer = http.createServer((req, res) => {
    const urlPath = (req.url || '/').split('?')[0];
    if (req.method === 'GET' && (urlPath === '/' || urlPath === '/health')) {
      cleanupExpired();
      const body = JSON.stringify({
        service: 'pulsekey-relay',
        status: 'ok',
        uptimeSec: Math.floor((nowMs() - startedAt) / 1000),
        connectedPcs: pcSockets.size,
        connectedPhones: phoneSockets.size,
      });
      res.writeHead(200, {
        'Content-Type': 'application/json',
        'Cache-Control': 'no-store',
      });
      res.end(body);
      return;
    }

    res.writeHead(404, { 'Content-Type': 'application/json' });
    res.end(JSON.stringify({ error: 'Not found' }));
  });

  const wss = new WebSocketServer({
    server: httpServer,
    maxPayload: MAX_PAYLOAD_BYTES,
  });

  function flushPendingForPhone(phoneId, ws) {
    cleanupExpired();
    for (const [key, item] of pendingChallenges) {
      if (key.startsWith(`${phoneId}:`)) {
        sendJson(ws, item.envelope);
      }
    }
  }

  function flushPendingForPc(pcId, ws) {
    cleanupExpired();
    for (const [key, item] of pendingResponses) {
      if (key.startsWith(`${pcId}:`)) {
        sendJson(ws, item.envelope);
        pendingResponses.delete(key);
      }
    }
  }

  function handleRegister(ws, msg) {
    const role = msg.role;
    if (role === 'pc') {
      const pcId = sanitizeId(msg.pcId);
      if (!pcId) {
        sendJson(ws, { type: 'ERROR', error: 'Invalid pcId' });
        return;
      }
      if (ws.meta.pcId && ws.meta.pcId !== pcId) {
        removeFromSetMap(pcSockets, ws.meta.pcId, ws);
      }
      ws.meta.role = 'pc';
      ws.meta.pcId = pcId;
      addToSetMap(pcSockets, pcId, ws);

      const pairId = sanitizeId(msg.pairId);
      if (pairId) {
        if (ws.meta.pairId && ws.meta.pairId !== pairId) {
          removeFromSetMap(pairSockets, ws.meta.pairId, ws);
        }
        ws.meta.pairId = pairId;
        addToSetMap(pairSockets, pairId, ws);
        const queuedPair = pendingPairMsgs.get(pairId);
        if (queuedPair && queuedPair.expiresAt > nowMs()) {
          sendJson(ws, queuedPair.envelope);
          pendingPairMsgs.delete(pairId);
        }
      }

      const phoneId = sanitizeId(msg.phoneId);
      if (phoneId) {
        ws.meta.pairedPhoneId = phoneId;
      }

      const phoneOnline = phoneId ? (phoneSockets.get(phoneId)?.size ?? 0) > 0 : false;
      sendJson(ws, {
        type: 'REGISTERED',
        role: 'pc',
        pcId,
        peerOnline: phoneOnline,
        ts: nowMs(),
      });
      flushPendingForPc(pcId, ws);

      if (phoneId) {
        broadcastToSet(phoneSockets.get(phoneId), {
          type: 'PEER_STATUS',
          pcId,
          online: true,
          ts: nowMs(),
        });
      }
    } else if (role === 'phone') {
      const phoneId = sanitizeId(msg.phoneId);
      if (!phoneId) {
        sendJson(ws, { type: 'ERROR', error: 'Invalid phoneId' });
        return;
      }
      if (ws.meta.phoneId && ws.meta.phoneId !== phoneId) {
        removeFromSetMap(phoneSockets, ws.meta.phoneId, ws);
      }
      ws.meta.role = 'phone';
      ws.meta.phoneId = phoneId;
      addToSetMap(phoneSockets, phoneId, ws);

      const pcIds = Array.isArray(msg.pcIds)
        ? msg.pcIds.map(sanitizeId).filter(Boolean).slice(0, 32)
        : [];
      ws.meta.pcIds = pcIds;

      const onlinePcs = pcIds.filter((id) => (pcSockets.get(id)?.size ?? 0) > 0);
      sendJson(ws, {
        type: 'REGISTERED',
        role: 'phone',
        phoneId,
        onlinePcs,
        ts: nowMs(),
      });
      flushPendingForPhone(phoneId, ws);

      for (const pcId of pcIds) {
        broadcastToSet(pcSockets.get(pcId), {
          type: 'PEER_STATUS',
          phoneId,
          online: true,
          ts: nowMs(),
        });
      }
    } else {
      sendJson(ws, { type: 'ERROR', error: 'Unsupported role' });
    }
  }

  function handleMessage(ws, rawData) {
    const msg = safeJsonParse(rawData.toString('utf8'));
    if (!msg || typeof msg.type !== 'string') {
      sendJson(ws, { type: 'ERROR', error: 'Malformed JSON envelope' });
      return;
    }

    switch (msg.type) {
      case 'PING':
        sendJson(ws, { type: 'PONG', ts: nowMs() });
        return;

      case 'REGISTER':
        handleRegister(ws, msg);
        return;

      case 'PAIR_COMPLETE': {
        const pairId = sanitizeId(msg.pairId);
        if (!pairId) {
          sendJson(ws, { type: 'ERROR', error: 'Invalid pairId' });
          return;
        }
        const targets = pairSockets.get(pairId);
        const delivered = broadcastToSet(targets, msg);
        if (delivered === 0) {
          pendingPairMsgs.set(pairId, {
            envelope: msg,
            expiresAt: nowMs() + pairTtlMs,
          });
        }
        sendJson(ws, { type: 'RELAY_ACK', refType: 'PAIR_COMPLETE', pairId, delivered });
        return;
      }

      case 'PAIR_CONFIRMED': {
        const phoneId = sanitizeId(msg.phoneId);
        if (!phoneId) return;
        broadcastToSet(phoneSockets.get(phoneId), msg);
        return;
      }

      case 'UNLOCK_CHALLENGE': {
        const pcId = sanitizeId(msg.pcId);
        const phoneId = sanitizeId(msg.phoneId);
        const requestId = sanitizeId(msg.requestId);
        if (!pcId || !phoneId || !requestId) {
          sendJson(ws, { type: 'ERROR', error: 'Missing routing ids on UNLOCK_CHALLENGE' });
          return;
        }
        // Keep latest challenge buffered for TTL in case phone reconnects right after wake
        pendingChallenges.set(`${phoneId}:${pcId}`, {
          envelope: msg,
          expiresAt: nowMs() + challengeTtlMs,
        });
        const delivered = broadcastToSet(phoneSockets.get(phoneId), msg);
        sendJson(ws, {
          type: 'RELAY_ACK',
          refType: 'UNLOCK_CHALLENGE',
          requestId,
          delivered,
        });
        return;
      }

      case 'UNLOCK_RESPONSE': {
        const pcId = sanitizeId(msg.pcId);
        const phoneId = sanitizeId(msg.phoneId);
        const requestId = sanitizeId(msg.requestId);
        if (!pcId || !phoneId || !requestId) {
          sendJson(ws, { type: 'ERROR', error: 'Missing routing ids on UNLOCK_RESPONSE' });
          return;
        }
        // Clear pending challenge once answered so a second phone reconnect won't re-prompt
        pendingChallenges.delete(`${phoneId}:${pcId}`);
        const delivered = broadcastToSet(pcSockets.get(pcId), msg);
        if (delivered === 0) {
          pendingResponses.set(`${pcId}:${requestId}`, {
            envelope: msg,
            expiresAt: nowMs() + responseTtlMs,
          });
        }
        sendJson(ws, {
          type: 'RELAY_ACK',
          refType: 'UNLOCK_RESPONSE',
          requestId,
          delivered,
        });
        return;
      }

      case 'UNLOCK_CANCELLED': {
        const pcId = sanitizeId(msg.pcId);
        const phoneId = sanitizeId(msg.phoneId);
        if (!pcId || !phoneId) return;
        pendingChallenges.delete(`${phoneId}:${pcId}`);
        broadcastToSet(phoneSockets.get(phoneId), msg);
        return;
      }

      case 'CHECK_PEER': {
        const pcId = sanitizeId(msg.pcId);
        const phoneId = sanitizeId(msg.phoneId);
        if (ws.meta.role === 'pc' && phoneId) {
          sendJson(ws, {
            type: 'PEER_STATUS',
            phoneId,
            online: (phoneSockets.get(phoneId)?.size ?? 0) > 0,
            ts: nowMs(),
          });
        } else if (ws.meta.role === 'phone' && pcId) {
          sendJson(ws, {
            type: 'PEER_STATUS',
            pcId,
            online: (pcSockets.get(pcId)?.size ?? 0) > 0,
            ts: nowMs(),
          });
        }
        return;
      }

      default:
        sendJson(ws, { type: 'ERROR', error: `Unknown message type: ${msg.type}` });
    }
  }

  wss.on('connection', (ws) => {
    ws.isAlive = true;
    ws.meta = {
      connId: crypto.randomUUID(),
      role: null,
      pcId: null,
      phoneId: null,
      pairId: null,
      pairedPhoneId: null,
      pcIds: [],
    };

    ws.on('pong', () => {
      ws.isAlive = true;
    });

    ws.on('message', (data) => {
      ws.isAlive = true;
      handleMessage(ws, data);
    });

    ws.on('close', () => {
      if (ws.meta.pcId) {
        removeFromSetMap(pcSockets, ws.meta.pcId, ws);
        if (ws.meta.pairedPhoneId && (pcSockets.get(ws.meta.pcId)?.size ?? 0) === 0) {
          broadcastToSet(phoneSockets.get(ws.meta.pairedPhoneId), {
            type: 'PEER_STATUS',
            pcId: ws.meta.pcId,
            online: false,
            ts: nowMs(),
          });
        }
      }
      if (ws.meta.phoneId) {
        removeFromSetMap(phoneSockets, ws.meta.phoneId, ws);
        if ((phoneSockets.get(ws.meta.phoneId)?.size ?? 0) === 0) {
          for (const pcId of ws.meta.pcIds) {
            broadcastToSet(pcSockets.get(pcId), {
              type: 'PEER_STATUS',
              phoneId: ws.meta.phoneId,
              online: false,
              ts: nowMs(),
            });
          }
        }
      }
      if (ws.meta.pairId) {
        removeFromSetMap(pairSockets, ws.meta.pairId, ws);
      }
    });
  });

  const heartbeatTimer = setInterval(() => {
    cleanupExpired();
    for (const ws of wss.clients) {
      if (!ws.isAlive) {
        ws.terminate();
        continue;
      }
      ws.isAlive = false;
      ws.ping();
    }
  }, heartbeatMs);
  heartbeatTimer.unref();

  return {
    httpServer,
    wss,
    async listen(port = 8787, host = '0.0.0.0') {
      await new Promise((resolve) => httpServer.listen(port, host, resolve));
      const address = httpServer.address();
      return typeof address === 'object' && address ? address.port : port;
    },
    async close() {
      clearInterval(heartbeatTimer);
      for (const client of wss.clients) {
        client.terminate();
      }
      await new Promise((resolve) => wss.close(resolve));
      await new Promise((resolve) => httpServer.close(resolve));
    },
  };
}

// Entrypoint when executed directly (`node src/server.js`)
const isMain = process.argv[1] && import.meta.url === new URL(`file://${process.argv[1].replace(/\\/g, '/')}`).href;
if (isMain) {
  const port = Number(process.env.PORT || 8787);
  const host = process.env.HOST || '0.0.0.0';
  const relay = createRelayServer();
  const actualPort = await relay.listen(port, host);
  console.log(`PulseKey E2EE Blind Relay listening on http://${host}:${actualPort} (ws://${host}:${actualPort})`);
}
