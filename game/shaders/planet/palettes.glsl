#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green)
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb)
#define FITS_PALETTE(id, grass, moss, soil, gravel, rock, snow) case id: return vec3(grass, moss, soil);
vec3 groundPalette(int id) {
    switch (id) {
#include "../../src/world/TerrainPalettes.inc"
    default: return vec3(3.0, 4.0, 14.0);
    }
}
#undef FITS_PALETTE
#define FITS_PALETTE(id, grass, moss, soil, gravel, rock, snow) case id: return vec2(rock, snow);
vec2 rockSnowPalette(int id) {
    switch (id) {
#include "../../src/world/TerrainPalettes.inc"
    default: return vec2(25.0, 35.0);
    }
}
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_PALETTE
