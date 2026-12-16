#define FITS_BIOME_INLINE
#define FITS_BIOME_DEFAULT(value)
#define FITS_BIOME_OUT out
#include "../src/world/BiomeModel.inc"
#undef FITS_BIOME_INLINE
#undef FITS_BIOME_DEFAULT
#undef FITS_BIOME_OUT

const vec3 biomeTints[25] = vec3[](
#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green)
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb) vec3(r, g, b),
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "../src/world/BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE
vec3(1));

vec3 biomeTint(float id) { return biomeTints[clamp(int(id + 0.5), 0, 23)]; }

const vec3 biomeMapColors[25] = vec3[](
#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green)
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb) vec3(mr, mg, mb),
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "../src/world/BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE
vec3(1));

vec3 biomeMapColor(float id) { return biomeMapColors[clamp(int(id + 0.5), 0, 23)]; }

const vec3 biomeSurfaceParams[25] = vec3[](
#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green) vec3(soil, green, trees),
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb)
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "../src/world/BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE
vec3(1));

void resolveCatalogBiome(vec4 environment, vec4 provinces, float carbonate, float wetness, float elevation,
    out vec3 selection, out vec3 surface) {
    BiomeDrivers d;
    d.temperature = environment.x;
    d.moisture = environment.y;
    d.rugged = environment.z;
    d.shore = environment.w;
    d.elevation = elevation;
    d.spireProvince = provinces.x;
    d.ashProvince = provinces.y;
    d.redProvince = provinces.z;
    d.mirrorProvince = provinces.w;
    d.carbonate = carbonate;
    d.wetness = wetness;
    float weights[24];
    biomeWeights(d, weights);
    if (d.elevation < -16.0 && d.shore < 0.2) {
        selection = vec3(9, 9, 1);
        surface = vec3(1, 0, 0);
        return;
    }
    int first = 8, second = 8;
    float best = -1.0, next = -1.0, third = 0.0;
    surface = vec3(0);
    for (int i = 0; i < 24; ++i) {
        if (i == 11) continue;
        float score = weights[i];
        surface += biomeSurfaceParams[i] * score;
        if (score > best) { third = next; next = best; best = score; second = first; first = i; }
        else if (score > next) { third = next; next = score; second = i; }
        else third = max(third, score);
    }
    selection = vec3(float(first), float(second), biomePairShare(best, next, max(third, 0.0)));
}
