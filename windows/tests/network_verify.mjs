import assert from 'node:assert/strict';
import dgram from 'node:dgram';
import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import { createRelayServer } from '../../relay-server/src/server.js';

const require = createRequire(import.meta.url);
const { WebSocket } = require('../../relay-server/node_modules/ws/index.js');

const exePath = process.argv[2];
assert.ok(exePath, 'Provide path to test_network.exe');

const relay = createRelayServer();
const relayPort = await relay.listen(0, '127.0.0.1');
const relayUrl = `ws://127.0.0.1:${relayPort}`;

const child = spawn(exePath, [relayUrl], { stdio: ['ignore', 'pipe', 'inherit'] });

let out = '';
const waitForReady = new Promise((resolve, reject) => {
  const t = setTimeout(() => reject(new Error('Timed out waiting for LAN_READY')), 8000);
  child.stdout.on('data', (chunk) => {
    out += chunk.toString('utf8');
    if (out.includes('LAN_READY')) {
      clearTimeout(t);
      resolve();
    }
  });
});

try {
  await waitForReady;

  // Test UDP discovery
  const udpReply = await new Promise((resolve, reject) => {
    const sock = dgram.createSocket('udp4');
    const timer = setTimeout(() => {
      sock.close();
      reject(new Error('UDP discover timeout'));
    }, 3000);
    sock.on('message', (msg) => {
      clearTimeout(timer);
      sock.close();
      resolve(JSON.parse(msg.toString('utf8')));
    });
    sock.send(Buffer.from('PULSEKEY_DISCOVER'), 49921, '127.0.0.1');
  });
  assert.equal(udpReply.type, 'DISCOVER_REPLY');
  assert.equal(udpReply.pcId, 'pc_net_test');

  // Test LAN WebSocket echo
  const lanReply = await new Promise((resolve, reject) => {
    const ws = new WebSocket('ws://127.0.0.1:49920');
    const timer = setTimeout(() => reject(new Error('LAN WS timeout')), 3000);
    ws.on('open', () => ws.send('HELLO_LAN'));
    ws.on('message', (d) => {
      clearTimeout(timer);
      ws.close();
      resolve(d.toString('utf8'));
    });
    ws.on('error', reject);
  });
  assert.equal(lanReply, 'ECHO_LAN_OK');

  const exitCode = await new Promise((res) => child.on('exit', res));
  assert.equal(exitCode, 0);
  assert.ok(out.includes('CPP_NETWORK_TESTS_OK'));
  console.log('NETWORK_INTEGRATION_PASSED');
} finally {
  child.kill();
  await relay.close();
}
