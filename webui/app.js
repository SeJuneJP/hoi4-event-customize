'use strict';

const $ = id => document.getElementById(id);
const local = location.hostname === '127.0.0.1';
const labels = ['即将触发（槽位 1）', '第 2 个事件（槽位 2）', '第 3 个事件（槽位 3）'];
const fresh = () => ({
  enabled: false, mode: 'hijack_next', edit_style: 'replace', target_scope: 'all',
  window_type: 'country', match_event_id: '', title: '', desc: '', options: [],
  patch_rules: [], consume_on_trigger: true,
});
let slots = [fresh(), fresh(), fresh()];
let selected = 0;
let lan = { enabled: false };
let saveTimer;
let saveChain = Promise.resolve();
let editGeneration = 0;
let dirty = false;
let savingSlots = '';
let failureTimer;
let confirmResolve;
let captureSignature = '';
let upcomingSignature = '';
let searchTimer;
let searchCancellation;
let presetsLoaded = false;
let lastEvent = 0;

function node(name, className, text) {
  const value = document.createElement(name);
  if (className) value.className = className;
  if (text !== undefined) value.textContent = text;
  return value;
}

function icon(name) {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('class', 'icon');
  svg.setAttribute('aria-hidden', 'true');
  const use = document.createElementNS(ns, 'use');
  use.setAttribute('href', `#i-${name}`);
  svg.append(use);
  return svg;
}

function button(text, callback, extra = '', glyph) {
  const element = node('button', `button compact ${extra}`.trim());
  element.type = 'button';
  if (glyph) element.append(icon(glyph));
  if (text) element.append(document.createTextNode(text));
  element.addEventListener('click', callback);
  return element;
}

function iconButton(glyph, title, callback) {
  const element = button('', callback, 'icon-button danger', glyph);
  element.title = title;
  element.setAttribute('aria-label', title);
  return element;
}

function notice(message, error = false) {
  clearTimeout(failureTimer);
  const element = $('deploy-dialog').open ? $('deploy-notice') : $('notice');
  $('notice').hidden = $('deploy-notice').hidden = true;
  element.classList.toggle('error', error);
  element.textContent = message;
  element.hidden = false;
  failureTimer = setTimeout(() => { element.hidden = true; }, error ? 5500 : 3300);
}

async function api(path, body, signal) {
  const response = await fetch(path, {
    ...(body === undefined ? {} : {
      method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body),
    }),
    signal: signal ?? AbortSignal.timeout(7000),
  });
  if (response.status === 401 && !local) { location.reload(); throw new Error('手机会话已结束'); }
  const data = await response.json();
  if (!response.ok) throw new Error(data.error || `HTTP ${response.status}`);
  return data;
}

function go(id, fn) {
  $(id).addEventListener('click', async event => {
    const element = event.currentTarget;
    element.disabled = true;
    try { await fn(); }
    catch (error) { notice(error.message, true); }
    finally { element.disabled = false; }
  });
}

function confirmAction(title, copy) {
  const dialog = $('confirm-dialog');
  $('confirm-title').textContent = title;
  $('confirm-copy').textContent = copy;
  dialog.returnValue = 'cancel';
  dialog.showModal();
  return new Promise(resolve => { confirmResolve = resolve; });
}
$('confirm-dialog').addEventListener('close', () => {
  confirmResolve?.($('confirm-dialog').returnValue === 'confirm');
  confirmResolve = undefined;
});
document.querySelectorAll('dialog .close').forEach(close => close.addEventListener('click', () => close.closest('dialog').close()));

function countField(field, value, max) {
  const length = Array.from(value.replace(/\r\n/g, '\n').replace(/§[RGYCW!]/g, '\u0000')).length;
  field.textContent = `${length} / ${max}`;
  field.classList.toggle('over', length > max);
  field.title = length > max ? '超出多人同步字符上限' : '';
}

function displayTitle(text) { return text.replace(/§[RGYCW!]/g, '').trim(); }

function renderQueue() {
  if (!$('queue').children.length) {
    slots.forEach((_, i) => {
      const tab = node('button', 'slot-card');
      tab.id = `queue-slot-${i}`;
      tab.role = 'tab';
      tab.setAttribute('aria-controls', 'editor');
      tab.append(node('span', 'ordinal', `0${i + 1}`), node('strong'), node('span', 'slot-summary'));
      tab.addEventListener('click', () => selectSlot(i));
      tab.addEventListener('keydown', event => {
        if (!['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(event.key)) return;
        event.preventDefault();
        const next = event.key === 'Home' ? 0 : event.key === 'End' ? 2 : (i + (event.key === 'ArrowLeft' ? 2 : 1)) % 3;
        selectSlot(next);
        $(`queue-slot-${next}`).focus();
      });
      $('queue').append(tab);
    });
  }
  slots.forEach((slot, i) => {
    const tab = $(`queue-slot-${i}`);
    tab.setAttribute('aria-selected', String(i === selected));
    tab.setAttribute('aria-label', labels[i]);
    tab.tabIndex = i === selected ? 0 : -1;
    tab.children[1].textContent = displayTitle(slot.title) || ['即将触发', '第 2 个事件', '第 3 个事件'][i];
    tab.children[2].textContent = slot.enabled ? (slot.mode === 'hijack_next' ? '已启用 · 劫持' : '已启用 · 空投')
      : (slot.title || slot.desc || slot.patch_rules.length ? '草稿 · 已暂停' : '未配置');
    tab.children[2].classList.toggle('armed', slot.enabled);
  });
}

function selectSlot(index) {
  selected = index;
  renderQueue();
  renderEditor();
}

function current() { return slots[selected]; }

function renderOptionRows() {
  $('options').replaceChildren();
  current().options.forEach((text, i) => {
    const row = node('div', 'option-row');
    const field = node('div');
    const title = node('div', 'field-label');
    const label = node('label', '', `按钮 ${i + 1}`);
    label.htmlFor = `option-${i}`;
    const count = node('span', 'count');
    title.append(label, count);
    const input = node('input');
    input.id = label.htmlFor;
    input.type = 'text';
    input.placeholder = '留空保留原按钮';
    input.value = text;
    countField(count, text, 24);
    input.addEventListener('input', () => {
      current().options[i] = input.value;
      countField(count, input.value, 24);
      markDirty();
    });
    field.append(title, input);
    row.append(field, iconButton('x', `移除按钮 ${i + 1}`, () => {
      current().options.splice(i, 1);
      renderOptionRows();
      markDirty();
    }));
    $('options').append(row);
  });
  $('add-option').disabled = current().options.length >= 4;
}

function renderPatchRows() {
  $('patches').replaceChildren();
  current().patch_rules.forEach((rule, i) => {
    const row = node('div', 'patch-row');
    const input = (key, name) => {
      const element = node('input');
      element.id = `patch-${key}-${i}`;
      element.placeholder = name;
      element.setAttribute('aria-label', `${name} ${i + 1}`);
      element.value = rule[key];
      element.addEventListener('input', () => { rule[key] = element.value; markDirty(); });
      return element;
    };
    row.append(input('find', '查找'), icon('chevron'), input('replace', '替换'),
      iconButton('x', `删除规则 ${i + 1}`, () => {
        current().patch_rules.splice(i, 1);
        renderPatchRows();
        markDirty();
      }));
    $('patches').append(row);
  });
  $('add-patch').disabled = current().patch_rules.length >= 32;
}

function editorModes() {
  $('replacement-fields').hidden = current().edit_style === 'patch';
  $('patch-fields').hidden = current().edit_style === 'replace';
  $('match_event_id').disabled = current().mode !== 'hijack_next';
}

function renderEditor() {
  const slot = current();
  $('slot-number').textContent = `0${selected + 1}`;
  $('editor-title').textContent = labels[selected];
  $('editor').setAttribute('aria-labelledby', `queue-slot-${selected}`);
  $('slot-enabled').checked = slot.enabled;
  $('mode').value = slot.mode === 'hijack_next' ? 'hijack_next' : 'native';
  for (const key of ['edit_style', 'target_scope', 'window_type', 'match_event_id', 'title', 'desc']) $(key).value = slot[key];
  countField($('title-count'), slot.title, 36);
  countField($('desc-count'), slot.desc, 160);
  editorModes();
  renderOptionRows();
  renderPatchRows();
  $('move-up').disabled = selected === 0;
  $('move-down').disabled = selected === 2;
}

function markDirty() {
  editGeneration++;
  dirty = true;
  renderQueue();
  $('draft-status').textContent = '草稿待保存';
  clearTimeout(saveTimer);
  saveTimer = setTimeout(() => flushDraft().catch(error => notice(error.message, true)), 400);
}

function flushDraft(sync = false) {
  clearTimeout(saveTimer);
  const generation = editGeneration;
  const data = JSON.stringify(slots);
  saveChain = saveChain.catch(() => {}).then(async () => {
    savingSlots = data;
    try {
      const result = await api('/api/slots', { slots: JSON.parse(data), sync });
      if (editGeneration === generation) {
        dirty = false;
        $('draft-status').textContent = '已保存到本机';
      }
      return result;
    } catch (error) {
      $('draft-status').textContent = '保存失败';
      throw error;
    } finally { savingSlots = ''; }
  });
  return saveChain;
}

for (const key of ['match_event_id', 'title', 'desc']) {
  $(key).addEventListener('input', () => {
    current()[key] = $(key).value;
    if (key !== 'match_event_id') countField($(`${key}-count`), $(key).value, key === 'title' ? 36 : 160);
    markDirty();
  });
}
for (const key of ['mode', 'edit_style', 'target_scope', 'window_type']) {
  $(key).addEventListener('change', () => {
    if (key !== 'mode') current()[key] = $(key).value;
    current().mode = $('mode').value === 'hijack_next' ? 'hijack_next' : 'fire_native';
    editorModes();
    markDirty();
  });
}
$('slot-enabled').addEventListener('change', () => { current().enabled = $('slot-enabled').checked; markDirty(); });
$('global-enabled').addEventListener('change', async () => {
  const requested = $('global-enabled').checked;
  try {
    const result = await api('/api/slots', { global_enabled: requested });
    notice(result.applied === false ? '拦截开关已保存，游戏未连接' : (requested ? '拦截已启用' : '拦截已暂停'), result.applied === false);
  } catch (error) {
    $('global-enabled').checked = !requested;
    notice(error.message, true);
  }
});
document.querySelectorAll('[data-color]').forEach(element => element.addEventListener('click', () => {
  const field = $('title');
  const at = field.selectionStart ?? field.value.length;
  field.setRangeText(element.dataset.color, at, at, 'end');
  field.focus();
  field.dispatchEvent(new Event('input'));
}));
$('add-option').addEventListener('click', () => {
  if (current().options.length >= 4) return;
  current().options.push('');
  renderOptionRows();
  $(`option-${current().options.length - 1}`).focus();
  markDirty();
});
$('add-patch').addEventListener('click', () => {
  if (current().patch_rules.length >= 32) return;
  current().patch_rules.push({ find: '', replace: '' });
  renderPatchRows();
  $(`patch-find-${current().patch_rules.length - 1}`).focus();
  markDirty();
});

function move(offset) {
  const target = selected + offset;
  if (target < 0 || target > 2) return;
  [slots[selected], slots[target]] = [slots[target], slots[selected]];
  selectSlot(target);
  markDirty();
}
$('move-up').addEventListener('click', () => move(-1));
$('move-down').addEventListener('click', () => move(1));

function showBridge(data, text) {
  if (data.applied === true) notice(text);
  else notice(data.error || '请求未送达游戏', true);
}
async function sendCommand(path, text, index = selected) {
  if (dirty) await flushDraft();
  await saveChain;
  const response = await api(path, { slot_index: index });
  showBridge(response, text);
  return response;
}
go('sync-all', async () => showBridge(await flushDraft(true), '3 个槽位已提交到游戏'));
go('sync-slot', () => sendCommand('/api/sync_now', '槽位已提交同步'));
go('fire', () => sendCommand('/api/fire_native', '空投已提交到游戏'));
go('advance', () => sendCommand('/api/advance', '已请求推进下一槽位'));
go('hot-patch', () => sendCommand('/api/hot_patch', '已提交当前事件热更新'));
go('clear-slot', async () => {
  if (!(await confirmAction('清空此槽位', '将清空这个槽位的本机草稿。'))) return;
  slots[selected] = fresh();
  selectSlot(selected);
  markDirty();
  await flushDraft();
});
go('clear-all', async () => {
  if (!(await confirmAction('全部清空恢复', '将清空三个槽位，并请求游戏恢复原事件文本。'))) return;
  await sendCommand('/api/clear_all', '三个槽位已清空');
  slots = [fresh(), fresh(), fresh()];
  dirty = false;
  selectSlot(0);
  $('draft-status').textContent = '已保存到本机';
});

function showPanel(name) {
  document.querySelector('.shell').dataset.panel = name;
  document.querySelectorAll('.mobile-tab').forEach(tab => {
    const active = tab.dataset.panel === name && (name === 'workspace' || $(`tab-${tab.dataset.tab}`).ariaSelected === 'true');
    tab.classList.toggle('selected', active);
    tab.setAttribute('aria-pressed', String(active));
  });
}

const intelTabs = [...document.querySelectorAll('[data-intel]')].map(tab => tab.dataset.intel);
function switchIntel(name) {
  for (const id of intelTabs) {
    $(`${id}-panel`).hidden = id !== name;
    $(`tab-${id}`).setAttribute('aria-selected', String(id === name));
    $(`tab-${id}`).tabIndex = id === name ? 0 : -1;
  }
  if (name === 'presets') loadPresets().catch(error => notice(error.message, true));
}
document.querySelectorAll('[data-intel]').forEach(tab => {
  tab.addEventListener('click', () => switchIntel(tab.dataset.intel));
  tab.addEventListener('keydown', event => {
    const names = intelTabs;
    if (!['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(event.key)) return;
    event.preventDefault();
    const name = event.key === 'Home' ? names[0] : event.key === 'End' ? names.at(-1)
      : names[(names.indexOf(tab.dataset.intel) + (event.key === 'ArrowLeft' ? names.length - 1 : 1)) % names.length];
    switchIntel(name);
    $(`tab-${name}`).focus();
  });
});
document.querySelectorAll('.mobile-tab').forEach(tab => tab.addEventListener('click', () => {
  if (tab.dataset.tab) switchIntel(tab.dataset.tab);
  showPanel(tab.dataset.panel);
}));

function empty(glyph, title, copy) {
  const element = node('div', 'empty');
  element.append(icon(glyph), node('strong', '', title));
  if (copy) element.append(node('small', '', copy));
  return element;
}

function eventOptions(item) {
  return Array.isArray(item.options)
    ? item.options.map(option => typeof option === 'string' ? option : String(option?.text ?? '')) : [];
}

function eventContent(item) {
  return {
    window_type: item.window_type === 'news' || item.window_type === 1 ? 'news' : 'country',
    title: String(item.title || ''), desc: String(item.desc || item.description || ''),
    options: eventOptions(item).slice(0, 4),
  };
}

async function loadEvent(item, index) {
  const previous = slots[index];
  if (JSON.stringify(previous) !== JSON.stringify(fresh())
    && !(await confirmAction(`载入到槽位 ${index + 1} 微调`, '将替换此槽位的本机草稿。'))) return;
  slots[index] = {
    ...fresh(), ...eventContent(item), enabled: true, edit_style: 'hybrid',
    match_event_id: String(item.id || item.event_id || ''),
    target_scope: previous.target_scope,
  };
  selectSlot(index);
  showPanel('workspace');
  markDirty();
  $('title').focus();
  notice(`已将「${displayTitle(current().title) || current().match_event_id}」载入槽位 ${index + 1}，改几个字即可同步整蛊`);
}

function eventActions(item, captured = false) {
  const actions = node('div', 'event-actions');
  slots.forEach((_, index) => {
    const choose = button(index === 0 ? '槽位 1 微调' : `槽位 ${index + 1}`, () => loadEvent(item, index));
    choose.title = `载入到槽位 ${index + 1} 微调`;
    actions.append(choose);
  });
  if (captured) actions.append(button('热更新当前已打开弹窗', () => {
    sendCommand('/api/hot_patch', '已用当前槽位提交热更新').catch(error => notice(error.message, true));
  }, 'ghost', 'bolt'));
  else {
    const fire = button('提前发', async () => {
      fire.disabled = true;
      try {
        const result = await api('/api/fire_upcoming', { ...eventContent(item), target_scope: current().target_scope });
        showBridge(result, `已提交提前发送「${displayTitle(item.title || item.id)}」`);
      } catch (error) { notice(error.message, true); }
      finally { fire.disabled = false; }
    }, 'early-fire', 'bolt');
    fire.disabled = !item.title;
    fire.title = item.title ? '按当前槽位的生效范围立即发送，不改变原排期' : '未找到原标题，请先载入槽位补充标题';
    actions.append(fire);
  }
  return actions;
}

function upcomingCard(item, index) {
  const card = node('article', 'upcoming-card');
  const meta = node('div', 'upcoming-meta');
  if (!index) meta.append(node('strong', '', item.source === 'delayed' ? '下一个即将弹出' : '下一条预测'));
  meta.append(node('span', 'source', item.source_label),
    node('span', '', [item.window_type === 'news' ? '新闻' : '国家', item.country_tag, item.id].filter(Boolean).join(' · ')));
  card.append(meta, node('h3', '', displayTitle(item.title || '未找到原标题')));
  if (item.desc) card.append(node('p', '', item.desc));
  const chips = node('ul', 'option-chips');
  eventOptions(item).forEach((option, i) => chips.append(node('li', '', option || `按钮 ${i + 1} · 未翻译`)));
  if (chips.children.length) card.append(chips);
  card.append(eventActions(item));
  return card;
}

function renderUpcoming(rows) {
  if (!Array.isArray(rows)) return;
  const signature = JSON.stringify(rows);
  if (signature === upcomingSignature) return;
  upcomingSignature = signature;
  $('upcoming-number').textContent = `${rows.length} 条待弹出`;
  $('upcoming').replaceChildren(...(rows.length ? rows.map(upcomingCard)
    : [empty('next', '当前暂无待触发排期事件', '在游戏里选择一个国策或推进游戏时间，即将弹出的事件会自动出现在这里；也可先在「事件库搜索」中挑选历史事件。')]));
}

function eventCard(item, captured = false, open = false) {
  const details = node('details', 'event-row');
  details.open = open;
  const id = item.id || item.event_id;
  const summary = node('summary', '', displayTitle(String(item.title || id || '未命名事件')));
  summary.append(node('small', '', [id, captured && item.seq ? `#${item.seq}` : ''].filter(Boolean).join(' · ') || '事件原文'));
  const body = node('div', 'event-preview');
  body.append(node('p', '', item.desc || item.description || ''));
  const options = node('ol');
  for (const option of eventOptions(item)) options.append(node('li', '', option));
  if (options.children.length) body.append(options);
  body.append(eventActions(item, captured));
  details.append(summary, body);
  return details;
}

function renderCaptures(rows) {
  if (!Array.isArray(rows)) return;
  const signature = JSON.stringify(rows);
  if (signature === captureSignature) return;
  captureSignature = signature;
  $('capture-number').textContent = `${rows.length} 条`;
  $('captures').replaceChildren(...(rows.length
    ? rows.slice().reverse().map((item, i) => eventCard(item, true, i === 0))
    : [empty('capture', '暂无捕获事件', '等待游戏事件')]));
}

async function lookup() {
  searchCancellation?.abort();
  const query = $('search').value.trim();
  if (!query) { $('search-results').replaceChildren(empty('search', '输入事件名称或 ID')); return; }
  searchCancellation = new AbortController();
  const signal = AbortSignal.any([searchCancellation.signal, AbortSignal.timeout(7000)]);
  try {
    const data = await api(`/api/loc/search?q=${encodeURIComponent(query)}&limit=30`, undefined, signal);
    if (signal.aborted) return;
    $('search-results').replaceChildren(...(data.results.length ? data.results.map((item, i) => eventCard(item, false, i === 0))
      : [empty('search', data.indexed ? '没有匹配的事件' : '未找到中文事件文件')]));
  } catch (error) {
    if (error.name !== 'AbortError') $('search-results').replaceChildren(empty('search', error.message));
  }
}
$('search').addEventListener('input', () => {
  clearTimeout(searchTimer);
  searchCancellation?.abort();
  searchTimer = setTimeout(lookup, 250);
});

function presetSlots(input) {
  if (!Array.isArray(input) || input.length !== 3) throw new Error('剧本需要包含 3 个槽位');
  return input.map(slot => {
    if (!slot || typeof slot !== 'object' || Array.isArray(slot)) throw new Error('槽位格式不正确');
    const value = fresh();
    for (const key of Object.keys(value)) {
      if (!(key in slot)) continue;
      if (typeof slot[key] !== typeof value[key]) throw new Error(`字段格式不正确：${key}`);
      value[key] = slot[key];
    }
    if (!Array.isArray(value.options) || value.options.length > 4 || value.options.some(text => typeof text !== 'string')
      || !Array.isArray(value.patch_rules) || value.patch_rules.length > 32
      || value.patch_rules.some(rule => typeof rule?.find !== 'string' || typeof rule?.replace !== 'string')
      || !['hijack_next', 'fire_native'].includes(value.mode)
      || !['replace', 'patch', 'hybrid'].includes(value.edit_style)
      || !['all', 'friends', 'host'].includes(value.target_scope)
      || !['country', 'news'].includes(value.window_type)) throw new Error('剧本包含无效的槽位设置');
    return value;
  });
}

async function applyPreset(input) {
  const checked = presetSlots(input);
  if (!(await confirmAction('套用剧本', '此操作会替换当前三个槽位的本机草稿。'))) return;
  const before = slots;
  slots = checked;
  selectSlot(0);
  showPanel('workspace');
  markDirty();
  try {
    await flushDraft();
    notice('剧本已载入三个槽位');
  } catch (error) {
    slots = before;
    selectSlot(0);
    throw error;
  }
}
async function loadPresets() {
  if (presetsLoaded) return;
  const data = await api('/api/presets');
  $('presets').replaceChildren(...data.presets.map((preset, index) => {
    const row = node('section', 'preset-row');
    row.append(node('h3', '', `0${index + 1}  ${preset.name}`), node('p', '', preset.description),
      button('套用剧本', () => applyPreset(preset.slots).catch(error => notice(error.message, true))));
    return row;
  }));
  presetsLoaded = true;
}
$('import').addEventListener('click', () => $('import-file').click());
$('import-file').addEventListener('change', async () => {
  const file = $('import-file').files[0];
  if (!file) return;
  try {
    if (file.size > 256 * 1024) throw new Error('剧本 JSON 过大');
    const data = JSON.parse((await file.text()).replace(/^\uFEFF/, ''));
    await applyPreset(data.slots ?? data);
  } catch (error) { notice(error.message, true); }
  finally { $('import-file').value = ''; }
});
$('export').addEventListener('click', () => {
  const link = node('a');
  link.href = URL.createObjectURL(new Blob([JSON.stringify({ version: 1, slots }, null, 2)], { type: 'application/json' }));
  link.download = 'hoi4-event-prank.json';
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
});

function renderInstall(data, init = false) {
  if (init) {
    $('game-path').value = data.game_override || '';
    $('scan-mods').checked = Boolean(data.scan_mods);
  }
  $('game-path').placeholder = data.game_dir || '输入含 hoi4.exe 的目录';
  $('install-summary').replaceChildren(
    node('div', data.game_running ? 'running' : 'stopped', data.game_running
      ? `游戏进程：hoi4.exe 运行中（PID ${data.game_pid}，请先退出游戏）` : '游戏进程：未运行（可安全安装）'),
    node('div', '', `游戏路径：${data.game_dir || '未找到'}`),
    node('div', '', `Mod 目录：${data.mod_dir || '未找到'}`),
    node('div', '', `桥接：${data.bridge_installed ? '已安装' : data.bridge_available ? '未安装' : '安装包缺少 version.dll'}`),
    node('div', '', `Mod：${data.mod_installed ? '已部署' : data.mod_available ? '未部署' : '安装包缺少 Mod'}`),
  );
  $('install-bridge').textContent = data.bridge_installed ? '重新安装房主桥接（已安装）' : '安装房主桥接';
  $('install-mod').textContent = data.mod_installed ? '重新部署 Mod（已部署）' : '部署创意工坊 Mod';
  $('install-bridge').disabled = !(data.game_found && data.bridge_available);
  $('uninstall-bridge').disabled = !data.bridge_installed;
  $('install-mod').disabled = !(data.mod_dir && data.mod_available);
}
go('open-deploy', async () => {
  $('deploy-notice').hidden = true;
  renderInstall(await api('/api/install/status'), true);
  $('deploy-dialog').showModal();
});
async function saveSettings(path) {
  renderInstall(await api('/api/install/settings', { game_dir: path, scan_mods: $('scan-mods').checked }));
  notice('部署设置已更新');
  if ($('search').value.trim()) await lookup();
}
go('save-path', () => saveSettings($('game-path').value.trim()));
go('auto-path', async () => { $('game-path').value = ''; await saveSettings(''); });
$('scan-mods').addEventListener('change', () => {
  api('/api/install/settings', { scan_mods: $('scan-mods').checked })
    .then(data => { renderInstall(data); if ($('search').value.trim()) return lookup(); })
    .catch(error => { $('scan-mods').checked = !$('scan-mods').checked; notice(error.message, true); });
});
for (const [id, path, success] of [
  ['install-bridge', '/api/install/bridge', '房主桥接已安装就绪'],
  ['uninstall-bridge', '/api/uninstall/bridge', '房主桥接已卸载'],
  ['install-mod', '/api/install/mod', '创意工坊 Mod 已部署到启动器'],
]) {
  $(id).addEventListener('click', async () => {
    $('deploy-actions').disabled = true;
    $('deploy-notice').hidden = true;
    try {
      if (id !== 'install-mod') {
        const data = await api('/api/install/status');
        renderInstall(data);
        const uninstall = id === 'uninstall-bridge';
        if (data.game_running && (uninstall || !data.bridge_installed)) {
          const action = uninstall ? '卸载' : '安装';
          return notice(`检测到 hoi4.exe 正在运行（PID ${data.game_pid}），请先彻底退出游戏后再${action}房主桥接`, true);
        }
        if (uninstall && !(await confirmAction('卸载房主桥接', '确认卸载房主桥接并恢复原版文件？'))) return;
      }
      renderInstall(await api(path, {}));
      notice(success);
    } catch (error) { notice(error.message, true); }
    finally { $('deploy-actions').disabled = false; }
  });
}

async function checkConnection() {
  const dialog = $('check-dialog');
  const retry = $('recheck-connection');
  if (!dialog.open) dialog.showModal();
  if (retry.disabled) return;
  retry.disabled = true;
  $('check-banner').dataset.level = 'pending';
  $('check-verdict').textContent = '正在检测连接…';
  $('check-summary').textContent = '';
  $('check-latency').hidden = true;
  $('check-list').replaceChildren();
  try {
    const data = await api('/api/connection/check');
    const verdicts = { ready: '连接成功', partial: '联机同步待就绪', offline: '连接未就绪' };
    const badges = { ok: '通过', warn: '提示', fail: '未通过' };
    $('check-banner').dataset.level = data.level;
    $('check-verdict').textContent = verdicts[data.level];
    $('check-summary').textContent = data.attached && !data.hooks_ready
      ? '已连接游戏内桥接，但事件 Hook 未就绪。请查看游戏目录的 hoi4_event_prank.log。' : data.summary;
    $('check-latency').hidden = !data.attached;
    $('check-latency').textContent = data.attached ? `延迟 ${data.latency_ms} ms` : '';
    $('check-list').replaceChildren(...data.checks.map(item => {
      const row = node('li');
      row.append(node('strong', '', item.label), node('span', `check-badge ${item.status}`, badges[item.status]),
        node('small', '', item.detail));
      return row;
    }));
    api('/api/state').then(receive).catch(() => {}); // SSE also delivers the new status.
  } catch (error) {
    $('check-banner').dataset.level = 'offline';
    $('check-verdict').textContent = '检测失败';
    $('check-summary').textContent = error.message;
  } finally { retry.disabled = false; }
}
for (const id of ['check-connection', 'deploy-check', 'recheck-connection']) {
  $(id).addEventListener('click', checkConnection);
}

function renderLan(data) {
  const changed = data.url !== lan.url;
  lan = data;
  $('lan-state').textContent = data.enabled ? '局域网已启用' : '本机模式';
  $('lan-state').classList.toggle('ready', data.enabled);
  $('toggle-lan').textContent = data.enabled ? '关闭手机/局域网遥控' : '开启手机/局域网遥控';
  $('rotate-pin').hidden = !data.enabled;
  $('lan-details').hidden = !data.url;
  $('lan-warning').hidden = !data.url;
  if (!data.url) { $('qr').replaceChildren(); return; }
  const url = new URL(data.url);
  if (url.protocol !== 'http:') return;
  const link = $('lan-url');
  link.href = url.href;
  link.textContent = url.href;
  $('lan-pin').textContent = data.pin;
  if (changed || !$('qr').children.length) {
    const code = qrcode(0, 'M');
    code.addData(url.href);
    code.make();
    const svg = new DOMParser().parseFromString(code.createSvgTag({ cellSize: 4, margin: 16, scalable: true }), 'image/svg+xml');
    $('qr').replaceChildren(svg.documentElement);
  }
}
go('open-lan', () => $('lan-dialog').showModal());
async function changeLan(enabled) {
  const pin = $('custom-pin').value.trim();
  if (enabled && pin && !/^\d{4}$/.test(pin)) throw new Error('PIN 必须是 4 位数字');
  let data = await api('/api/lan', { enabled, ...(pin && enabled ? { pin } : {}) });
  for (let attempt = 0; data.pending && attempt < 50; ++attempt) {
    await new Promise(resolve => setTimeout(resolve, 150));
    try { data = (await api('/api/state', undefined, AbortSignal.timeout(700))).lan; }
    catch { /* The listener may be between addresses. */ }
  }
  if (data.pending || data.error || data.enabled !== enabled) {
    throw new Error(data.error || '切换手机遥控未完成');
  }
  $('custom-pin').value = '';
  renderLan(data);
  notice(enabled ? '手机遥控已开启' : '手机遥控已关闭');
}
go('toggle-lan', () => changeLan(!lan.enabled));
go('rotate-pin', () => changeLan(true));
go('copy-lan', async () => {
  try { await navigator.clipboard.writeText(lan.url); }
  catch {
    const range = document.createRange();
    range.selectNodeContents($('lan-url'));
    const selection = getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
    if (!document.execCommand('copy')) throw new Error('请长按复制手机遥控网址');
    selection.removeAllRanges();
  }
  notice('手机网址已复制');
});

function receive(data) {
  if (Array.isArray(data.slots) && data.slots.length === 3 && !dirty && !savingSlots) {
    const incoming = presetSlots(data.slots);
    if (JSON.stringify(incoming) !== JSON.stringify(slots)) {
      slots = incoming;
      renderQueue();
      renderEditor();
    }
  }
  if (typeof data.global_enabled === 'boolean') $('global-enabled').checked = data.global_enabled;
  const stat = data.status || {};
  const modCount = Number(stat.tokens_found ?? stat.mod_tokens_detected ?? stat.mod_tokens ?? stat.token_count ?? stat.tokens_detected ?? 0);
  const modReady = Boolean(stat.mod_tokens_ready ?? stat.tokens_ready ?? (modCount > 0));
  const mp = Boolean(stat.multiplayer ?? stat.is_multiplayer ?? stat.mp_ready ?? modReady);
  const running = Boolean(stat.attached);
  const status = $('connection');
  const hooksPending = running && stat.hooks_ready === false;
  const connectionText = !running ? '未启动' : hooksPending ? '已连接·Hook 未就绪'
    : mp && modReady ? '已连接·联机同步就绪' : mp ? '已连接·联机待命' : '已连接·单人';
  status.classList.toggle('online', running && !hooksPending);
  status.replaceChildren(node('span', 'status-dot'), document.createTextNode(connectionText));
  $('token-state').textContent = running && modReady ? 'Mod Token 已就绪' : 'Mod Token 未就绪';
  $('token-state').classList.toggle('ready', running && modReady);
  const queued = stat.sync_queue_size ?? stat.sync_queue_remaining ?? stat.sync_remaining ?? 0;
  $('sync-state').textContent = queued > 0 ? `同步剩余 ${queued}` : '同步待命';
  renderCaptures(data.captured);
  renderUpcoming(data.upcoming);
  if (data.lan) renderLan(data.lan);
}

document.querySelectorAll('.local-only').forEach(element => { element.hidden = !local; });
renderQueue();
renderEditor();
renderCaptures([]);
renderUpcoming([]);
lookup();
switchIntel('upcoming');
showPanel('intel');
api('/api/state').then(receive).catch(error => notice(error.message, true));
const stream = new EventSource('/api/events');
stream.onmessage = event => {
  try { receive(JSON.parse(event.data)); lastEvent = Date.now(); }
  catch (error) { notice(error.message, true); }
};
setInterval(() => {
  if (stream.readyState !== EventSource.OPEN || Date.now() - lastEvent > 5000)
    api('/api/state').then(receive).catch(() => {});
}, 2500);
