// 将作者发布的 Knight.glb 转成引擎可直接加载的 glTF（外置图集），只保留移动片段。
// 用法：node Sandbox/tools/prepare-kaykit-knight.cjs <Knight.glb>
const fs = require('node:fs');
const path = require('node:path');
const source = fs.readFileSync(process.argv[2]);
const jsonLength = source.readUInt32LE(12);
const model = JSON.parse(source.toString('utf8', 20, 20 + jsonLength));
const landing = model.animations.find(a => a.name === 'Jump_Land');
const data = source.subarray(28 + jsonLength);
const dataChunks = [data];
let nextDataOffset = data.length;
const addFloatAccessor = (values, type, min, max) => {
    const bytes = Buffer.alloc(values.length * 4);
    values.forEach((value, i) => bytes.writeFloatLE(value, i * 4));
    const bufferView = model.bufferViews.push({ buffer: 0, byteOffset: nextDataOffset, byteLength: bytes.length }) - 1;
    dataChunks.push(bytes);
    nextDataOffset += bytes.length;
    const components = { SCALAR: 1, VEC3: 3, VEC4: 4 }[type];
    return model.accessors.push({ bufferView, componentType: 5126, count: values.length / components,
        type, min, max }) - 1;
};
const readFloatAccessor = (id) => {
    const a = model.accessors[id], view = model.bufferViews[a.bufferView];
    const components = { SCALAR: 1, VEC3: 3, VEC4: 4 }[a.type];
    if (a.componentType !== 5126 || view.byteStride || a.sparse)
        throw new Error('Unexpected landing track layout');
    const start = (view.byteOffset || 0) + (a.byteOffset || 0);
    return Array.from({ length: a.count * components }, (_, i) => data.readFloatLE(start + 4 * i));
};
const wanted = new Map([
    ['Idle', 'Idle'], ['Walking_A', 'Walk'], ['Running_A', 'Run'],
    ['Jump_Start', 'Jump'], ['Jump_Idle', 'Fall'],
]);
const accessory = /^(1H_|2H_|Badge_Shield|Rectangle_Shield|Round_Shield|Spike_Shield)/;
const meshMap = new Map();
const meshes = [];
for (const node of model.nodes) {
    node.children = node.children?.filter(i => !accessory.test(model.nodes[i].name));
    if (node.mesh === undefined) continue;
    if (accessory.test(node.name)) {
        delete node.mesh;
    } else {
        if (!meshMap.has(node.mesh)) {
            meshMap.set(node.mesh, meshes.length);
            meshes.push(model.meshes[node.mesh]);
        }
        node.mesh = meshMap.get(node.mesh);
    }
}
model.meshes = meshes;
model.animations = Array.from(wanted, ([name, renamed]) => {
    const clip = model.animations.find(a => a.name === name);
    if (!clip) throw new Error('Missing Knight motion: ' + name);
    return { ...clip, name: renamed };
});
// At frame 6 (0.20 s) the first boot reaches the floor in the source clip.
if (!landing) throw new Error('Missing Knight motion: Jump_Land');
function sliceLanding(name, first, last) {
    const time = Array.from({ length: last - first + 1 }, (_, i) => i / 30);
    const input = addFloatAccessor(time, 'SCALAR', [0], [Math.fround(time.at(-1))]);
    return { name, channels: landing.channels, samplers: landing.samplers.map(sampler => {
        const a = model.accessors[sampler.output];
        const stride = { VEC3: 3, VEC4: 4 }[a.type];
        const values = readFloatAccessor(sampler.output);
        const times = readFloatAccessor(sampler.input);
        if (sampler.interpolation !== 'LINEAR') throw new Error('Expected a linear landing track');
        let cropped;
        if (a.count === 2 && times[0] === 0 && Math.abs(times[1] - 20 / 30) < 1e-6)
        {
            const from = values.slice(0, stride), to = values.slice(stride);
            cropped = time.flatMap((_, i) => {
                const t = (first + i) / 20;
                if (stride !== 4) return from.map((v, c) => v + t * (to[c] - v));
                let dot = from.reduce((sum, v, c) => sum + v * to[c], 0);
                const sign = dot < 0 ? -1 : 1;
                dot = Math.min(1, Math.abs(dot));
                const angle = Math.acos(dot);
                const x = angle < 1e-5 ? 1 - t : Math.sin((1 - t) * angle) / Math.sin(angle);
                const y = angle < 1e-5 ? t : Math.sin(t * angle) / Math.sin(angle);
                const q = from.map((v, c) => x * v + y * to[c] * sign);
                return q.map(v => v / Math.hypot(...q));
            });
        }
        else if (a.count === 21 && times.every((t, i) => Math.abs(t - i / 30) < 1e-6))
            cropped = values.slice(first * stride, (last + 1) * stride);
        else
            throw new Error('Unexpected Knight landing key times');
        return { input, output: addFloatAccessor(cropped, a.type), interpolation: 'LINEAR' };
    }) };
}
model.animations.push(sliceLanding('LandPrepare', 0, 6), sliceLanding('Land', 6, 20));
const expandedData = Buffer.concat(dataChunks);

const dir = path.resolve(__dirname, '../assets/models/kaykit-knight');
fs.mkdirSync(dir, {recursive: true});
const atlas = model.bufferViews[model.images[0].bufferView];
fs.writeFileSync(path.join(dir, 'knight.png'), data.subarray(atlas.byteOffset, atlas.byteOffset + atlas.byteLength));
model.images = [{ uri: 'knight.png' }];

const chunks = [], views = [], accessors = [], remapped = new Map();
let length = 0;
const remap = (id) => {
    if (remapped.has(id)) return remapped.get(id);
    const a = model.accessors[id];
    const { byteOffset = 0, byteLength, ...properties } = model.bufferViews[a.bufferView];
    const padding = (4 - length % 4) % 4;
    if (padding) chunks.push(Buffer.alloc(padding));
    length += padding;
    const view = views.push({ ...properties, byteOffset: length, byteLength }) - 1;
    chunks.push(expandedData.subarray(byteOffset, byteOffset + byteLength));
    length += byteLength;
    const index = accessors.push({ ...a, bufferView: view }) - 1;
    remapped.set(id, index);
    return index;
};
for (const mesh of model.meshes) {
    for (const primitive of mesh.primitives) {
        primitive.indices = remap(primitive.indices);
        for (const field in primitive.attributes) primitive.attributes[field] = remap(primitive.attributes[field]);
    }
}
for (const skin of model.skins) skin.inverseBindMatrices = remap(skin.inverseBindMatrices);
for (const clip of model.animations) {
    for (const sampler of clip.samplers) {
        sampler.input = remap(sampler.input);
        sampler.output = remap(sampler.output);
    }
}
model.accessors = accessors;
model.bufferViews = views;
model.buffers = [{ uri: 'knight.bin', byteLength: length }];
fs.writeFileSync(path.join(dir, 'knight.gltf'), JSON.stringify(model) + '\n');
fs.writeFileSync(path.join(dir, 'knight.bin'), Buffer.concat(chunks));
