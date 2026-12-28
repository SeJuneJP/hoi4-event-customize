import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { createServer } from 'node:http';
import { mkdir, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir, networkInterfaces } from 'node:os';
import { join, resolve } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';

const exe = resolve(process.argv[2] ?? 'build-controller/HOI4EventPrank.exe');
const temp = await mkdtemp(join(tmpdir(), 'event-prank-test-'));
let child;
let base;
async function start(port = 0, bridgePort = 1) {
  child = spawn(exe, ['--headless', '--port', String(port), '--bridge-port', String(bridgePort), '--data-dir', temp], {
    stdio: ['ignore', 'pipe', 'inherit'], windowsHide: true,
  });
  base = await new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error('Controller did not announce readiness')), 12000);
    let output = '';
    child.on('error', reject);
    child.on('exit', code => { clearTimeout(timer); reject(new Error(`Controller exited: ${code}`)); });
    child.stdout.on('data', chunk => {
      output += chunk;
      const url = /http:\/\/127\.0\.0\.1:\d+/.exec(output);
      if (url) { clearTimeout(timer); resolve(url[0]); }
    });
  });
}
async function stop() {
  if (!child || child.exitCode !== null || child.signalCode !== null) return;
  const done = once(child, 'exit');
  child.kill();
  await done;
}
const get = (path, url = base, headers = {}) => fetch(url + path, { headers, signal: AbortSignal.timeout(5000) });
const post = (path, body, url = base, headers = {}) => fetch(url + path, {
  method: 'POST', headers: { 'Content-Type': 'application/json', ...headers },
  body: JSON.stringify(body), signal: AbortSignal.timeout(5000),
});
async function checkConnection(level, url = base, headers = {}) {
  const response = await get('/api/connection/check', url, headers);
  assert.equal(response.status, 200);
  const data = await response.json();
  assert.equal(data.overall_ok, level === 'ready');
  assert.equal(data.level, level);
  assert.ok(data.summary.length > 0);
  assert.deepEqual(data.checks.map(row => row.key),
    ['bridge_file', 'mod_file', 'game_process', 'bridge_ipc', 'hooks_ready', 'mod_tokens']);
  for (const row of data.checks) {
    assert.ok(row.label && row.detail);
    assert.ok(['ok', 'warn', 'fail'].includes(row.status));
  }
  assert.equal(data.tokens_expected, 86);
  assert.ok(Number.isInteger(data.latency_ms) && data.latency_ms >= 0);
  return data;
}
const occupied = createServer();
let bridge;
try {
  const game = join(temp, 'game');
  const loc = join(game, 'localisation', 'simp_chinese');
  await mkdir(loc, { recursive: true });
  await writeFile(join(game, 'hoi4.exe'), 'fixture');
  const focusDir = join(game, 'common', 'national_focus');
  const eventDir = join(game, 'events');
  await mkdir(focusDir, { recursive: true });
  await mkdir(eventDir);
  await writeFile(join(loc, 'events.yml'), `l_simp_chinese:
 germany.4.t: "德奥合并"
 germany.4.d: "奥地利的消息"
 germany.4.a: "确认"
 germany.24.t: "莱茵兰"
 demo.2.t: "后续事件"
 GER_rhineland: "莱茵兰再军事化"
`);
  await writeFile(join(focusDir, 'germany.txt'), `
    focus_tree = { focus = { id = GER_rhineland completion_reward = {
      country_event = germany.4 news_event = { id = germany.24 days = 3 }
    } } }`);
  await writeFile(join(eventDir, 'demo.txt'), `
    country_event = { id = germany.4 title = germany.4.t desc = germany.4.d option = { name = germany.4.a } }
    news_event = { id = germany.24 title = germany.24.t }
    country_event = { id = demo.1 option = { country_event = demo.2 } }
    country_event = { id = hidden.1 hidden = yes }
    country_event = { id = demo.2 title = demo.2.t }`);
  await writeFile(join(temp, 'config.json'), JSON.stringify({ game_override: game }));
  // Keep the busy-port test below Windows' dynamic outbound port range.
  const firstPort = 27600 + Math.floor(Math.random() * 10000);
  for (let candidate = firstPort; candidate < firstPort + 32; ++candidate) {
    occupied.listen(candidate, '127.0.0.1');
    try { await once(occupied, 'listening'); break; }
    catch (error) { if (error.code !== 'EADDRINUSE') throw error; }
  }
  assert.ok(occupied.listening, 'no test ports available');
  const taken = occupied.address().port;
  await start(taken);
  assert.ok(Number(new URL(base).port) > taken, 'controller must skip a busy port');
  occupied.close();
  for (const path of ['/', '/style.css', '/app.js', '/api/state', '/api/install/status',
    `/api/loc/search?q=${encodeURIComponent('德奥合并')}`]) {
    const response = await get(path);
    assert.equal(response.status, 200, path);
    assert.match(response.headers.get('content-type'), /utf-8/i, path);
    if (path.startsWith('/api')) {
      const body = await response.json();
      if (path === '/api/install/status') {
        assert.equal(body.game_dir, game);
        assert.equal(typeof body.game_running, 'boolean');
        assert.equal(typeof body.game_pid, 'number');
        assert.equal(body.game_pid > 0, body.game_running);
      }
      if (path.startsWith('/api/loc/'))
        assert.ok(body.results.some(row => row.title === '德奥合并' && row.id === 'germany.4'));
    } else {
      const text = await response.text();
      if (path === '/') assert.match(text, /事件控制台/);
      assert.ok(text.length > 100);
    }
  }
  const offline = await checkConnection('offline');
  assert.equal(offline.attached, false);
  assert.equal(offline.checks[3].status, 'fail');
  const emptyFeed = await get('/api/upcoming');
  assert.equal(emptyFeed.status, 200);
  assert.deepEqual(await emptyFeed.json(), { upcoming: [] });
  const blocked = await post('/api/slots', {}, base, { Origin: 'http://example.com' });
  assert.equal(blocked.status, 403, 'cross-origin mutation is rejected');
  const slots = [{ enabled: true, title: '测试', mode: 'fire_native', window_type: 'news' }, {}, {}];
  assert.equal((await post('/api/slots', { slots, global_enabled: false })).status, 200);
  const local = await (await get('/api/state')).json();
  assert.equal(local.slots[0].title, '测试');
  assert.equal(local.global_enabled, false);
  assert.equal(JSON.parse(await readFile(join(temp, 'config.json'), 'utf8')).slots[0].title, '测试');
  const stream = await get('/api/events');
  assert.match(stream.headers.get('content-type'), /text\/event-stream/);
  const reader = stream.body.getReader();
  const chunk = await reader.read();
  assert.match(new TextDecoder().decode(chunk.value), /data: /);
  await reader.cancel();

  const lanIp = Object.values(networkInterfaces()).flat().find(a =>
    a.family === 'IPv4' && /^(10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.)/.test(a.address));
  if (lanIp) {
    const toggled = await post('/api/lan', { enabled: true, pin: '4930' });
    assert.equal(toggled.status, 202);
    let settings = await toggled.json();
    for (let i = 0; settings.pending && i < 50; ++i) {
      await delay(150);
      settings = await get('/api/state').then(r => r.json()).then(data => data.lan).catch(() => settings);
    }
    assert.equal(settings.pin, '4930', settings.error || 'LAN did not become ready');
    const lan = settings.url;
    let unauthorized;
    for (let i = 0; i < 25 && !unauthorized; ++i) {
      await delay(120);
      unauthorized = await get('/api/state', lan).catch(() => null);
    }
    assert.equal(unauthorized?.status, 401, 'LAN requests require a PIN');
    assert.equal((await get('/api/connection/check', lan)).status, 401);
    assert.equal((await post('/api/login', { pin: '0000' }, lan)).status, 401);
    assert.equal((await get('/api/state', lan, { 'X-Prank-Pin': '4930' })).status, 200);
    const login = await post('/api/login', { pin: '4930' }, lan);
    assert.equal(login.status, 200);
    const cookie = login.headers.get('set-cookie').split(';')[0];
    const remote = await (await get('/api/state', lan, { Cookie: cookie })).json();
    assert.equal(remote.slots[0].title, '测试');
    assert.equal(remote.lan.pin, undefined, 'PIN is not sent to the phone');
    await checkConnection('offline', lan, { Cookie: cookie });
    assert.equal((await get('/api/install/status', lan, { Cookie: cookie })).status, 403);
    assert.equal((await post('/api/install/bridge', {}, lan, { Cookie: cookie })).status, 403);
    assert.equal((await post('/api/lan', { enabled: false })).status, 202);
    for (let i = 0; i < 40; ++i) {
      if (!(await get('/api/state', lan).catch(() => null))) break;
      await delay(100);
    }
    assert.equal(await get('/api/state', lan).catch(() => null), null, 'LAN listener closes');
    let restoredResponse;
    for (let i = 0; i < 50 && !restoredResponse; ++i) {
      await delay(120);
      restoredResponse = await get('/api/state').catch(() => null);
    }
    assert.equal(restoredResponse?.status, 200);
  }
  await stop();
  await start();
  const restored = await (await get('/api/state')).json();
  assert.equal(restored.slots[0].title, '测试');
  assert.equal(restored.lan.enabled, false);

  let bridgeSlots = [{}, {}, { enabled: true, title: 'Bridge-only slot' }];
  let bridgeGlobal = true;
  let bridgeFire;
  let bridgeAttached = true;
  let manyEvents = false;
  let tokensReady = true;
  let hooksReady = true;
  let statusRequests = 0;
  bridge = createServer(async (req, res) => {
    let body = '';
    if (req.method === 'POST') for await (const chunk of req) body += chunk;
    const payload = body ? JSON.parse(body) : {};
    let response = { ok: true };
    const path = new URL(req.url, 'http://127.0.0.1').pathname;
    if (path === '/api/status') {
      ++statusRequests;
      response = { ...response, attached: bridgeAttached, hooks_ready: hooksReady, tokens_ready: tokensReady,
        tokens_found: tokensReady ? 86 : 21, hoi4_version: '1.20.2.1',
        sync_queue_size: 7, global_enabled: bridgeGlobal, slots: bridgeSlots };
    }
    if (path === '/api/captured') response.events = [{
      seq: 1, event_id: 'demo.1', title: '桥接原文', desc: '正文', options: ['确认'],
    }];
    if (path === '/api/upcoming') response = {
      delayed_events: [
        { event_id: 'hidden.1', fire_hour: 1, is_local_player: true },
        { event_id: 'undated.1', fire_hour: 0, is_local_player: false },
        { event_id: 'other.1', window_type: 'country', actor_tag: 2, country_tag: 'FRA',
          fire_hour: 480, fire_date: '1936.01.20', is_local_player: false },
        { event_id: 'later.1', window_type: 'country', actor_tag: 1, country_tag: 'GER',
          fire_hour: 960, fire_date: '1936.02.09', is_local_player: true },
        { event_id: 'germany.4', window_type: 'country', actor_tag: 1, country_tag: 'GER',
          fire_hour: 720, fire_date: '1936.01.30', is_local_player: true },
        { event_id: 'ep_prank.1', window_type: 'country', actor_tag: 1, country_tag: 'GER',
          fire_hour: 96, fire_date: '1936.01.04', is_local_player: true },
      ],
      active_focuses: [{ focus_id: 'GER_rhineland', actor_tag: 1, country_tag: 'GER',
        is_local_player: true, updated_ms: 1 }],
    };
    if (path === '/api/upcoming' && manyEvents)
      response.delayed_events = Array.from({ length: 30 }, (_, i) =>
        ({ event_id: `many.${i}`, fire_hour: 100 - i, is_local_player: true }));
    if (path === '/api/slots') {
      bridgeSlots = payload.slots;
      bridgeGlobal = payload.global_enabled;
    }
    if (path === '/api/fire_native') {
      bridgeFire = payload;
      if (payload.slot.mode !== 'fire_native') { res.statusCode = 400; response = { ok: false }; }
    }
    res.setHeader('Content-Type', 'application/json');
    res.end(JSON.stringify(response));
  });
  bridge.listen(0, '127.0.0.1');
  await once(bridge, 'listening');
  await stop();
  await start(0, bridge.address().port);
  {
    const ready = await checkConnection('ready');
    assert.equal(ready.hoi4_version, '1.20.2.1');
    assert.equal(ready.sync_queue_size, 7);
    assert.deepEqual(ready.checks.slice(3).map(row => row.status), ['ok', 'ok', 'ok']);
    const before = statusRequests;
    tokensReady = false;
    const partial = await checkConnection('partial');
    assert.ok(statusRequests > before, 'manual check must probe the bridge again');
    assert.match(partial.summary, /21\/86/);
    assert.equal(partial.checks[5].status, 'warn');
    assert.equal((await (await get('/api/state')).json()).status.tokens_ready, false);
    hooksReady = false;
    tokensReady = true;
    const noHooks = await checkConnection('offline');
    assert.equal(noHooks.attached, true);
    assert.equal(noHooks.checks[4].status, 'fail');
    hooksReady = true;
    assert.equal((await (await post('/api/fire_native', { slot_index: 0 })).json()).applied, true);
    assert.equal(bridgeFire.slot.mode, 'fire_native');
    assert.equal(bridgeFire.type, 'news');
    assert.equal((await (await post('/api/sync_now', { slot_index: 0 })).json()).applied, true);
    await post('/api/slots', { slots: [slots[0], { enabled: true, title: 'Second' }, {}] });
    assert.equal((await (await post('/api/sync_now', { slot_index: 1 })).json()).applied, true);
    assert.deepEqual(bridgeSlots.map(slot => slot.title), ['测试', 'Second', 'Bridge-only slot']);
    assert.equal((await (await post('/api/slots', { global_enabled: true })).json()).applied, true);
    assert.equal(bridgeGlobal, true);
    let state;
    for (let i = 0; i < 20; ++i) {
      state = await (await get('/api/state')).json();
      if (state.upcoming?.length) break;
      await delay(100);
    }
    assert.equal(state.captured[0].title, '桥接原文');
    assert.equal(state.status.sync_queue_size, 7);
    assert.deepEqual(state.upcoming.map(row => [row.id, row.source]), [
      ['germany.4', 'delayed'], ['later.1', 'delayed'], ['other.1', 'delayed'],
      ['undated.1', 'delayed'], ['germany.24', 'focus'], ['demo.2', 'chain'],
    ]);
    assert.deepEqual(state.upcoming[0], {
      id: 'germany.4', source: 'delayed', source_label: '即将触发 · 1936.01.30',
      window_type: 'country', country_tag: 'GER', is_local_player: true, fire_date: '1936.01.30',
      title: '德奥合并', desc: '奥地利的消息', options: ['确认'],
    });
    assert.equal(state.upcoming[3].source_label, '即将触发');
    assert.equal(state.upcoming[4].source_label, '国策预告 · 莱茵兰再军事化');
    assert.equal(state.upcoming[4].window_type, 'news');
    assert.equal(state.upcoming[5].source_label, '后续连锁 · 接 桥接原文');
    assert.deepEqual(await (await get('/api/upcoming')).json(), { upcoming: state.upcoming });
    const liveStream = (await get('/api/events')).body.getReader();
    const data = new TextDecoder().decode((await liveStream.read()).value);
    await liveStream.cancel();
    assert.deepEqual(JSON.parse(data.trim().slice(6)).upcoming, state.upcoming);
    const library = await (await get('/api/loc/search?q=germany.24')).json();
    assert.equal(library.results[0].window_type, 'news');

    const fire = { title: '德奥合并', desc: '奥地利的消息', options: ['确认', '取消'],
      window_type: 'news', target_scope: 'host' };
    const beforeConfig = await readFile(join(temp, 'config.json'), 'utf8');
    const beforeBridge = JSON.stringify(bridgeSlots);
    const action = await post('/api/fire_upcoming', fire);
    assert.equal(action.status, 200);
    assert.equal((await action.json()).applied, true);
    assert.equal(bridgeFire.slot.mode, 'fire_native');
    assert.equal(bridgeFire.type, 'news');
    for (const [key, value] of Object.entries(fire)) assert.deepEqual(bridgeFire.slot[key], value, key);
    assert.deepEqual((await (await get('/api/state')).json()).slots, state.slots);
    assert.equal(JSON.stringify(bridgeSlots), beforeBridge);
    assert.equal(await readFile(join(temp, 'config.json'), 'utf8'), beforeConfig);
    assert.equal((await post('/api/fire_upcoming', { ...fire, options: ['a', 'b', 'c', 'd', 'e'] })).status, 400);
    assert.equal((await post('/api/fire_upcoming', { ...fire, window_type: 'invalid' })).status, 400);
    assert.equal((await post('/api/fire_upcoming', { ...fire, title: 'bad\0text' })).status, 400);

    const alternate = join(temp, 'alternate');
    await mkdir(join(alternate, 'localisation', 'simp_chinese'), { recursive: true });
    await mkdir(join(alternate, 'events'));
    await writeFile(join(alternate, 'events', 'hidden.txt'), 'country_event = { id = hidden.1 hidden = yes }');
    await writeFile(join(alternate, 'hoi4.exe'), 'alternate');
    await writeFile(join(alternate, 'localisation', 'simp_chinese', 'other.yml'),
      'l_simp_chinese:\n germany.4.t: "另一个标题"\n');
    assert.equal((await post('/api/install/settings', { game_dir: alternate })).status, 200);
    async function waitForFeed(firstId) {
      for (let i = 0; i < 40; ++i) {
        const { upcoming } = await (await get('/api/upcoming')).json();
        if (upcoming[0]?.id === firstId) return upcoming;
        await delay(100);
      }
      assert.fail(`Feed did not refresh for ${firstId}`);
    }
    const changed = await waitForFeed('germany.4');
    assert.equal(changed[0].title, '另一个标题');
    assert.ok(changed.every(row => row.source === 'delayed'), 'old graph must not survive game change');
    manyEvents = true;
    const limited = await waitForFeed('many.29');
    assert.equal(limited.length, 25);
    assert.equal(limited.at(-1).id, 'many.5');
    bridgeAttached = false;
    await checkConnection('offline');
    assert.deepEqual(await (await get('/api/upcoming')).json(), { upcoming: [] });
  }
  console.log('Controller HTTP, persistence and SSE checks passed' +
    (lanIp ? ' (including LAN PIN)' : ' (LAN skipped: no private interface)') +
    ' (including bridge forwarding)');
} finally {
  occupied.close();
  bridge?.close();
  await stop();
  await rm(temp, { recursive: true, force: true });
}
