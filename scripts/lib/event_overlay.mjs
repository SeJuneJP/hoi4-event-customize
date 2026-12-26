// Positions are local to the centered country/news windows in vanilla eventwindow.gui.
const layouts = [
    {
        kind: 'country', mode: 1, width: 581, height: 427,
        title: { x: 14, y: 70, width: 551, height: 32, paper: 0xe3d5b5 },
        desc: { x: 31, y: 121, width: 512, height: 96, paper: 0xe5d8bb },
        options: { x: 215, y: 220 },
    },
    {
        kind: 'news', mode: 2, width: 528, height: 595,
        title: { x: 12, y: 260, width: 490, height: 32, paper: 0xe5d8ba },
        desc: { x: 39, y: 291, width: 460, height: 100, paper: 0xe5d8ba },
        // The live news options move below the copy rather than the raw bottom slot's origin.
        options: { x: 80, y: 400 },
    },
];

const pos = (x, y) => `position = { x = ${x} y = ${y} }`;
const size = (width, height) => `size = { width = ${width} height = ${height} }`;
const block = (name, lines) => `${name} = {\n${lines.map((line) =>
    line.split('\n').map((part) => `    ${part}`).join('\n')).join('\n')}\n}`;

// Pad the opaque DXT1 sprites to whole blocks without changing the text boxes.
function paperSprite(textWidth, textHeight, rgb) {
    const width = Math.ceil(textWidth / 4) * 4;
    const height = Math.ceil(textHeight / 4) * 4;
    const pixels = width * height / 2;
    const image = Buffer.alloc(128 + pixels);
    image.write('DDS ');
    image.writeUInt32LE(124, 4);
    image.writeUInt32LE(0x81007, 8);
    image.writeUInt32LE(height, 12);
    image.writeUInt32LE(width, 16);
    image.writeUInt32LE(pixels, 20);
    image.writeUInt32LE(32, 76);
    image.writeUInt32LE(4, 80);
    image.write('DXT1', 84);
    image.writeUInt32LE(0x1000, 108);
    const color = ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f);
    for (let offset = 128; offset < image.length; offset += 8) image.writeUInt16LE(color, offset);
    return image;
}

export function overlayFiles(fields) {
    const files = {};
    const sprites = [];
    const windows = [];
    const guis = [];
    for (const layout of layouts) {
        const name = `ep_${layout.kind}_event_overlay`;
        const triggers = [];
        const elements = [];
        fields.forEach(({ key, loc }, i) => {
            const isOption = i >= 2;
            const rect = isOption ? {
                x: layout.options.x, y: layout.options.y + (i - 2) * 47, width: 300, height: 40,
            } : layout[loc];
            let sprite = 'GFX_event_option_entry';
            if (!isOption) {
                sprite = `GFX_ep_${layout.kind}_${loc}_paper`;
                const texture = `gfx/interface/ep_${layout.kind}_${loc}_paper.dds`;
                files[texture] = paperSprite(rect.width, rect.height, rect.paper);
                sprites.push(block('spriteType', [`name = "${sprite}"`, `texturefile = "${texture}"`, 'alwaystransparent = yes']));
            }
            const visibility = `check_variable = { global.ep_a_has_${key} = 1 }`;
            triggers.push(`${loc}_bg_visible = { ${visibility} }`, `${loc}_text_visible = { ${visibility} }`);
            elements.push(block('iconType', [
                `name = "${loc}_bg"`, pos(rect.x, rect.y), `spriteType = "${sprite}"`, 'alwaystransparent = yes',
            ]));
            elements.push(block('instantTextBoxType', [
                `name = "${loc}_text"`, pos(rect.x + (isOption ? 5 : 0), rect.y),
                `font = "${isOption ? 'hoi_20bs' : loc === 'title' ? 'hoi4_typewriter22' : 'hoi4_typewriter16'}"`,
                `text = "ep_active_${loc}"`, `maxWidth = ${isOption ? 340 : rect.width}`,
                `maxHeight = ${rect.height}`, 'borderSize = { x = 0 y = 0 }',
                `format = ${loc === 'desc' ? 'left' : 'centre'}`,
                ...(isOption ? ['vertical_alignment = center'] : []), 'alwaystransparent = yes',
            ]));
        });
        windows.push(block('containerWindowType', [
            `name = "${name}_window"`, 'Orientation = CENTER', pos(-282, -310),
            size(layout.width, layout.height), 'clipping = no', 'alwaystransparent = yes', ...elements,
        ]));
        guis.push(block(name, [
            'context_type = player_context', `window_name = "${name}_window"`,
            block('visible', [`check_variable = { global.ep_overlay_mode = ${layout.mode} }`, 'ep_is_target_player = yes']),
            'dirty = global.ep_ui_dirty', block('triggers', triggers),
        ]));
    }
    return {
        ...files,
        'interface/ep_overlay.gfx': block('spriteTypes', sprites),
        'interface/ep_overlay.gui': block('guiTypes', windows),
        'common/scripted_guis/ep_event_overlay.txt': block('scripted_gui', guis),
    };
}
