import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import { createRelayServer } from '../../relay-server/src/server.js';

const require = createRequire(import.meta.url);
const { WebSocket } = require('../../relay-server/node_modules/ws/index.js');

const svcExe = process.argv[2];
const harnessExe = process.argv[3];
assert.ok(svcExe && harnessExe, 'Usage: node e2e_service_verify.mjs <svc_test.exe> <harness.exe>');

function raw65ToSpki(raw65) {
  const prefix = Buffer.from('3059301306072a8648ce3d020106082a8648ce3d030107034200', 'hex');
  return Buffer.concat([prefix, raw65]);
}
function spkiToRaw65(spkiDer) {
  return spkiDer.subarray(spkiDer.length - 65);
}

const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'pulsekey_e2e_'));
fs.writeFileSync(path.join(tmpDir, 'config.json'), JSON.stringify({
  relay_url: '',
  lan_port: 49930,
  udp_port: 49931,
  auto_prompt_on_lid: true,
  enable_cred_ui: false,
}));
const pipeSuffix = `_test_${process.pid}`;
const relay = createRelayServer();
const relayPort = await relay.listen(0, '127.0.0.1');
const relayUrl = `ws://127.0.0.1:${relayPort}`;

const svc = spawn(svcExe, ['--test-mode', `--data-dir=${tmpDir}`, `--pipe-suffix=${pipeSuffix}`], { stdio: 'inherit' });
const harness = spawn(harnessExe, [tmpDir, relayUrl, pipeSuffix], { stdio: ['ignore', 'pipe', 'inherit'] });

let harnessOut = '';
let pairUriResolve;
const pairUriPromise = new Promise((res) => { pairUriResolve = res; });

harness.stdout.on('data', (chunk) => {
  harnessOut += chunk.toString('utf8');
  const m = harnessOut.match(/PAIR_URI:(pulsekey:\/\/pair\?d=[^\r\n]+)/);
  if (m && pairUriResolve) {
    const r = pairUriResolve;
    pairUriResolve = null;
    r(m[1]);
  }
});

let phoneWs;
try {
  const pairUri = await Promise.race([
    pairUriPromise,
    new Promise((_, rej) => setTimeout(() => rej(new Error('Timed out waiting for PAIR_URI')), 8000)),
  ]);

  const b64 = pairUri.split('?d=')[1];
  const qr = JSON.parse(Buffer.from(b64, 'base64url').toString('utf8'));
  assert.equal(qr.relayUrl, relayUrl);

  // Simulated Android Phone connecting ONLY via Internet Relay (no LAN connection!)
  const phoneId = 'phone_sim_android_01';
  const phoneSignKp = crypto.generateKeyPairSync('ec', { namedCurve: 'P-256' });
  const phoneSignPubRaw = spkiToRaw65(phoneSignKp.publicKey.export({ format: 'der', type: 'spki' }));
  const kUnlock = crypto.randomBytes(32);

  phoneWs = new WebSocket(relayUrl);
  await new Promise((res, rej) => {
    phoneWs.on('open', res);
    phoneWs.on('error', rej);
  });

  const phoneQueue = [];
  let phoneWaiter = null;
  phoneWs.on('message', (d) => {
    const msg = JSON.parse(d.toString('utf8'));
    if (phoneWaiter) {
      const w = phoneWaiter;
      phoneWaiter = null;
      w(msg);
    } else {
      phoneQueue.push(msg);
    }
  });
  const nextPhoneMsg = (ms = 5000) => {
    if (phoneQueue.length > 0) return Promise.resolve(phoneQueue.shift());
    return new Promise((res, rej) => {
      const t = setTimeout(() => rej(new Error('Phone WS timeout')), ms);
      phoneWaiter = (m) => { clearTimeout(t); res(m); };
    });
  };

  phoneWs.send(JSON.stringify({ type: 'REGISTER', role: 'phone', phoneId, pcIds: [qr.pcId] }));
  const reg = await nextPhoneMsg();
  assert.equal(reg.type, 'REGISTERED');

  // Encrypt PAIR_COMPLETE with qr.pairSecret
  const pairSecret = Buffer.from(qr.pairSecret, 'base64url');
  const pairIv = crypto.randomBytes(12);
  const pairInner = JSON.stringify({
    phoneId,
    phoneName: 'Pixel Sim',
    phoneSignPub: phoneSignPubRaw.toString('base64url'),
    kUnlock: kUnlock.toString('base64url'),
  });
  const pairCipher = crypto.createCipheriv('aes-256-gcm', pairSecret, pairIv);
  pairCipher.setAAD(Buffer.from(`PULSEKEY_PAIR_V1|${qr.pairId}`, 'utf8'));
  const pairCt = Buffer.concat([pairCipher.update(pairInner, 'utf8'), pairCipher.final(), pairCipher.getAuthTag()]);

  phoneWs.send(JSON.stringify({
    type: 'PAIR_COMPLETE',
    pairId: qr.pairId,
    iv: pairIv.toString('base64url'),
    ct: pairCt.toString('base64url'),
  }));

  // Wait for PAIR_CONFIRMED + UNLOCK_CHALLENGE
  let confirmed = false;
  let challenge = null;
  for (let i = 0; i < 6 && (!confirmed || !challenge); i++) {
    const m = await nextPhoneMsg();
    if (m.type === 'PAIR_CONFIRMED') confirmed = true;
    if (m.type === 'UNLOCK_CHALLENGE') challenge = m;
  }
  assert.ok(confirmed, 'Did not receive PAIR_CONFIRMED');
  assert.ok(challenge, 'Did not receive UNLOCK_CHALLENGE');

  // Verify PC ECDSA P-256 signature on UNLOCK_CHALLENGE
  const pcSignKey = crypto.createPublicKey({
    key: raw65ToSpki(Buffer.from(qr.pcSignPub, 'base64url')),
    format: 'der',
    type: 'spki',
  });
  const sigInput = `PULSEKEY_CHALLENGE_V1|${challenge.pcId}|${challenge.phoneId}|${challenge.requestId}|${challenge.nonce}|${challenge.ephPcPub}|${challenge.ts}`;
  const sigOk = crypto.verify(
    'sha256',
    Buffer.from(sigInput, 'utf8'),
    { key: pcSignKey, dsaEncoding: 'ieee-p1363' },
    Buffer.from(challenge.sig, 'base64url')
  );
  assert.equal(sigOk, true, 'PC signature verification failed on phone');

  // Phone user scans fingerprint -> unlocks kUnlock -> sends E2EE UNLOCK_RESPONSE over Internet Relay!
  const ephPhone = crypto.generateKeyPairSync('ec', { namedCurve: 'P-256' });
  const ephPhonePubRaw = spkiToRaw65(ephPhone.publicKey.export({ format: 'der', type: 'spki' }));
  const pcEphKey = crypto.createPublicKey({
    key: raw65ToSpki(Buffer.from(challenge.ephPcPub, 'base64url')),
    format: 'der',
    type: 'spki',
  });
  const shared = crypto.diffieHellman({ privateKey: ephPhone.privateKey, publicKey: pcEphKey });
  const nonceBuf = Buffer.from(challenge.nonce, 'base64url');
  const aesKey = Buffer.from(crypto.hkdfSync('sha256', shared, nonceBuf, Buffer.from('pulsekey-unlock-v1', 'utf8'), 32));
  const respIv = crypto.randomBytes(12);
  const respInner = JSON.stringify({
    requestId: challenge.requestId,
    nonce: challenge.nonce,
    kUnlock: kUnlock.toString('base64url'),
    approve: true,
  });
  const respCipher = crypto.createCipheriv('aes-256-gcm', aesKey, respIv);
  respCipher.setAAD(Buffer.from(`${challenge.requestId}|${challenge.pcId}|${challenge.phoneId}`, 'utf8'));
  const respCt = Buffer.concat([respCipher.update(respInner, 'utf8'), respCipher.final(), respCipher.getAuthTag()]);

  const ephPhonePubB64 = ephPhonePubRaw.toString('base64url');
  const ivB64 = respIv.toString('base64url');
  const ctB64 = respCt.toString('base64url');
  const respSigInput = `PULSEKEY_RESPONSE_V1|${challenge.pcId}|${challenge.phoneId}|${challenge.requestId}|${challenge.nonce}|${ephPhonePubB64}|${ivB64}|${ctB64}`;
  const respSig = crypto.sign('sha256', Buffer.from(respSigInput, 'utf8'), {
    key: phoneSignKp.privateKey,
    dsaEncoding: 'ieee-p1363',
  });

  phoneWs.send(JSON.stringify({
    type: 'UNLOCK_RESPONSE',
    version: 1,
    pcId: challenge.pcId,
    phoneId: challenge.phoneId,
    requestId: challenge.requestId,
    ephPhonePub: ephPhonePubB64,
    iv: ivB64,
    ct: ctB64,
    sig: respSig.toString('base64url'),
  }));

  const harnessExit = await new Promise((res) => harness.on('exit', res));
  assert.equal(harnessExit, 0);
  assert.ok(harnessOut.includes('HARNESS_E2E_OK'));
  console.log('FULL_SERVICE_RELAY_UNLOCK_E2E_PASSED');
} finally {
  phoneWs?.close();
  harness.kill();
  svc.kill();
  await Promise.race([
    new Promise((res) => svc.once('exit', res)),
    new Promise((res) => setTimeout(res, 1500)),
  ]);
  await relay.close();
  try {
    fs.rmSync(tmpDir, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 });
  } catch {
    // ignore locked test log cleanup on Windows
  }
}
