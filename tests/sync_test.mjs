// End-to-end test of the sync protocol against snserve. Needs Node 22+ (built-in WebSocket).
//   node tests/sync_test.mjs <path-to-snserve>
import { spawn } from 'node:child_process';
import { mkdtempSync, readFileSync, writeFileSync, mkdirSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const exe = process.argv[2];
const data = mkdtempSync(join(tmpdir(), 'sn-test-'));
const port = 18787;
let failed = 0;
const check = (ok, name) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); if (ok) return; failed++;
  // on GitHub it is shown on the run itself, as its log needs a login
  if (process.env.GITHUB_ACTIONS) console.log(`::error::sync_test: ${name}`); };

// an existing folder written by the old Node server is taken over as it is
for (const d of ['items', 'docs', 'files']) mkdirSync(join(data, d), { recursive: true });
writeFileSync(join(data, 'config.json'), JSON.stringify({ code: '111111-222222', rev: 2 }));
writeFileSync(join(data, 'items', 'old1.json'), JSON.stringify({ rev: 1, rec: { id: 'old1', type: 'bag', parentId: null, order: 1, title: 'حقيبة قديمة', updatedAt: 1766000000000, dev: 'web', future: { keep: true } } }));
writeFileSync(join(data, 'items', 'broken.json'), '{not json');

const server = spawn(exe, [data, String(port)], { stdio: ['ignore', 'pipe', 'inherit'] });
await new Promise((res, rej) => {
  server.stdout.on('data', d => { if (String(d).startsWith('ready')) res(); });
  server.on('exit', c => rej(new Error('server exited ' + c)));
});

function client(code, dev, since = 0) {
  const ws = new WebSocket(`ws://127.0.0.1:${port}`);
  const inbox = [], waiting = [];
  ws.onmessage = e => { inbox.push(JSON.parse(e.data)); waiting.splice(0).forEach(f => f()); };
  ws.onopen = () => ws.send(JSON.stringify({ t: 'hello', code, dev, since }));
  const next = async (t, pred = () => true) => {
    const end = Date.now() + 10000;
    for (;;) {
      const i = inbox.findIndex(m => m.t === t && pred(m));
      if (i >= 0) return inbox.splice(i, 1)[0];
      if (Date.now() > end) throw new Error(`timeout: ${dev} waits for ${t}, socket ${ws.readyState}, has ${inbox.map(m => m.t).join(' ') || 'nothing'}`);
      await new Promise(r => { waiting.push(r); setTimeout(r, 200); });
    }
  };
  return { ws, next, inbox, send: m => ws.send(JSON.stringify(m)) };
}

try {
  const page = await (await fetch(`http://127.0.0.1:${port}/`)).text();
  check(page.includes('sync server is running'), 'status page over plain HTTP');

  const bad = client('000000-000000', 'x');
  check((await bad.next('error')).msg === 'Wrong pairing code', 'wrong code refused');

  const a = client('111111-222222', 'ipad-a');
  const batch = await a.next('batch');
  const old = batch.items.find(i => i.id === 'old1');
  check(old && old.title === 'حقيبة قديمة' && old.future.keep === true, 'old data served, unknown fields kept');
  check(old.updatedAt === 1766000000000, 'timestamps stay exact');
  await a.next('welcome');
  const b = client('111111-222222', 'ipad-b');
  await b.next('welcome');

  const rec = { id: 'it1', type: 'bag', parentId: null, order: 2, title: 'Physics', updatedAt: 1766000000100, dev: 'ipad-a', extra: 7 };
  const doc = { id: 'pg1', updatedAt: 1766000000100, dev: 'ipad-a', strokes: [{ id: 's', t: 'pen', c: 'auto', w: 3.5, p: [1.25, 2, 0.5] }] };
  a.send({ t: 'push', items: [rec], docs: [doc], files: [{ id: 'f1', name: 'a.pdf', type: 'application/pdf', data: Buffer.from('%PDF-test').toString('base64') }] });
  const ack = await a.next('ack');
  check(ack.done.items.includes('it1') && ack.done.docs.includes('pg1') && ack.done.files.includes('f1'), 'push acknowledged');
  const ch = await b.next('changes', m => m.items.some(i => i.id === 'it1'));
  check(ch.items[0].extra === 7 && ch.docs[0].strokes[0].p[0] === 1.25 && ch.files[0].id === 'f1', 'other device told');
  const stored = JSON.parse(readFileSync(join(data, 'items', 'it1.json'), 'utf8'));
  check(stored.rev > 2 && stored.rec.updatedAt === 1766000000100, 'stored as {rev, rec}');

  b.send({ t: 'push', items: [{ ...rec, title: 'stale', updatedAt: 1, dev: 'ipad-b' }] });
  const ack2 = await b.next('ack');
  check(ack2.newer.items[0]?.title === 'Physics', 'older copy loses and gets the newer one back');

  b.send({ t: 'getfile', id: 'f1' });
  const file = await b.next('file');
  check(Buffer.from(file.data, 'base64').toString() === '%PDF-test' && file.name === 'a.pdf', 'getfile');

  b.send({ t: 'push', items: [{ id: '../evil', type: 'bag', updatedAt: 5 }] });
  const ack3 = await b.next('ack');
  check(ack3.done.items.length === 0, 'unsafe id ignored');

  const pc = await a.next('changes', m => m.items.some(i => i.title === 'From the PC'));
  check(pc.items[0].dev === 'win-test', 'changes made on the PC are announced');

  const c = client('111111-222222', 'late', ack.rev);
  const later = await c.next('batch');
  check(!later.items.some(i => i.id === 'old1'), '"since" only sends what is newer');
  [a, b, c].forEach(x => x.ws.close());
} catch (e) {
  check(false, e.message);
} finally {
  server.kill();
  await new Promise(r => server.on('exit', r));
  rmSync(data, { recursive: true, force: true });
}
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
