import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import sharp from 'sharp';
import { Tree } from '../../git-assets/tree-generator/src/lib/tree.js';
import TreeOptions from '../../git-assets/tree-generator/src/lib/options.js';
import { SPECIES } from './presets.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(__dirname, '../..');
const outDir = path.join(root, 'assets', 'trees');
const texOut = path.join(outDir, 'textures');
const sourceTex = path.join(outDir, 'source');

function loadPreset(data) {
  const options = new TreeOptions();
  options.copy(data);
  return options;
}

const LOD_DETAILS = [
  {},
  { sectionStride: 2, segmentFactor: 0.7, leafStride: 2, leafScale: 1.2 },
  { sectionStride: 4, segmentFactor: 0.5, leafStride: 5, leafScale: 1.45, billboard: 'single' },
  { sectionStride: 8, segmentFactor: 0.38, leafStride: 12, leafScale: 1.8, billboard: 'single' },
  { sectionStride: 14, segmentFactor: 0.3, leafStride: 28, leafScale: 2.15, billboard: 'single' },
];

function appendMesh(verts, indices, buffers, part, scale, uvScaleY = 1) {
  const base = verts.length / 9;
  const count = buffers.verts.length / 3;
  for (let i = 0; i < count; ++i) {
    verts.push(
      buffers.verts[i * 3] * scale,
      buffers.verts[i * 3 + 1] * scale,
      buffers.verts[i * 3 + 2] * scale,
      buffers.normals[i * 3],
      buffers.normals[i * 3 + 1],
      buffers.normals[i * 3 + 2],
      buffers.uvs[i * 2],
      buffers.uvs[i * 2 + 1] * uvScaleY,
      part,
    );
  }
  for (const index of buffers.indices) indices.push(base + index);
}

function buildImpostor(height, radius) {
  const verts = [];
  const indices = [];
  const w = Math.max(radius * 0.9, height * 0.28);
  const h = height;
  const quads = [
    { ax: -w, az: 0, bx: w, bz: 0 },
    { ax: 0, az: -w, bx: 0, bz: w },
  ];
  for (const q of quads) {
    const base = verts.length / 9;
    const corners = [
      [q.ax, 0, q.az, 0, 1],
      [q.bx, 0, q.bz, 1, 1],
      [q.bx, h, q.bz, 1, 0],
      [q.ax, h, q.az, 0, 0],
    ];
    for (const [x, y, z, u, v] of corners) {
      verts.push(x, y, z, 0, 0, 1, u, v, 1);
    }
    indices.push(base, base + 1, base + 2, base, base + 2, base + 3);
  }
  return { verts, indices, radius: Math.hypot(w, h), height: h };
}

function meshBounds(verts) {
  let minY = Infinity, maxY = -Infinity, extent = 0;
  for (let i = 0; i < verts.length; i += 9) {
    const x = verts[i], y = verts[i + 1], z = verts[i + 2];
    minY = Math.min(minY, y);
    maxY = Math.max(maxY, y);
    extent = Math.max(extent, Math.hypot(x, z), Math.abs(y));
  }
  return { minY, maxY, height: Math.max(0.01, maxY - Math.min(0, minY)), radius: Math.max(0.05, extent) };
}

async function writeRgbaSized(src, dest, width, height, modulate) {
  let pipeline = sharp(src).resize(width, height, { fit: 'fill' }).ensureAlpha();
  if (modulate) pipeline = pipeline.modulate(modulate);
  const { data, info } = await pipeline.raw().toBuffer({ resolveWithObject: true });
  fs.writeFileSync(dest + '.rgba', data);
  await sharp(data, { raw: { width: info.width, height: info.height, channels: 4 } }).png().toFile(dest + '.png');
  return { width: info.width, height: info.height, path: path.basename(dest) + '.rgba' };
}

function writePack(entries, textures) {
  const chunks = [];
  const catalog = { version: 1, species: SPECIES.map((s) => s.name), variants: 6, lods: 6, textures, meshes: [] };
  const header = Buffer.alloc(64);
  header.write('FITSTREE', 0, 'ascii');
  header.writeUInt32LE(1, 8);
  header.writeUInt32LE(SPECIES.length, 12);
  header.writeUInt32LE(6, 16);
  header.writeUInt32LE(6, 20);
  header.writeUInt32LE(36, 24);
  header.writeUInt32LE(4, 28);
  header.writeUInt32LE(textures.length, 32);
  chunks.push(header);

  for (const tex of textures) {
    const rgba = fs.readFileSync(path.join(texOut, tex.file));
    const meta = Buffer.alloc(32);
    meta.writeUInt32LE(tex.width, 0);
    meta.writeUInt32LE(tex.height, 4);
    meta.writeUInt32LE(rgba.length, 8);
    meta.writeUInt32LE(tex.kind === 'bark' ? 0 : 1, 12);
    meta.writeUInt32LE(tex.species, 16);
    chunks.push(meta);
    chunks.push(rgba);
  }

  for (const entry of entries) {
    const vBytes = Buffer.from(new Float32Array(entry.verts).buffer);
    const iBytes = Buffer.from(new Uint32Array(entry.indices).buffer);
    const meta = Buffer.alloc(32);
    meta.writeUInt32LE(entry.species, 0);
    meta.writeUInt32LE(entry.variant, 4);
    meta.writeUInt32LE(entry.lod, 8);
    meta.writeUInt32LE(entry.verts.length / 9, 12);
    meta.writeUInt32LE(entry.indices.length, 16);
    meta.writeFloatLE(entry.radius, 20);
    meta.writeFloatLE(entry.height, 24);
    chunks.push(meta);
    chunks.push(vBytes);
    chunks.push(iBytes);
    catalog.meshes.push({
      species: entry.species,
      variant: entry.variant,
      lod: entry.lod,
      vertices: entry.verts.length / 9,
      indices: entry.indices.length,
      tris: entry.indices.length / 3,
      radius: entry.radius,
      height: entry.height,
    });
  }

  fs.writeFileSync(path.join(outDir, 'trees.pack'), Buffer.concat(chunks));
  fs.writeFileSync(path.join(outDir, 'catalog.json'), JSON.stringify(catalog, null, 2));
  return catalog;
}

fs.mkdirSync(texOut, { recursive: true });

const textures = [];
for (const species of SPECIES) {
  const barkSrc = path.join(sourceTex, species.barkFile);
  const leafSrc = path.join(sourceTex, species.leafFile);
  const barkInfo = await writeRgbaSized(barkSrc, path.join(texOut, `${species.name}_bark`), 1024, 1024);
  const leafInfo = await writeRgbaSized(leafSrc, path.join(texOut, `${species.name}_leaf`), 512, 512, species.leafModulate);
  textures.push({ species: species.id, kind: 'bark', file: barkInfo.path, width: barkInfo.width, height: barkInfo.height });
  textures.push({ species: species.id, kind: 'leaf', file: leafInfo.path, width: leafInfo.width, height: leafInfo.height });
}

const entries = [];
for (const species of SPECIES) {
  for (let variant = 0; variant < species.presets.length; ++variant) {
    const options = loadPreset(species.presets[variant]);
    const tree = new Tree(options);
    tree.options.bark.textured = false;
    tree.options.leaves.map = null;
    tree.generate();
    const barkV = 1 / (options.bark.textureScale?.y || 1);

    let normalize = 1;
    {
      const full = tree.createGeometry({});
      const pos = full.branches.attributes.position.array;
      let maxY = 0.01;
      for (let i = 1; i < pos.length; i += 3) maxY = Math.max(maxY, pos[i]);
      const leafPos = full.leaves.attributes.position?.array;
      if (leafPos) for (let i = 1; i < leafPos.length; i += 3) maxY = Math.max(maxY, leafPos[i]);
      normalize = 1 / maxY;
      full.branches.dispose();
      full.leaves.dispose();
    }

    for (let lod = 0; lod < 5; ++lod) {
      const geo = tree.createGeometry(LOD_DETAILS[lod]);
      const verts = [];
      const indices = [];
      const toBuffers = (geometry) => {
        const pos = geometry.getAttribute('position').array;
        const nrm = geometry.getAttribute('normal').array;
        const uv = geometry.getAttribute('uv').array;
        const idx = geometry.index.array;
        return {
          verts: Array.from(pos),
          normals: Array.from(nrm),
          uvs: Array.from(uv),
          indices: Array.from(idx),
        };
      };
      appendMesh(verts, indices, toBuffers(geo.branches), 0, normalize, barkV);
      appendMesh(verts, indices, toBuffers(geo.leaves), 1, normalize);
      geo.branches.dispose();
      geo.leaves.dispose();
      const bounds = meshBounds(verts);
      entries.push({ species: species.id, variant, lod, verts, indices, radius: bounds.radius, height: bounds.height });
      console.log(`${species.name} v${variant} lod${lod}: ${indices.length / 3 | 0} tris`);
    }

    const impostor = buildImpostor(1.0, 0.45);
    entries.push({ species: species.id, variant, lod: 5, ...impostor });
    console.log(`${species.name} v${variant} lod5: impostor`);
  }
}

const catalog = writePack(entries, textures);
const totalTris = catalog.meshes.reduce((sum, m) => sum + m.tris, 0);
console.log(`Wrote ${entries.length} meshes, ${totalTris} total tris -> ${outDir}`);
