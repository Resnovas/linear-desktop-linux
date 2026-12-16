// Checks the Linux @linear/desktop-peer-signature module with real Unix
// sockets: connecting, reading the peer's user and process IDs, rejecting what
// can't be verified, and handing a connected socket over SCM_RIGHTS the way
// Linear's local channel does.
//
//   node test/peer-signature-smoke.mjs           the module scripts/build-peer-signature.sh built
//   node test/peer-signature-smoke.mjs <dist>    a built app: Linear's own SocketHandoff code
//                                                 loads the module from its app.asar
//
// The module uses Node-API, so plain Node loads the same binary Electron does.
import assert from 'node:assert/strict';
import { closeSync, mkdtempSync, openSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { createServer, Socket } from 'node:net';
import { constants, tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const dist = process.argv[2];
const work = mkdtempSync(join(tmpdir(), 'peer-signature-'));

// Linear's SocketHandoff (out/main/chunks/SocketHandoff-*.js) from the built
// app.asar, or a stand-in with the same calls and errno-to-code mapping.
function loadHandoff() {
  if (dist) {
    const { extractAll } = require('@electron/asar');
    const app = join(work, 'app');
    // Copies app.asar.unpacked (the .node binary) in as well.
    extractAll(join(resolve(dist), 'app', 'resources', 'app.asar'), app);
    const chunks = join(app, 'out', 'main', 'chunks');
    const chunk = readdirSync(chunks).find((name) => /^SocketHandoff-.*\.js$/.test(name));
    assert.ok(chunk, 'SocketHandoff chunk not found in app.asar');
    const { t: handoff } = require(join(chunks, chunk));
    // Linear's localChannel utility process resolves the module the same way.
    require(join(app, 'node_modules', '@linear', 'desktop-peer-signature'));
    return { handoff, source: `${dist} (${chunk})` };
  }
  const dir = fileURLToPath(new URL(`../vendor/peer-signature-linux-${process.arch}`, import.meta.url));
  const native = require(dir);
  const call = (fn) => {
    try {
      return fn(native);
    } catch (error) {
      if (error instanceof Error && typeof error.errno === 'number') {
        error.code = Object.entries(constants.errno).find(([, n]) => n === error.errno)?.[0];
      }
      throw error;
    }
  };
  const handoff = {
    connect: (path) => call((n) => n.connectSocket(path)),
    peerUserId: (fd) => call((n) => n.peerUserId(fd)),
    peerProcessId: (fd) => call((n) => n.peerProcessId(fd)),
    send: (sock, fd, tag) => call((n) => n.sendDescriptor(sock, fd, tag)),
    receive: (fd) => call((n) => n.receiveDescriptor(fd)),
    close: (fd) => closeSync(fd),
  };
  return { handoff, source: dir };
}

// Linear's same-user worker check (TH.checkPeerUser in out/main/index.js).
function checkPeerUser(handoff, fd) {
  try {
    const uid = handoff.peerUserId(fd);
    return uid === process.getuid() ? { trusted: true } : { trusted: false, reason: 'rejected', status: uid };
  } catch (error) {
    return { trusted: false, reason: 'error', error };
  }
}

function listen(path) {
  const accepted = [];
  const server = createServer((socket) => accepted.push(socket));
  return new Promise((done) => server.listen(path, () => done({ server, accepted })));
}

const nextAccepted = async (accepted, count) => {
  for (let i = 0; i < 200 && accepted.length < count; i++) await new Promise((r) => setTimeout(r, 10));
  assert.equal(accepted.length, count, 'the server did not accept the connection');
  return accepted[count - 1];
};

const fdOf = (socket) => socket._handle.fd;

const { handoff, source } = loadHandoff();
try {
  // Connect to a "worker" run by this user and verify it as Linear does.
  const workerPath = join(work, 'channel.sock');
  const worker = await listen(workerPath);
  const fd = handoff.connect(workerPath);
  assert.ok(Number.isInteger(fd) && fd > 2);
  assert.equal(handoff.peerUserId(fd), process.getuid());
  assert.equal(handoff.peerProcessId(fd), process.pid);
  assert.deepEqual(checkPeerUser(handoff, fd), { trusted: true });
  await nextAccepted(worker.accepted, 1);

  // Hand it to the "utility process" over the handoff socket, with a tag.
  const linkPath = join(work, 'handoff.sock');
  const link = await listen(linkPath);
  const handoffFd = handoff.connect(linkPath);
  const linkSocket = await nextAccepted(link.accepted, 1);
  handoff.send(fdOf(linkSocket), fd, 4294967295);
  handoff.close(fd);
  const received = handoff.receive(handoffFd);
  assert.equal(received.tag, 4294967295);
  assert.ok(Number.isInteger(received.fd) && received.fd > 2);
  // The received descriptor is the same connection: data reaches the worker.
  const relayed = new Socket({ fd: received.fd, readable: true, writable: true });
  const workerSide = worker.accepted[0];
  const echoed = new Promise((done) => workerSide.once('data', (data) => done(data.toString())));
  relayed.write('ping');
  assert.equal(await echoed, 'ping');
  relayed.destroy();

  // A tag without a descriptor is refused, not trusted.
  linkSocket.write(Buffer.alloc(4));
  assert.throws(() => handoff.receive(handoffFd), (e) => e.code === 'EPROTO');
  linkSocket.destroy();
  assert.throws(() => handoff.receive(handoffFd), (e) => e.code === 'ECONNRESET');
  handoff.close(handoffFd);

  // "Not running" errors carry the codes Linear checks for.
  assert.throws(() => handoff.connect(join(work, 'missing.sock')), (e) => e.code === 'ENOENT');
  writeFileSync(join(work, 'not-a-socket'), '');
  assert.throws(() => handoff.connect(join(work, 'not-a-socket')), (e) => e.code === 'ECONNREFUSED');
  assert.throws(() => handoff.connect(join(work, 'x'.repeat(120))), (e) => e.code === 'ENAMETOOLONG');

  // Peers that can't be verified are rejected, never trusted.
  const file = openSync(join(work, 'not-a-socket'), 'r');
  assert.throws(() => handoff.peerUserId(file), (e) => e.code === 'ENOTSOCK');
  assert.equal(checkPeerUser(handoff, file).reason, 'error');
  closeSync(file);
  assert.throws(() => handoff.peerUserId(987654), (e) => e.code === 'EBADF');
  assert.throws(() => handoff.peerUserId(-1), TypeError);
  assert.throws(() => handoff.peerUserId('3'), TypeError);
  assert.throws(() => handoff.connect(''), TypeError);
  assert.throws(() => handoff.connect('a\0b'), TypeError);

  for (const s of [worker, link]) {
    s.accepted.forEach((socket) => socket.destroy());
    s.server.close();
  }
  console.log(`peer-signature for linux-${process.arch} works: ${source}`);
} finally {
  rmSync(work, { recursive: true, force: true });
}
