import test from 'node:test';
import assert from 'node:assert/strict';
import { WebSocket } from 'ws';
import { createRelayServer } from '../src/server.js';

function connectClient(url) {
  return new Promise((resolve, reject) => {
    const ws = new WebSocket(url);
    const queue = [];
    const waiters = [];

    ws.on('message', (data) => {
      const parsed = JSON.parse(data.toString('utf8'));
      if (waiters.length > 0) {
        const waiter = waiters.shift();
        waiter(parsed);
      } else {
        queue.push(parsed);
      }
    });

    ws.nextMessage = (timeoutMs = 2000) => {
      if (queue.length > 0) {
        return Promise.resolve(queue.shift());
      }
      return new Promise((res, rej) => {
        const timer = setTimeout(() => {
          const idx = waiters.indexOf(onMsg);
          if (idx >= 0) waiters.splice(idx, 1);
          rej(new Error('Timed out waiting for WebSocket message'));
        }, timeoutMs);
        const onMsg = (msg) => {
          clearTimeout(timer);
          res(msg);
        };
        waiters.push(onMsg);
      });
    };

    ws.sendJson = (obj) => ws.send(JSON.stringify(obj));

    ws.on('open', () => resolve(ws));
    ws.on('error', reject);
  });
}

test('health endpoint returns ok', async () => {
  const relay = createRelayServer();
  const port = await relay.listen(0, '127.0.0.1');
  try {
    const res = await fetch(`http://127.0.0.1:${port}/health`);
    assert.equal(res.status, 200);
    const data = await res.json();
    assert.equal(data.status, 'ok');
    assert.equal(data.service, 'pulsekey-relay');
  } finally {
    await relay.close();
  }
});

test('routes pairing, live challenge, and response end-to-end', async () => {
  const relay = createRelayServer();
  const port = await relay.listen(0, '127.0.0.1');
  const url = `ws://127.0.0.1:${port}`;
  let pc;
  let phone;
  try {
    pc = await connectClient(url);
    pc.sendJson({ type: 'REGISTER', role: 'pc', pcId: 'pc_1234', pairId: 'pair_abcd' });
    const pcReg = await pc.nextMessage();
    assert.equal(pcReg.type, 'REGISTERED');

    phone = await connectClient(url);
    phone.sendJson({ type: 'REGISTER', role: 'phone', phoneId: 'phone_9999', pcIds: ['pc_1234'] });
    const phoneReg = await phone.nextMessage();
    assert.equal(phoneReg.type, 'REGISTERED');
    assert.deepEqual(phoneReg.onlinePcs, ['pc_1234']);

    const peerStatus = await pc.nextMessage();
    assert.equal(peerStatus.type, 'PEER_STATUS');
    assert.equal(peerStatus.online, true);

    phone.sendJson({ type: 'PAIR_COMPLETE', pairId: 'pair_abcd', ciphertext: 'opaque-blob' });
    const pairAck = await phone.nextMessage();
    assert.equal(pairAck.type, 'RELAY_ACK');
    assert.equal(pairAck.delivered, 1);

    const pcPair = await pc.nextMessage();
    assert.equal(pcPair.type, 'PAIR_COMPLETE');
    assert.equal(pcPair.ciphertext, 'opaque-blob');

    pc.sendJson({
      type: 'UNLOCK_CHALLENGE',
      pcId: 'pc_1234',
      phoneId: 'phone_9999',
      requestId: 'req_001',
      ciphertext: 'signed-challenge',
    });
    const challengeAck = await pc.nextMessage();
    assert.equal(challengeAck.delivered, 1);

    const phoneChallenge = await phone.nextMessage();
    assert.equal(phoneChallenge.type, 'UNLOCK_CHALLENGE');
    assert.equal(phoneChallenge.requestId, 'req_001');

    phone.sendJson({
      type: 'UNLOCK_RESPONSE',
      pcId: 'pc_1234',
      phoneId: 'phone_9999',
      requestId: 'req_001',
      ciphertext: 'e2ee-unlock-secret',
    });
    const respAck = await phone.nextMessage();
    assert.equal(respAck.delivered, 1);

    const pcResp = await pc.nextMessage();
    assert.equal(pcResp.type, 'UNLOCK_RESPONSE');
    assert.equal(pcResp.ciphertext, 'e2ee-unlock-secret');
  } finally {
    pc?.close();
    phone?.close();
    await relay.close();
  }
});

test('buffers UNLOCK_CHALLENGE briefly when phone reconnects after lid open and clears on UNLOCK_CANCELLED', async () => {
  const relay = createRelayServer({ challengeTtlMs: 250 });
  const port = await relay.listen(0, '127.0.0.1');
  const url = `ws://127.0.0.1:${port}`;
  let pc;
  let phone1;
  let phone2;
  try {
    pc = await connectClient(url);
    pc.sendJson({ type: 'REGISTER', role: 'pc', pcId: 'pc_sleep', phoneId: 'phone_sleep' });
    await pc.nextMessage();

    // PC sends challenge while phone is temporarily reconnecting
    pc.sendJson({
      type: 'UNLOCK_CHALLENGE',
      pcId: 'pc_sleep',
      phoneId: 'phone_sleep',
      requestId: 'req_wake_1',
    });
    const ack = await pc.nextMessage();
    assert.equal(ack.delivered, 0);

    // Phone connects within TTL and immediately receives buffered challenge
    phone1 = await connectClient(url);
    phone1.sendJson({ type: 'REGISTER', role: 'phone', phoneId: 'phone_sleep', pcIds: ['pc_sleep'] });
    const reg1 = await phone1.nextMessage();
    assert.equal(reg1.type, 'REGISTERED');
    const delivered = await phone1.nextMessage();
    assert.equal(delivered.type, 'UNLOCK_CHALLENGE');
    assert.equal(delivered.requestId, 'req_wake_1');
    phone1.close();

    // PC cancels challenge (e.g. user typed Windows password)
    pc.sendJson({ type: 'UNLOCK_CANCELLED', pcId: 'pc_sleep', phoneId: 'phone_sleep', requestId: 'req_wake_1' });

    // Reconnecting again must NOT replay cancelled challenge
    phone2 = await connectClient(url);
    phone2.sendJson({ type: 'REGISTER', role: 'phone', phoneId: 'phone_sleep', pcIds: ['pc_sleep'] });
    const reg2 = await phone2.nextMessage();
    assert.equal(reg2.type, 'REGISTERED');
    await assert.rejects(() => phone2.nextMessage(150), /Timed out/);
  } finally {
    pc?.close();
    phone1?.close();
    phone2?.close();
    await relay.close();
  }
});

test('does not deliver expired buffered UNLOCK_CHALLENGE after TTL', async () => {
  const relay = createRelayServer({ challengeTtlMs: 80 });
  const port = await relay.listen(0, '127.0.0.1');
  const url = `ws://127.0.0.1:${port}`;
  let pc;
  let phone;
  try {
    pc = await connectClient(url);
    pc.sendJson({ type: 'REGISTER', role: 'pc', pcId: 'pc_exp', phoneId: 'phone_exp' });
    await pc.nextMessage();

    pc.sendJson({
      type: 'UNLOCK_CHALLENGE',
      pcId: 'pc_exp',
      phoneId: 'phone_exp',
      requestId: 'req_old',
    });
    await pc.nextMessage();

    await new Promise((r) => setTimeout(r, 120));

    phone = await connectClient(url);
    phone.sendJson({ type: 'REGISTER', role: 'phone', phoneId: 'phone_exp', pcIds: ['pc_exp'] });
    const reg = await phone.nextMessage();
    assert.equal(reg.type, 'REGISTERED');
    await assert.rejects(() => phone.nextMessage(150), /Timed out/);
  } finally {
    pc?.close();
    phone?.close();
    await relay.close();
  }
});
