import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { once } from 'node:events';
import { mkdir, mkdtemp, rm } from 'node:fs/promises';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';

const [exe, edge, out = tmpdir()] = process.argv.slice(2);
const require = createRequire(import.meta.url);
const { chromium } = require(process.env.PLAYWRIGHT_CORE || 'playwright-core');
const data = await mkdtemp(join(tmpdir(), 'prank-ui-'));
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
  await mkdir(out, { recursive: true });
  const errors = [];
  const desktop = await browser.newPage({ viewport: { width: 1280, height: 840 } });
  desktop.on('pageerror', error => errors.push(error));
  await desktop.goto(origin);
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
  mobile.on('pageerror', error => errors.push(error));
  await mobile.goto(origin);
  await mobile.getByRole('button', { name: '事件库', exact: true }).click();
  await mobile.getByRole('searchbox').fill('德奥合并');
  await mobile.locator('#search-results summary').filter({ hasText: 'germany.4' }).first().waitFor();
  assert.equal(await mobile.evaluate(() => document.documentElement.scrollWidth), 390);
  await mobile.getByRole('button', { name: '事件队列', exact: true }).click();
  await mobile.locator('#title').waitFor();
  assert.match(await mobile.locator('#title').inputValue(), /疯狂星期四/);
  assert.equal(await mobile.evaluate(() => document.documentElement.scrollWidth), 390);
  await mobile.screenshot({ path: join(out, 'controller-mobile.png'), fullPage: true });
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
