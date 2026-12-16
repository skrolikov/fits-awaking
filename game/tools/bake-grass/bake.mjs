import fs from "fs";
import path from "path";

const root = path.resolve("Game/assets/models");
const outPath = path.resolve("Game/assets/grass/grass.pack");
const species = [
    ["kikuyu_grass_wiljearqx_ue_mid", "wiljearqx"],
    ["wild_grass_vlkhcbxia_ue_mid", "vlkhcbxia"],
    ["ribbon_grass_tbdpec3r_ue_mid", "tbdpec3r"],
    ["wild_grass_vczndjqja_ue_mid", "vczndjqja"],
    ["dry_grass_tbbqejqr_ue_mid", "tbbqejqr"],
];
const kVariants = 8;
const kLods = 3;

function rotate(q, v) {
    const x = q[0], y = q[1], z = q[2], w = q[3];
    const ix = w * v[0] + y * v[2] - z * v[1];
    const iy = w * v[1] + z * v[0] - x * v[2];
    const iz = w * v[2] + x * v[1] - y * v[0];
    const iw = -x * v[0] - y * v[1] - z * v[2];
    return [
        ix * w + iw * -x + iy * -z - iz * -y,
        iy * w + iw * -y + iz * -x - ix * -z,
        iz * w + iw * -z + ix * -y - iy * -x,
    ];
}

function readAccessor(gltf, bin, index) {
    const accessor = gltf.accessors[index];
    const view = gltf.bufferViews[accessor.bufferView];
    const start = (view.byteOffset || 0) + (accessor.byteOffset || 0);
    const comps = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4 }[accessor.type];
    const width = accessor.componentType === 5126 ? 4 : accessor.componentType === 5125 ? 4 : 2;
    const stride = view.byteStride || comps * width;
    const out = [];
    for (let i = 0; i < accessor.count; ++i) {
        const at = start + i * stride;
        for (let c = 0; c < comps; ++c) {
            if (accessor.componentType === 5126) out.push(bin.readFloatLE(at + c * 4));
            else if (accessor.componentType === 5125) out.push(bin.readUInt32LE(at + c * 4));
            else if (accessor.componentType === 5123) out.push(accessor.normalized ? bin.readUInt16LE(at + c * 2) / 65535 : bin.readUInt16LE(at + c * 2));
            else throw new Error(`Unsupported component ${accessor.componentType}`);
        }
    }
    return { count: accessor.count, comps, out };
}

function loadMesh(gltf, bin, mesh, node) {
    const prim = mesh.primitives[0];
    const pos = readAccessor(gltf, bin, prim.attributes.POSITION);
    const uv = readAccessor(gltf, bin, prim.attributes.TEXCOORD_0);
    const wind = prim.attributes._wind !== undefined ? readAccessor(gltf, bin, prim.attributes._wind) : null;
    const idx = readAccessor(gltf, bin, prim.indices);
    const scale = node.scale ? node.scale[0] : 1;
    const q = node.rotation || [0, 0, 0, 1];
    const vertices = [];
    let height = 0;
    let radius = 0;
    for (let i = 0; i < pos.count; ++i) {
        const p = rotate(q, [pos.out[i * 3], pos.out[i * 3 + 1], pos.out[i * 3 + 2]]).map((v) => v * scale);
        height = Math.max(height, p[1]);
        radius = Math.max(radius, Math.hypot(p[0], p[2]));
        const w = wind ? wind.out[i * wind.comps] : Math.max(0, Math.min(1, p[1] / 0.6));
        vertices.push({ p, uv: [uv.out[i * 2], uv.out[i * 2 + 1]], wind: w, n: [0, 0, 0] });
    }
    const indices = idx.out;
    for (let i = 0; i + 2 < indices.length; i += 3) {
        const a = vertices[indices[i]], b = vertices[indices[i + 1]], c = vertices[indices[i + 2]];
        const e1 = [b.p[0] - a.p[0], b.p[1] - a.p[1], b.p[2] - a.p[2]];
        const e2 = [c.p[0] - a.p[0], c.p[1] - a.p[1], c.p[2] - a.p[2]];
        const n = [e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]];
        for (const v of [a, b, c]) v.n = [v.n[0] + n[0], v.n[1] + n[1], v.n[2] + n[2]];
    }
    for (const v of vertices) {
        const len = Math.hypot(v.n[0], v.n[1], v.n[2]);
        v.n = len > 1e-8 ? v.n.map((c) => c / len) : [0, 1, 0];
    }
    return { vertices, indices, height, radius, tris: indices.length / 3, billboard: prim.material === 1, name: mesh.name };
}

const packed = [];
const table = [];
for (const [dir] of species) {
    const standard = path.join(root, dir, "standard");
    const gltfName = fs.readdirSync(standard).find((f) => f.endsWith(".gltf"));
    const gltf = JSON.parse(fs.readFileSync(path.join(standard, gltfName), "utf8"));
    const bin = fs.readFileSync(path.join(standard, gltf.buffers[0].uri));
    const byVariant = new Map();
    for (let n = 0; n < gltf.meshes.length; ++n) {
        const name = gltf.meshes[n].name;
        const letter = name.match(/Var([A-H])/);
        if (!letter) continue;
        const variant = letter[1].charCodeAt(0) - 65;
        const lodMatch = name.match(/LOD(\d+)/);
        const lod = lodMatch ? Number(lodMatch[1]) : 0;
        const mesh = loadMesh(gltf, bin, gltf.meshes[n], gltf.nodes[n]);
        mesh.lod = lod;
        if (!byVariant.has(variant)) byVariant.set(variant, []);
        byVariant.get(variant).push(mesh);
    }
    for (let variant = 0; variant < kVariants; ++variant) {
        const all = (byVariant.get(variant) || []).sort((a, b) => a.lod - b.lod);
        const geos = all.filter((m) => !m.billboard);
        const boards = all.filter((m) => m.billboard);
        const chosen = [null, null, null];
        if (geos.length) {
            chosen[0] = geos[geos.length - 1];
            for (const mesh of geos) if (mesh.tris <= 1800) { chosen[0] = mesh; break; }
            chosen[1] = geos[geos.length - 1];
            const start = geos.indexOf(chosen[0]);
            for (let i = start + 1; i < geos.length; ++i) {
                chosen[1] = geos[i];
                if (geos[i].tris <= 1400) break;
            }
        }
        chosen[2] = boards.length ? boards[boards.length - 1] : chosen[1];
        for (const mesh of chosen) {
            const vertexFirst = packed.reduce((sum, item) => sum + (item ? item.vertices.length : 0), 0);
            const indexFirst = packed.reduce((sum, item) => sum + (item ? item.indices.length : 0), 0);
            if (!mesh) {
                table.push({ vertexFirst, vertexCount: 0, indexFirst, indexCount: 0, radius: 0, height: 0 });
                packed.push(null);
                continue;
            }
            table.push({
                vertexFirst, vertexCount: mesh.vertices.length,
                indexFirst, indexCount: mesh.indices.length,
                radius: mesh.radius, height: mesh.height,
            });
            packed.push(mesh);
            console.log(`${dir} ${mesh.name} tris ${mesh.tris} h ${mesh.height.toFixed(2)} r ${mesh.radius.toFixed(2)} billboard ${mesh.billboard}`);
        }
    }
}

const vertices = [];
const indices = [];
for (const mesh of packed) {
    if (!mesh) continue;
    const base = vertices.length;
    for (const v of mesh.vertices) vertices.push(v);
    for (const index of mesh.indices) indices.push(base + index);
}
const header = 8 + 5 * 4 + table.length * (4 * 4 + 8);
const buffer = Buffer.alloc(header + vertices.length * 36 + indices.length * 4);
buffer.write("FITSGRS1", 0, "ascii");
let o = 8;
buffer.writeUInt32LE(species.length, o); o += 4;
buffer.writeUInt32LE(kVariants, o); o += 4;
buffer.writeUInt32LE(kLods, o); o += 4;
buffer.writeUInt32LE(vertices.length, o); o += 4;
buffer.writeUInt32LE(indices.length, o); o += 4;
for (const mesh of table) {
    buffer.writeUInt32LE(mesh.vertexFirst, o); o += 4;
    buffer.writeUInt32LE(mesh.vertexCount, o); o += 4;
    buffer.writeUInt32LE(mesh.indexFirst, o); o += 4;
    buffer.writeUInt32LE(mesh.indexCount, o); o += 4;
    buffer.writeFloatLE(mesh.radius, o); o += 4;
    buffer.writeFloatLE(mesh.height, o); o += 4;
}
for (const v of vertices) {
    for (const c of [...v.p, ...v.n, ...v.uv, v.wind]) {
        buffer.writeFloatLE(c, o);
        o += 4;
    }
}
for (const index of indices) {
    buffer.writeUInt32LE(index, o);
    o += 4;
}
fs.mkdirSync(path.dirname(outPath), { recursive: true });
fs.writeFileSync(outPath, buffer);
console.log(`wrote ${outPath} vertices ${vertices.length} indices ${indices.length} bytes ${buffer.length}`);
