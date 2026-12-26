import { mkdir, readFile, writeFile } from 'node:fs/promises';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const args = process.argv.slice(2);
if (args.length && (args[0] !== '--output' || args.length !== 2)) {
  throw new Error('Usage: node scripts/embed_webui.mjs [--output path]');
}
const out = args[1] ? resolve(args[1]) : resolve(root, 'controller/src/embedded_webui.hpp');
let header = '#pragma once\n#include <string_view>\n\nnamespace prank::web {\n';
for (const [name, path] of Object.entries({
  index: 'webui/index.html', style: 'webui/style.css', app: 'webui/app.js',
  qr: 'webui/qrcode.js', presets: 'presets/demo_pranks.json',
})) {
  const data = await readFile(resolve(root, path));
  // Split literals to stay within compiler limits without changing the asset bytes.
  header += `inline constexpr char ${name}_data[] =\n`;
  for (let i = 0; i < data.length; i += 96) {
    header += `"${Array.from(data.subarray(i, i + 96), b => `\\x${b.toString(16).padStart(2, '0')}`).join('')}"\n`;
  }
  header += `;\ninline constexpr std::string_view ${name}{${name}_data, sizeof(${name}_data) - 1};\n`;
}
header += '}\n';
await mkdir(dirname(out), { recursive: true });
await writeFile(out, header);
console.log(`Embedded Web UI: ${out}`);
