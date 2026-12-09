import crypto from 'node:crypto';
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';

const exePath = process.argv[2];
assert.ok(exePath, 'Provide path to test_crypto_vault.exe');

function b64uEncode(buf) {
  return Buffer.from(buf).toString('base64url');
}

function b64uDecode(str) {
  return Buffer.from(str, 'base64url');
}

// Convert SPKI P-256 public key to raw 65-byte uncompressed (0x04||X||Y)
function spkiToRaw65(spkiDer) {
  // For P-256 SPKI DER, the last 65 bytes are always the uncompressed point 0x04 || X || Y
  const raw = spkiDer.subarray(spkiDer.length - 65);
  assert.equal(raw[0], 0x04);
  return raw;
}

// Convert raw 65-byte P-256 uncompressed point to SPKI DER
function raw65ToSpki(raw65) {
  const prefix = Buffer.from('3059301306072a8648ce3d020106082a8648ce3d030107034200', 'hex');
  return Buffer.concat([prefix, raw65]);
}

const child = spawn(exePath, ['--interop'], { stdio: ['pipe', 'pipe', 'inherit'] });

let stdoutBuf = '';
const lines = [];
let waiter = null;

child.stdout.on('data', (chunk) => {
  stdoutBuf += chunk.toString('utf8');
  let idx;
  while ((idx = stdoutBuf.indexOf('\n')) >= 0) {
    const line = stdoutBuf.slice(0, idx).trim();
    stdoutBuf = stdoutBuf.slice(idx + 1);
    if (line) {
      if (waiter) {
        const w = waiter;
        waiter = null;
        w(line);
      } else {
        lines.push(line);
      }
    }
  }
});

function nextLine() {
  if (lines.length > 0) return Promise.resolve(lines.shift());
  return new Promise((res) => { waiter = res; });
}

const line1 = await nextLine();
const fromCpp = JSON.parse(line1);

// 1. Verify C++ ECDSA P-256 raw (r||s) signature using Node crypto (ieee-p1363)
const pcEcdsaSpki = raw65ToSpki(b64uDecode(fromCpp.pc_ecdsa_pub));
const pcEcdsaKey = crypto.createPublicKey({ key: pcEcdsaSpki, format: 'der', type: 'spki' });
const sigValid = crypto.verify(
  'sha256',
  Buffer.from('interop-check-v1', 'utf8'),
  { key: pcEcdsaKey, dsaEncoding: 'ieee-p1363' },
  b64uDecode(fromCpp.pc_sig)
);
assert.equal(sigValid, true, 'Node failed to verify C++ CNG ECDSA P-256 signature');

// 2. Generate Node ECDH + ECDSA P-256, derive shared secret + HKDF + AES-GCM, send to C++
const nodeEcdh = crypto.generateKeyPairSync('ec', { namedCurve: 'P-256' });
const nodeEcdsa = crypto.generateKeyPairSync('ec', { namedCurve: 'P-256' });

const pcEcdhSpki = raw65ToSpki(b64uDecode(fromCpp.pc_ecdh_pub));
const pcEcdhKey = crypto.createPublicKey({ key: pcEcdhSpki, format: 'der', type: 'spki' });
const shared = crypto.diffieHellman({ privateKey: nodeEcdh.privateKey, publicKey: pcEcdhKey });

const salt = crypto.randomBytes(32);
const aesKey = Buffer.from(crypto.hkdfSync('sha256', shared, salt, Buffer.from('pulsekey-unlock-v1', 'utf8'), 32));
const iv = crypto.randomBytes(12);
const cipher = crypto.createCipheriv('aes-256-gcm', aesKey, iv);
cipher.setAAD(Buffer.from('aad-1', 'utf8'));
const enc = Buffer.concat([cipher.update('k_unlock_from_node_verified', 'utf8'), cipher.final(), cipher.getAuthTag()]);

const nodeSig = crypto.sign(
  'sha256',
  Buffer.from('node-to-cpp-msg', 'utf8'),
  { key: nodeEcdsa.privateKey, dsaEncoding: 'ieee-p1363' }
);

const toCpp = {
  peer_ecdh_pub: b64uEncode(spkiToRaw65(nodeEcdh.publicKey.export({ format: 'der', type: 'spki' }))),
  peer_ecdsa_pub: b64uEncode(spkiToRaw65(nodeEcdsa.publicKey.export({ format: 'der', type: 'spki' }))),
  peer_sig: b64uEncode(nodeSig),
  iv: b64uEncode(iv),
  ct: b64uEncode(enc),
  salt: b64uEncode(salt),
};

child.stdin.write(JSON.stringify(toCpp) + '\n');
const line2 = await nextLine();
assert.equal(line2, 'INTEROP_OK');

await new Promise((res) => child.on('exit', (code) => {
  assert.equal(code, 0);
  res();
}));

console.log('CROSS_CRYPTO_INTEROP_PASSED');
