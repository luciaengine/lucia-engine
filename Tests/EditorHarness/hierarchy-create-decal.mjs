// Run against a dedicated editor with a populated scene and the Hierarchy visible.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { ipc, PORT, sleep } from './lib/ipc.mjs';

const pid = process.env.GE_EDITOR_TEST_PID;
assert(pid && process.env.GE_EDITOR_DEBUG_PORT, 'Set GE_EDITOR_TEST_PID and GE_EDITOR_DEBUG_PORT');
async function call(method, params = {}) {
    const owner = execFileSync('lsof', ['-nP', '-a', '-p', pid, '-iTCP:' + PORT, '-sTCP:LISTEN', '-t'], { encoding: 'utf8' });
    assert.equal(owner.trim(), pid);
    const result = await ipc(method, params);
    assert(!result.error, method + ': ' + JSON.stringify(result.error));
    return result;
}

function nodes(root) {
    return [root, ...(root.ch ?? []).flatMap(nodes)];
}

const hierarchy = () => call('get_panel_tree', { panelId: 'Hierarchy', maxDepth: 15 });
const panel = await hierarchy();
const menu = await call('open_context_menu', { x: panel.x + panel.w / 2, y: panel.y + panel.h / 2 });
const entry = menu.items.find(item => item.path === 'Create/Decal Projector');
assert(entry?.enabled, 'Missing enabled Create/Decal Projector menu item');
assert.match(entry.icon, /decal-projector\.svg$/);
await call('invoke_menu_item', { commandId: entry.commandId });

let selected;
for (let frame = 0; frame < 60; ++frame) {
    selected = (await call('get_editor_state')).selectedEntity;
    if (selected?.name === 'Decal Projector') break;
    await sleep(50);
}
assert.equal(selected?.name, 'Decal Projector');
const components = async () => (await call('get_entity_components', { entityId: selected.id })).components;
const created = await components();
assert(created.DecalProjector, 'Expected a decal projector');
assert(nodes(await hierarchy()).some(node => node.cls?.includes('hierarchy-entity-decal-projector')
    && node.ch?.some(child => child.text === 'Decal Projector')));
await call('undo');
assert(!(await call('get_scene_hierarchy')).entities.some(entity => entity.id === selected.id));
await call('redo');
assert.deepEqual(await components(), created);
await call('undo');
console.log('Verified decal creation, menu and row icons, selection, undo and redo.');
