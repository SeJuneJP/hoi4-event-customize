import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { existsSync, mkdtempSync, readFileSync, readdirSync, rmdirSync, unlinkSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const mod = join(root, 'mod', 'hoi4_event_prank');
const read = (path) => readFileSync(join(mod, path), 'utf8');
const langs = ['english', 'simp_chinese'];
const fields = [['t', 'title', 36], ['d', 'desc', 160], ...Array.from(
    { length: 4 }, (_, i) => [`b${i + 1}`, `btn${i + 1}`, 24],
)];
const commands = [
    'begin_tx', 'field_title', 'field_desc', 'field_b1', 'field_b2', 'field_b3', 'field_b4',
    'commit', 'overlay_country_on', 'overlay_news_on', 'overlay_off', 'fire_country_event',
    'fire_news_event', 'target_all', 'target_friends', 'target_host', 'clear_all',
].map((command) => `ep_cmd_${command}`);
const buttonNames = [
    ...Array.from({ length: 68 }, (_, i) => `ep_d${String(i).padStart(2, '0')}`),
    ...commands,
];
const files = [
    'descriptor.mod', 'common/ideas/ep_charset_tokens.txt',
    'common/synchronized_dynamic_tokens/ep_charset_tokens.txt',
    'common/scripted_effects/ep_generated_effects.txt', 'common/scripted_guis/ep_sync_receiver.txt',
    'interface/ep_sync_receiver.gui', 'common/on_actions/ep_on_actions.txt',
    'common/scripted_guis/ep_event_overlay.txt', 'interface/ep_overlay.gui',
    'common/scripted_triggers/ep_triggers.txt', 'events/ep_prank_events.txt',
    ...langs.flatMap((lang) => ['charset', 'slots'].map((name) =>
        `localisation/${lang}/ep_${name}_l_${lang}.yml`)),
];

function checkBraces(source, path) {
    let depth = 0;
    const tokens = /"(?:\\[\s\S]|[^"\\])*"|#[^\r\n]*|[{}"]/g;
    for (const [token] of source.matchAll(tokens)) {
        if (token === '{') ++depth;
        if (token === '}') assert.ok(--depth >= 0, `${path}: unexpected closing brace`);
        assert.notEqual(token, '"', `${path}: unclosed quote`);
    }
    assert.equal(depth, 0, `${path}: unclosed brace`);
}

function verifyOverlay(source) {
    const stack = [];
    const code = source.replace(/"(?:\\[\s\S]|[^"\\])*"|#[^\r\n]*/g, (text) => text[0] === '#' ? ' ' : '""');
    const tokens = /(\w+)\s*=\s*(\{|yes\b)?|[{}]/gi;
    for (const [token, key, value] of code.matchAll(tokens)) {
        if (value === '{' || token === '{') {
            stack.push({ type: key?.toLowerCase(), transparent: false });
        } else if (token === '}') {
            const block = stack.pop();
            if (['icontype', 'instanttextboxtype'].includes(block.type))
                assert.ok(block.transparent, `ep_overlay.gui: ${block.type} must be transparent`);
        } else if (key?.toLowerCase() === 'alwaystransparent') {
            const parent = stack.at(-1);
            assert.notEqual(parent.type, 'containerwindowtype',
                'ep_overlay.gui: alwaystransparent is invalid on containerWindowType');
            parent.transparent = value?.toLowerCase() === 'yes';
        }
    }
}

function verifyLocalisation(path, lang) {
    const bytes = readFileSync(path);
    assert.deepEqual([...bytes.subarray(0, 3)], [0xef, 0xbb, 0xbf], `${path}: missing BOM`);
    const text = new TextDecoder('utf-8', { fatal: true }).decode(bytes);
    assert.ok(text.startsWith(`l_${lang}:\n`) || text.startsWith(`l_${lang}:\r\n`), `${path}: wrong header`);
    return text;
}

function verifyPaperSprite(path) {
    const bytes = readFileSync(path);
    assert.ok(bytes.length >= 128, `${path}: truncated DDS header`);
    assert.equal(bytes.toString('ascii', 0, 4), 'DDS ', `${path}: wrong file signature`);
    assert.equal(bytes.toString('ascii', 84, 88), 'DXT1', `${path}: wrong compression format`);
    const height = bytes.readUInt32LE(12);
    const width = bytes.readUInt32LE(16);
    assert.ok(width > 0 && height > 0 && width % 4 === 0 && height % 4 === 0,
        `${path}: the base DXT1 texture must align to 4-by-4 blocks`);
    assert.equal(bytes.length - 128, width * height / 2, `${path}: truncated DXT1 data`);
}

function run(command, args, options = {}) {
    const result = spawnSync(command, args, { cwd: root, encoding: 'utf8', ...options });
    if (result.error) throw result.error;
    assert.equal(result.status, 0, `${command} failed:\n${result.stdout}${result.stderr}`);
}

function verifyCpp() {
    const wingetGpp = 'C:/Users/Sejune/AppData/Local/Microsoft/WinGet/Packages/' +
        'BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe/mingw64/bin/g++.exe';
    const compiler = process.env.CXX || (existsSync(wingetGpp) ? wingetGpp : 'g++');
    const dir = mkdtempSync(join(tmpdir(), 'ep-verify-'));
    const exe = join(dir, process.platform === 'win32' ? 'protocol.exe' : 'protocol');
    try {
        run(compiler, ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-pedantic', '-I.',
            '-static', '-x', 'c++', '-', '-o', exe], {
            input: readFileSync(join(root, 'tests', 'test_charset_and_protocol.cpp'), 'utf8'),
        });
        run(exe, []);
    } finally {
        if (existsSync(exe)) unlinkSync(exe);
        rmdirSync(dir);
    }
}

for (const path of files) assert.ok(existsSync(join(mod, path)), `Missing required file: ${path}`);
for (const entry of readdirSync(mod, { recursive: true, withFileTypes: true })) {
    if (!entry.isFile()) continue;
    const path = join(entry.parentPath, entry.name);
    assert.doesNotMatch(entry.name, /\.(dll|exe)$/i, `${path}: no native binaries in Workshop mod`);
    if (/\.(txt|gui|gfx|mod)$/.test(entry.name)) checkBraces(readFileSync(path, 'utf8'), path);
    if (/^ep_.*_paper\.dds$/.test(entry.name)) verifyPaperSprite(path);
    if (/\.yml$/.test(entry.name)) {
        const lang = langs.find((item) => entry.name.endsWith(`_l_${item}.yml`));
        assert.ok(lang, `${path}: unexpected localization language`);
        verifyLocalisation(path, lang);
    }
}

const iface = read('interface/ep_sync_receiver.gui');
const gui = read('common/scripted_guis/ep_sync_receiver.txt');
assert.throws(() => verifyOverlay('containerWindowType = # comment\n { alwaystransparent = yes }'),
    /invalid on containerWindowType/);
verifyOverlay(read('interface/ep_overlay.gui'));
assert.match(read('common/on_actions/ep_on_actions.txt'),
    /\bon_startup\s*=\s*\{\s*effect\s*=\s*\{\s*random_country\s*=\s*\{\s*ep_init_charset_array\s*=\s*yes\b/);
for (const command of ['begin_tx', 'fire_country_event', 'fire_news_event']) {
    assert.match(gui, new RegExp(`\\bep_cmd_${command}_click\\s*=\\s*\\{\\s*ep_init_charset_array\\s*=\\s*yes\\b`),
        `${command} must initialize the charset before use on existing saves`);
}
assert.deepEqual(Array.from(iface.matchAll(/\bname = "(ep_(?:d\d+|cmd_\w+))"/g), (m) => m[1]), buttonNames);
assert.deepEqual(Array.from(gui.matchAll(/\b(ep_(?:d\d+|cmd_\w+))_click = \{/g), (m) => m[1]), buttonNames);
for (let i = 0; i < 68; ++i) {
    assert.match(gui, new RegExp(`${buttonNames[i]}_click = \\{\\s*set_temp_variable = \\{ temp_digit = ${i} \\}\\s*ep_push_digit = yes`));
}

const effects = read('common/scripted_effects/ep_generated_effects.txt');
assert.doesNotMatch(effects, /\bmeta_effect\b/);
const tokenIds = (source, pattern) => Array.from(source.matchAll(pattern), (m) => Number(m[1]));
const ids = tokenIds(read('common/ideas/ep_charset_tokens.txt'), /\bep_c_(\d+) = \{\}/g);
assert.ok(ids.length >= 3890 && ids.length <= 4624, `Invalid charset size: ${ids.length}`);
assert.deepEqual(ids, Array.from({ length: ids.length }, (_, i) => i));
assert.deepEqual(read('common/synchronized_dynamic_tokens/ep_charset_tokens.txt').replace(/\r?\n$/, '').split(/\r?\n/),
    ids.map((id) => `ep_c_${String(id).padStart(4, '0')}`), 'Synchronized charset tokens must match the idea table');
assert.deepEqual(tokenIds(effects, /add_to_array = \{ global\.ep_charset = token:ep_c_(\d+) \}/g), ids);

for (const lang of langs) {
    const charset = verifyLocalisation(join(mod, `localisation/${lang}/ep_charset_l_${lang}.yml`), lang);
    assert.deepEqual(tokenIds(charset, /^ ep_c_(\d+):0 /gm), ids);
    for (const [id, value] of [[0, ''], [1, '\\n'], [2, '\u00a7R'], [7, '\u00a7!'],
        [10, '\\"'], [67, '\uFF3B'], [68, '\\\\'], [69, '\uFF3D'],
        [12, '\uFF04'], [135, '\uFF5C'], [136, '\u554A'], [3755, '\u4E2D']]) {
        assert.ok(charset.includes(` ep_c_${String(id).padStart(4, '0')}:0 "${value}"\n`),
            `${lang}: invalid localization for token ${id}`);
    }
    const slots = verifyLocalisation(join(mod, `localisation/${lang}/ep_slots_l_${lang}.yml`), lang);
    for (const [key, name, count] of fields) {
        const refs = Array.from({ length: count }, (_, i) => `[?global.ep_a_${key}_${i}.GetTokenLocalizedKey]`);
        assert.ok(slots.includes(` ep_active_${name}:0 "${refs.join('')}"\n`), `${lang}: wrong ${name} slots`);
        for (let i = 0; i < count; ++i) {
            assert.ok(effects.includes(`set_variable = { global.ep_stg_${key}_${i} = temp_tok }`));
            assert.ok(effects.includes(`set_variable = { global.ep_a_${key}_${i} = global.ep_stg_${key}_${i} }`));
        }
    }
}

verifyCpp();
console.log(`Verified ${ids.length} charset entries, ${buttonNames.length} named buttons, both localizations, and C++17 tests.`);
