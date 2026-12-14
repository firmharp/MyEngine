// Authoring tool for the built-in player: node Sandbox/tools/generate-player-model.cjs
// Builds a skinned humanoid and two in-place clips. The generated files are runtime assets;
// Node.js is only needed when editing/regenerating this model.
const fs = require('node:fs');
const path = require('node:path');
const zlib = require('node:zlib');

const target = path.resolve(__dirname, '../assets/models/player');
const nodes = [{ name: 'PlayerRoot', children: [] }];
const global = [[0, 0, 0]];
const joints = [];
function joint(name, parent, x, y, z = 0) {
    const id = nodes.length;
    const position = [x, y, z];
    nodes.push({ name, translation: position.map((v, axis) => v - global[parent][axis]) });
    (nodes[parent].children ??= []).push(id);
    global.push(position);
    joints.push(id);
    return id;
}

const hips = joint('Hips', 0, 0, 0.91);
const spine = joint('Spine', hips, 0, 1.07);
const chest = joint('Chest', spine, 0, 1.32);
const head = joint('Head', chest, 0, 1.49);
const sides = [1, -1].map((sign) => {
    const suffix = sign === 1 ? 'Left' : 'Right';
    const arm = joint(suffix + 'UpperArm', chest, sign * 0.22, 1.385);
    const forearm = joint(suffix + 'Forearm', arm, sign * 0.298, 1.136, 0.008);
    const hand = joint(suffix + 'Hand', forearm, sign * 0.32, 0.926, -0.018);
    const thigh = joint(suffix + 'Thigh', hips, sign * 0.104, 0.91);
    const shin = joint(suffix + 'Shin', thigh, sign * 0.108, 0.495, -0.012);
    const foot = joint(suffix + 'Foot', shin, sign * 0.109, 0.108, 0.015);
    return { sign, arm, forearm, hand, thigh, shin, foot };
});

const swatches = [
    [41, 48, 61], [21, 29, 41], [28, 111, 102], [37, 148, 132],
    [188, 130, 94], [40, 32, 34], [235, 238, 222], [27, 26, 31],
    [97, 123, 111], [224, 159, 65], [58, 72, 83], [17, 23, 32],
    [148, 83, 66], [142, 176, 157], [48, 99, 92], [88, 64, 62],
];
const positions = [], uvs = [], jointIds = [], weights = [], indices = [];
const rings = (rows, color, segments = 12) => {
    // Row: [height, X, Z, radiusX, radiusZ, jointA, jointB?, jointB weight?].
    // Adjacent rows bridge the elbow/knee with continuously blended skin weights.
    const vertex = (p, row, u, v) => {
        const index = positions.length / 3;
        const [, , , , , a, b = a, blend = 0] = row;
        positions.push(...p);
        jointIds.push(a - 1, b - 1, 0, 0);
        weights.push(1 - blend, blend, 0, 0);
        uvs.push((color % 4 + 0.25 + u * 0.5) / 4, (Math.floor(color / 4) + 0.25 + v * 0.5) / 4);
        return index;
    };
    const base = positions.length / 3;
    rows.forEach((row, i) => {
        const [y, x, z, rx, rz] = row;
        for (let j = 0; j <= segments; ++j) {
            const angle = j % segments / segments * 2 * Math.PI;
            vertex([x + rx * Math.cos(angle), y, z + rz * Math.sin(angle)], row, j / segments, i / (rows.length - 1));
        }
    });
    for (let i = 1; i < rows.length; ++i) {
        const a = base + (i - 1) * (segments + 1), b = a + segments + 1;
        for (let j = 0; j < segments; ++j)
            indices.push(a + j, b + j, a + j + 1, a + j + 1, b + j, b + j + 1);
    }
    for (const upper of [false, true]) {
        const row = upper ? rows.at(-1) : rows[0];
        const [y, x, z] = row;
        const center = vertex([x, y, z], row, 0.5, upper ? 1 : 0);
        const start = upper ? base + (rows.length - 1) * (segments + 1) : base;
        for (let j = 0; j < segments; ++j)
            indices.push(center, start + j + (upper ? 1 : 0), start + j + (upper ? 0 : 1));
    }
};

const blob = (x, y, z, rx, ry, rz, bone, color, segments = 10) => {
    rings([-0.995, -0.72, -0.25, 0.25, 0.72, 0.995].map((v) => {
        const r = Math.sqrt(1 - v * v);
        return [y + ry * v, x, z, rx * r, rz * r, bone];
    }), color, segments);
};

// Pelvis, jacket, trim, neck, and a faceted head with a visible front (-Z).
rings([[0.835, 0, 0.003, 0.136, 0.082, hips], [0.89, 0, 0.007, 0.184, 0.102, hips],
    [1.00, 0, 0, 0.166, 0.094, hips]], 0);
rings([[0.973, 0, 0, 0.173, 0.099, hips], [1.018, 0, 0, 0.175, 0.104, hips, spine, 0.28]], 1);
rings([[1.017, 0, 0, 0.17, 0.097, hips, spine, 0.35], [1.108, 0, 0, 0.166, 0.101, spine],
    [1.26, 0, 0, 0.204, 0.115, spine, chest, 0.73], [1.376, 0, 0, 0.232, 0.105, chest],
    [1.44, 0, 0.008, 0.147, 0.074, chest]], 2, 16);
blob(0, 1.461, 0, 0.064, 0.069, 0.054, chest, 4);
blob(0, 1.618, 0, 0.109, 0.161, 0.101, head, 4, 16);
blob(0, 1.712, 0.021, 0.117, 0.0884, 0.098, head, 5, 16);
blob(0, 1.617, 0.070, 0.099, 0.115, 0.044, head, 5);
blob(0, 1.609, -0.095, 0.020, 0.030, 0.022, head, 4);
blob(0, 1.551, -0.082, 0.032, 0.006, 0.013, head, 12, 8);
blob(0, 0.994, -0.102, 0.037, 0.025, 0.015, hips, 9, 8);
blob(0, 1.275, 0.111, 0.138, 0.139, 0.052, chest, 14);

for (const { sign: s, arm, forearm, hand, thigh, shin, foot } of sides) {
    blob(s * 0.103, 1.613, 0, 0.017, 0.032, 0.026, head, 4);
    blob(s * 0.042, 1.641, -0.090, 0.023, 0.013, 0.008, head, 6, 8);
    blob(s * 0.042, 1.641, -0.097, 0.010, 0.012, 0.006, head, 7, 8);
    blob(s * 0.044, 1.666, -0.090, 0.026, 0.006, 0.006, head, 5, 8);
    blob(s * 0.116, 1.282, -0.101, 0.026, 0.107, 0.019, chest, 14);
    blob(s * 0.109, 1.274, -0.117, 0.016, 0.022, 0.009, chest, 9, 8);

    // Sleeve and forearm are one surface; glove follows the hand.
    rings([[0.925, s * 0.32, -0.018, 0.041, 0.041, forearm, hand, 0.55],
        [0.983, s * 0.312, -0.006, 0.049, 0.043, forearm],
        [1.098, s * 0.302, 0.011, 0.058, 0.058, forearm],
        [1.137, s * 0.298, 0.008, 0.059, 0.058, arm, forearm, 0.52],
        [1.178, s * 0.282, 0.006, 0.062, 0.06, arm, forearm, 0.15],
        [1.315, s * 0.244, 0, 0.076, 0.070, arm],
        [1.382, s * 0.218, 0, 0.068, 0.066, arm, chest, 0.25],
        [1.428, s * 0.225, 0, 0.039, 0.046, arm, chest, 0.4]], 3);
    blob(s * 0.321, 0.89, -0.015, 0.041, 0.073, 0.047, hand, 10);
    blob(s * 0.29, 0.9, -0.036, 0.020, 0.049, 0.023, hand, 10, 8);

    rings([[0.108, s * 0.109, 0.015, 0.054, 0.056, foot, shin, 0.51],
        [0.20, s * 0.109, 0.014, 0.057, 0.064, shin], [0.36, s * 0.109, 0.003, 0.075, 0.077, shin],
        [0.444, s * 0.108, -0.012, 0.075, 0.078, shin, thigh, 0.12],
        [0.496, s * 0.108, -0.013, 0.077, 0.080, shin, thigh, 0.50],
        [0.554, s * 0.106, -0.011, 0.081, 0.082, thigh, shin, 0.19],
        [0.74, s * 0.104, -0.001, 0.097, 0.098, thigh],
        [0.88, s * 0.104, 0.005, 0.104, 0.095, thigh, hips, 0.34],
        [0.939, s * 0.104, 0.003, 0.082, 0.084, thigh, hips, 0.6]], 0);
    rings([[0.000, s * 0.109, -0.035, 0.064, 0.106, foot],
        [0.022, s * 0.109, -0.035, 0.071, 0.112, foot]], 11);
    rings([[0.022, s * 0.109, -0.035, 0.070, 0.111, foot],
        [0.061, s * 0.109, -0.033, 0.069, 0.107, foot],
        [0.093, s * 0.109, -0.002, 0.061, 0.079, foot],
        [0.137, s * 0.109, 0.013, 0.056, 0.06, foot, shin, 0.68]], 10);
}

const meshNode = nodes.length;
nodes.push({ name: 'PlayerMesh', mesh: 0, skin: 0 });
nodes[0].children.push(meshNode);
const bufferViews = [], accessors = [], chunks = [];
let offset = 0;
const floats = (values) => {
    const buf = Buffer.alloc(values.length * 4);
    values.forEach((n, i) => buf.writeFloatLE(n, i * 4));
    return buf;
};
const ushorts = (values) => {
    const buf = Buffer.alloc(values.length * 2);
    values.forEach((n, i) => buf.writeUInt16LE(n, i * 2));
    return buf;
};
function accessor(data, count, type, { componentType = 5126, target, min, max } = {}) {
    const padding = (4 - offset % 4) % 4;
    if (padding) chunks.push(Buffer.alloc(padding));
    offset += padding;
    bufferViews.push({ buffer: 0, byteOffset: offset, byteLength: data.length, target });
    chunks.push(data);
    offset += data.length;
    return accessors.push({ bufferView: bufferViews.length - 1, componentType, count, type, min, max }) - 1;
}
const bounds = (fn) => [0, 1, 2].map((axis) => fn(...positions.filter((_, i) => i % 3 === axis)));
const vertexCount = positions.length / 3;
const primitive = {
    attributes: {
        POSITION: accessor(floats(positions), vertexCount, 'VEC3', { target: 34962, min: bounds(Math.min), max: bounds(Math.max) }),
        TEXCOORD_0: accessor(floats(uvs), vertexCount, 'VEC2', { target: 34962 }),
        JOINTS_0: accessor(ushorts(jointIds), vertexCount, 'VEC4', { componentType: 5123, target: 34962 }),
        WEIGHTS_0: accessor(floats(weights), vertexCount, 'VEC4', { target: 34962 }),
    },
    indices: accessor(ushorts(indices), indices.length, 'SCALAR', { componentType: 5123, target: 34963 }),
    material: 0,
};
const inverseBindMatrices = accessor(floats(joints.flatMap((j) => [
    1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, ...global[j].map((n) => -n), 1,
])), joints.length, 'MAT4');

const radians = Math.PI / 180;
const rotation = (axis, degrees) => {
    const theta = degrees * radians * 0.5;
    const q = [0, 0, 0, Math.cos(theta)];
    q[axis] = Math.sin(theta);
    return q;
};
function makeClip(name, duration, tracks) {
    const count = 17;
    const time = accessor(floats(Array.from({ length: count }, (_, i) => duration * i / (count - 1))),
        count, 'SCALAR', { min: [0], max: [Math.fround(duration)] });
    const samplers = [], channels = [];
    for (const [node, animatedPath, sample] of tracks) {
        const output = accessor(floats(Array.from({ length: count }, (_, i) =>
            sample(2 * Math.PI * (i % (count - 1)) / (count - 1))).flat()), count,
        animatedPath === 'rotation' ? 'VEC4' : 'VEC3');
        channels.push({ sampler: samplers.length, target: { node, path: animatedPath } });
        samplers.push({ input: time, output, interpolation: 'LINEAR' });
    }
    return { name, samplers, channels };
}
const idle = makeClip('Idle', 2.6, [
    [chest, 'rotation', (t) => rotation(0, 1.6 * Math.sin(t))],
    [head, 'rotation', (t) => rotation(1, 4.0 * Math.sin(t - 0.3))],
    ...sides.flatMap(({ sign, arm, forearm }) => [
        [arm, 'rotation', (t) => rotation(2, sign * (2.5 + 1.4 * Math.sin(t)))],
        [forearm, 'rotation', (t) => rotation(0, 5.0 + 2.3 * Math.sin(t + sign * 0.45))],
    ]),
]);
const gait = (sign, t) => {
    const phase = t + (sign === 1 ? 0 : Math.PI);
    const swing = Math.max(0, -Math.sin(phase));
    const stride = Math.cos(phase);
    return {
        arm: -29 * stride,
        forearm: 17 + 15 * Math.max(0, -stride),
        thigh: 35 * stride,
        shin: -8 - 51 * swing ** 1.5,
        foot: -12 * stride + 22 * swing,
    };
};
function walkHipHeight(t) {
    // Bake a vertical pelvis correction into the clip: one boot meets the floor
    // at each keyframe. Use the same leg angles as the rotation tracks.
    const vertical = (y, z, degrees) => y * Math.cos(degrees * radians) - z * Math.sin(degrees * radians);
    const lowestSole = Math.min(...sides.map(({ sign, thigh, shin, foot }) => {
        const angle = gait(sign, t);
        const shinAngle = angle.thigh + angle.shin;
        const soleAngle = shinAngle + angle.foot;
        const kneeHeight = global[thigh][1] + vertical(nodes[shin].translation[1], nodes[shin].translation[2], angle.thigh);
        const ankleHeight = kneeHeight + vertical(nodes[foot].translation[1], nodes[foot].translation[2], shinAngle);
        return ankleHeight + Math.min(...[-0.035 - 0.106, -0.035 + 0.106].map((z) =>
            vertical(-global[foot][1], z - global[foot][2], soleAngle)));
    }));
    return [0, global[hips][1] - lowestSole + 0.005, 0];
}
const walk = makeClip('Walk', 0.82, [
    [hips, 'translation', walkHipHeight],
    [hips, 'rotation', (t) => rotation(1, 4.5 * Math.cos(t))],
    [spine, 'rotation', () => rotation(0, -5.5)],
    [chest, 'rotation', (t) => rotation(1, -9 * Math.cos(t))],
    [head, 'rotation', (t) => rotation(1, 2.7 * Math.cos(t))],
    ...sides.flatMap((side) => ['arm', 'forearm', 'thigh', 'shin', 'foot'].map((name) =>
        [side[name], 'rotation', (t) => rotation(0, gait(side.sign, t)[name])])),
]);

// Tiny external PNG palette (the engine currently does not support embedded glTF images).
function pngChunk(name, data) {
    const payload = Buffer.concat([Buffer.from(name), data]);
    let crc = 0xffffffff;
    for (const byte of payload) {
        crc ^= byte;
        for (let bit = 0; bit < 8; ++bit) crc = (crc >>> 1) ^ ((crc & 1) * 0xedb88320);
    }
    const out = Buffer.alloc(payload.length + 8);
    out.writeUInt32BE(data.length, 0);
    payload.copy(out, 4);
    out.writeUInt32BE((crc ^ 0xffffffff) >>> 0, out.length - 4);
    return out;
}
const size = 128, stride = size * 3 + 1;
const image = Buffer.alloc(size * stride);
for (let y = 0; y < size; ++y) {
    for (let x = 0; x < size; ++x) {
        const color = swatches[(y >> 5) * 4 + (x >> 5)];
        image.set(color, y * stride + 1 + x * 3);
    }
}
const header = Buffer.alloc(13);
header.writeUInt32BE(size, 0);
header.writeUInt32BE(size, 4);
header[8] = 8;
header[9] = 2;
const palette = Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), pngChunk('IHDR', header),
    pngChunk('IDAT', zlib.deflateSync(image)), pngChunk('IEND', Buffer.alloc(0))]);

const model = {
    asset: { version: '2.0', generator: 'MyEngine humanoid authoring tool' },
    scene: 0, scenes: [{ nodes: [0] }], nodes,
    meshes: [{ name: 'Humanoid', primitives: [primitive] }],
    skins: [{ joints, inverseBindMatrices }], animations: [idle, walk],
    materials: [{ name: 'Player palette', pbrMetallicRoughness: { baseColorTexture: { index: 0 }, metallicFactor: 0 } }],
    textures: [{ source: 0 }], images: [{ uri: 'player-palette.png' }],
    buffers: [{ uri: 'player.bin', byteLength: offset }], bufferViews, accessors,
};
fs.mkdirSync(target, { recursive: true });
// Keep each top-level array item on its own line so the generated glTF is inspectable.
fs.writeFileSync(path.join(target, 'player.gltf'), '{\n' + Object.entries(model).map(([key, value]) =>
    '  ' + JSON.stringify(key) + ': ' + (Array.isArray(value) ? '[\n    ' + value.map((item) => JSON.stringify(item)).join(',\n    ') + '\n  ]'
        : JSON.stringify(value))).join(',\n') + '\n}\n');
fs.writeFileSync(path.join(target, 'player.bin'), Buffer.concat(chunks));
fs.writeFileSync(path.join(target, 'player-palette.png'), palette);
