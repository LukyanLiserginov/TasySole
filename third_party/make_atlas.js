// Builds a 512x512 (8x8) texture atlas from assets/*.png (64x64 tiles).
// Usage: node scripts/make_atlas.js
const fs = require('fs');
const path = require('path');
const { PNG } = require('pngjs');

const ROOT = path.join(__dirname, '..', 'assets');
const TILE = 64;
const GRID = 8; // 512x512, fits up to 64 tiles

const folders = fs.readdirSync(ROOT, { withFileTypes: true })
  .filter(d => d.isDirectory())
  .sort((a, b) => a.name.localeCompare(b.name));

const entries = [];
for (const folder of folders) {
  const files = fs.readdirSync(path.join(ROOT, folder.name))
    .filter(f => f.toLowerCase().endsWith('.png'))
    .sort((a, b) => a.localeCompare(b, undefined, { numeric: true }));
  for (const file of files) {
    entries.push({ folder: folder.name, file, src: path.join(ROOT, folder.name, file) });
  }
}

if (entries.length > GRID * GRID) {
  console.error(`Too many tiles: ${entries.length} > ${GRID * GRID}`);
  process.exit(1);
}

const atlas = new PNG({ width: TILE * GRID, height: TILE * GRID });
const map = [];

for (let i = 0; i < entries.length; i++) {
  const e = entries[i];
  const tile = PNG.sync.read(fs.readFileSync(e.src));
  if (tile.width !== TILE || tile.height !== TILE) {
    console.error(`Unexpected size ${tile.width}x${tile.height} for ${e.src}`);
    process.exit(1);
  }
  const x = (i % GRID) * TILE;
  const y = Math.floor(i / GRID) * TILE;
  for (let yy = 0; yy < TILE; yy++) {
    for (let xx = 0; xx < TILE; xx++) {
      const si = (yy * tile.width + xx) * 4;
      const di = ((y + yy) * atlas.width + (x + xx)) * 4;
      atlas.data[di] = tile.data[si];
      atlas.data[di + 1] = tile.data[si + 1];
      atlas.data[di + 2] = tile.data[si + 2];
      atlas.data[di + 3] = tile.data[si + 3];
    }
  }
  map.push({
    name: `${e.folder}/${e.file}`,
    column: i % GRID,
    row: Math.floor(i / GRID),
    x, y,
    uv: { u0: x / (TILE * GRID), v0: y / (TILE * GRID), u1: (x + TILE) / (TILE * GRID), v1: (y + TILE) / (TILE * GRID) }
  });
}

const outPng = path.join(__dirname, '..', 'assets', 'atlas_512.png');
fs.writeFileSync(outPng, PNG.sync.write(atlas));

const outJson = path.join(__dirname, '..', 'assets', 'atlas_map.json');
fs.writeFileSync(outJson, JSON.stringify({
  size: TILE * GRID,
  tile: TILE,
  grid: GRID,
  count: map.length,
  tiles: map
}, null, 2));

console.log(`Wrote ${outPng} (${map.length} tiles, ${TILE * GRID}x${TILE * GRID})`);
console.log(`Wrote ${outJson}`);
