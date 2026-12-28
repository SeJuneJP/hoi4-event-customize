import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { mkdir, mkdtemp, rm } from 'node:fs/promises';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const [exe, edge, out = tmpdir()] = process.argv.slice(2);
const require = createRequire(import.meta.url);
const { chromium } = require(process.env.PLAYWRIGHT_CORE || 'playwright-core');
await mkdir(out, { recursive: true });
const data = await mkdtemp(join(out, 'prank-ui-'));
const processUnderTest = spawn(resolve(exe), ['--headless', '--port', '38905', '--bridge-port', '1', '--data-dir', data],
  { stdio: ['ignore', 'pipe', 'inherit'], windowsHide: true });
let browser;
try {
  const origin = await new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error('Controller ready timeout')), 12000);
    processUnderTest.once('error', reject);
    processUnderTest.stdout.on('data', data => {
      const url = /http:\/\/127\.0\.0\.1:\d+/.exec(data.toString());
      if (url) { clearTimeout(timer); resolve(url[0]); }
    });
  });
  browser = await chromium.launch({ executablePath: edge, headless: true });
  const errors = [];
  async function open(page) {
    page.on('pageerror', error => errors.push(error));
    if (process.env.TEST_WEBUI_SOURCE) {
      for (const asset of ['index.html', 'app.js', 'style.css']) {
        await page.route(`${origin}/${asset === 'index.html' ? '' : asset}`, route => route.fulfill({
          path: fileURLToPath(new URL(`../webui/${asset}`, import.meta.url)),
        }));
      }
    }
    await page.goto(origin);
  }
  const first = { id: 'germany.4', source: 'delayed', source_label: '即将触发 · 1936.03.12',
    window_type: 'country', country_tag: 'GER', is_local_player: true, fire_date: '1936.03.12',
    title: '德奥合并', desc: '奥地利层出不穷的起义……', options: ['同意', '拒绝'] };
  const second = { ...first, id: 'news.12', source: 'focus', source_label: '国策预告 · 莱茵兰',
    window_type: 'news', fire_date: '', title: '莱茵兰再军事化', options: ['甲', '乙', '丙', '丁', '戊'] };
  const feed = await browser.newPage({ viewport: { width: 1280, height: 840 } });
  let upcoming = [first, second];
  await feed.route('**/api/events', route => route.fulfill({ contentType: 'text/event-stream',
    body: `data: ${JSON.stringify({ upcoming })}\n\n` }));
  await feed.route('**/api/state', route => route.fulfill({ json: { upcoming } }));
  await feed.route('**/api/fire_upcoming', route => route.fulfill({ json: { applied: true } }));
  await open(feed);
  assert.equal(await feed.getByRole('tab', { selected: true }).last().textContent(), '即将弹出');
  await feed.getByText('2 条待弹出').waitFor();
  const cards = feed.getByRole('article');
  for (const text of ['下一个即将弹出', first.source_label, '国家', 'GER', first.id, first.title, first.desc, '同意'])
    assert.ok((await cards.first().innerText()).includes(text), text);
  assert.match(await cards.nth(1).innerText(), /国策预告 · 莱茵兰/);
  await feed.screenshot({ path: join(out, 'upcoming-desktop.png') });
  upcoming = Array.from({ length: 25 }, (_, i) => ({ ...second, id: `news.${i}` }));
  await feed.reload();
  await feed.getByText('25 条待弹出').waitFor();
  assert.match(await cards.first().innerText(), /下一条预测/);
  await cards.last().scrollIntoViewIfNeeded();
  assert.ok(await feed.locator('#title').evaluate(el => el.getBoundingClientRect().top > 0),
    'Browsing later events should not scroll the desktop editor away');
  upcoming = [{ ...first, title: '', desc: '', options: [] }];
  await feed.reload();
  await feed.getByText('1 条待弹出').waitFor();
  assert.ok(await cards.first().getByRole('button', { name: '提前发' }).isDisabled());
  upcoming = [first, second];
  await feed.reload();
  await feed.getByText('2 条待弹出').waitFor();
  await feed.locator('#title').fill('保留我的草稿');
  const sent = feed.waitForRequest('**/api/fire_upcoming');
  await cards.first().getByRole('button', { name: '提前发' }).click();
  assert.equal((await sent).method(), 'POST');
  assert.deepEqual((await sent).postDataJSON(), { title: first.title, desc: first.desc, options: first.options,
    window_type: 'country', target_scope: 'all' });
  assert.equal(await feed.locator('#title').inputValue(), '保留我的草稿');
  await cards.first().getByRole('button', { name: /槽位 1/ }).click();
  await feed.getByRole('button', { name: '取消' }).click();
  assert.equal(await feed.locator('#title').inputValue(), '保留我的草稿');
  await feed.setViewportSize({ width: 390, height: 844 });
  await feed.getByRole('button', { name: '即将弹出', exact: true }).click();
  assert.equal(await feed.evaluate(() => document.documentElement.scrollWidth), 390);
  await feed.screenshot({ path: join(out, 'upcoming-mobile.png'), fullPage: true });
  await cards.nth(1).getByRole('button', { name: /槽位 3/ }).click();
  assert.equal(await feed.evaluate(() => document.activeElement.id), 'title');
  assert.equal(await feed.locator('#title').inputValue(), second.title);
  assert.equal(await feed.locator('#desc').inputValue(), second.desc);
  assert.equal(await feed.locator('#match_event_id').inputValue(), second.id);
  assert.equal(await feed.locator('#window_type').inputValue(), 'news');
  assert.equal(await feed.locator('#mode').inputValue(), 'hijack_next');
  assert.equal(await feed.locator('#edit_style').inputValue(), 'hybrid');
  assert.ok(await feed.locator('#slot-enabled').isChecked());
  assert.deepEqual(await feed.locator('#options input').evaluateAll(inputs => inputs.map(i => i.value)), ['甲', '乙', '丙', '丁']);
  await feed.getByText('已保存到本机', { exact: true }).waitFor();
  await feed.locator('#option-0').focus();
  const saved = await (await feed.request.get(`${origin}/api/state`)).json();
  await feed.evaluate(state => receive(state), { ...saved, upcoming: [second] });
  assert.equal(await feed.evaluate(() => document.activeElement.id), 'option-0',
    'Incoming events must not recreate unchanged option controls');
  await feed.close();
  const desktop = await browser.newPage({ viewport: { width: 1280, height: 840 } });
  await open(desktop);
  await desktop.getByText(/当前暂无待触发排期事件/).waitFor();
  await desktop.getByRole('heading', { name: '接下来 3 个事件' }).waitFor();
  await desktop.getByRole('tab', { name: '整蛊剧本包' }).click();
  await desktop.getByRole('button', { name: '套用剧本' }).first().click();
  await desktop.getByRole('button', { name: '确认', exact: true }).click();
  await desktop.getByText('剧本已载入三个槽位').waitFor();
  assert.match(await desktop.locator('#title').inputValue(), /疯狂星期四/);
  await desktop.getByRole('tab', { name: '第 2 个事件（槽位 2）' }).click();
  await desktop.locator('#edit_style').selectOption('hybrid');
  await desktop.getByRole('button', { name: '添加规则' }).click();
  await desktop.getByRole('textbox', { name: '查找 1' }).fill('炸鸡');
  await desktop.getByRole('textbox', { name: '替换 1' }).fill('茶叶');
  await desktop.getByText('已保存到本机', { exact: true }).waitFor();
  await desktop.getByRole('button', { name: '一键部署' }).click();
  await desktop.getByRole('dialog').getByText('游戏路径：', { exact: false }).waitFor();
  await desktop.getByRole('dialog').getByRole('button', { name: '关闭', exact: true }).click();
  await desktop.getByRole('button', { name: '手机遥控' }).click();
  await desktop.getByRole('button', { name: '开启手机/局域网遥控' }).click();
  {
    await desktop.locator('#qr svg').waitFor();
    assert.match(await desktop.locator('#lan-pin').textContent(), /^\d{4}$/);
    await desktop.getByRole('button', { name: '关闭手机/局域网遥控' }).click();
    await desktop.getByRole('button', { name: '开启手机/局域网遥控' }).waitFor();
  }
  await desktop.getByRole('dialog').getByRole('button', { name: '关闭', exact: true }).click();
  await desktop.getByRole('tab', { name: '即将触发（槽位 1）' }).click();
  await desktop.getByRole('tab', { name: '整蛊剧本包' }).click();
  await desktop.getByText('史诗级离谱世界新闻').waitFor();
  await desktop.locator('#notice').waitFor({ state: 'hidden' });
  assert.equal(await desktop.evaluate(() => document.documentElement.scrollWidth), 1280);
  await desktop.screenshot({ path: join(out, 'controller-desktop.png') });

  const mobile = await browser.newPage({ viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true });
  await open(mobile);
  await mobile.getByRole('button', { name: '事件库', exact: true }).click();
  await mobile.getByRole('searchbox').fill('德奥合并');
  await mobile.locator('#search-results summary').filter({ hasText: 'germany.4' }).first().waitFor();
  assert.equal(await mobile.evaluate(() => document.documentElement.scrollWidth), 390);
  await mobile.getByRole('button', { name: '事件队列', exact: true }).click();
  await mobile.locator('#title').waitFor();
  assert.match(await mobile.locator('#title').inputValue(), /疯狂星期四/);
  assert.equal(await mobile.evaluate(() => document.documentElement.scrollWidth), 390);
  await mobile.screenshot({ path: join(out, 'controller-mobile.png'), fullPage: true });
  await mobile.getByRole('button', { name: '事件库', exact: true }).click();
  const result = mobile.locator('#search-results details').filter({ hasText: 'germany.4' }).first();
  if (!await result.evaluate(el => el.open)) await result.locator('summary').click();
  await mobile.route('**/api/fire_upcoming', route => route.fulfill({ json: { applied: false, error: '游戏未连接' } }));
  await result.getByRole('button', { name: '提前发' }).click();
  await mobile.getByText('游戏未连接', { exact: true }).waitFor();
  await result.getByRole('button', { name: /槽位 1/ }).click();
  await mobile.getByRole('button', { name: '确认', exact: true }).click();
  await mobile.locator('#title').waitFor();
  assert.equal(await mobile.locator('#match_event_id').inputValue(), 'germany.4');
  assert.equal(await mobile.locator('#mode').inputValue(), 'hijack_next');
  assert.ok(await mobile.locator('#slot-enabled').isChecked());
  assert.deepEqual(errors, []);
  console.log(`Desktop and mobile UI checks passed: ${out}`);
} finally {
  await browser?.close();
  if (processUnderTest.exitCode === null && processUnderTest.signalCode === null) {
    const done = once(processUnderTest, 'exit');
    processUnderTest.kill();
    await done.catch(() => {});
  }
  await rm(data, { recursive: true, force: true });
}
