struct BiomeDrivers {
    float temperature FITS_BIOME_DEFAULT(0.5f);
    float moisture FITS_BIOME_DEFAULT(0.5f);
    float elevation FITS_BIOME_DEFAULT(0.0f);
    float rugged FITS_BIOME_DEFAULT(0.3f);
    float shore FITS_BIOME_DEFAULT(0.0f);
    float spireProvince FITS_BIOME_DEFAULT(0.0f);
    float ashProvince FITS_BIOME_DEFAULT(0.0f);
    float redProvince FITS_BIOME_DEFAULT(0.0f);
    float mirrorProvince FITS_BIOME_DEFAULT(0.0f);
    float carbonate FITS_BIOME_DEFAULT(0.0f);
    float wetness FITS_BIOME_DEFAULT(0.0f);
};

FITS_BIOME_INLINE float biomeClamp(float v, float low, float high) {
    return v < low ? low : (v > high ? high : v);
}

FITS_BIOME_INLINE float biomeSmooth(float low, float high, float value) {
    float t = biomeClamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

FITS_BIOME_INLINE float biomeBell(float value, float center, float width) {
    float x = (value - center) / width;
    float v = 1.0f / (1.0f + x * x);
    return v * v;
}

FITS_BIOME_INLINE float biomeCore(BiomeDrivers d, float t, float tw, float m, float mw, float r, float rw) {
    float v = biomeBell(d.temperature, t, tw) * biomeBell(d.moisture, m, mw) * biomeBell(d.rugged, r, rw);
    return v * v;
}

FITS_BIOME_INLINE void biomeWeights(BiomeDrivers d, FITS_BIOME_OUT float weights[24]) {
    for (int i = 0; i < 24; ++i) weights[i] = 0.0f;
    if (d.elevation < -16.0f && d.shore < 0.2f) return;
#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green) weights[id] = biomeCore(d, float(t), float(tw), float(m), float(mw), float(r), float(rw));
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb)
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE
    weights[0] *= biomeSmooth(0.35f, 0.70f, d.rugged) * (1.0f + 2.0f * biomeSmooth(900.0f, 2000.0f, d.elevation));
    weights[1] *= 8.0f * d.spireProvince * (1.0f - biomeSmooth(0.50f, 0.75f, d.rugged))
        * (1.0f - biomeSmooth(1600.0f, 2400.0f, d.elevation));
    weights[4] = 0.8f * biomeSmooth(0.20f, 0.65f, d.ashProvince) * biomeBell(d.moisture, 0.28f, 0.45f)
        * (0.30f + 0.70f * d.rugged);
    weights[6] *= (1.0f - biomeSmooth(0.12f, 0.38f, d.rugged))
        * (0.5f + 0.5f * biomeSmooth(0.80f, 0.98f, d.moisture));
    weights[7] *= 3.0f * d.redProvince * biomeSmooth(0.30f, 0.60f, d.rugged);
    weights[10] *= 4.0f * d.mirrorProvince * (1.0f - biomeSmooth(0.12f, 0.35f, d.rugged));
    weights[11] = 0.0f;
    weights[19] *= biomeSmooth(0.28f, 0.58f, d.rugged);
    weights[22] *= 3.0f * d.carbonate;
    weights[9] = weights[23] = 0.0f;
    float total = 0.0f;
    for (int i = 0; i < 24; ++i) total += weights[i];
    if (total < 1e-20f) { weights[8] = 1.0f; total = 1.0f; }
    float coast = biomeClamp(d.shore, 0.0f, 1.0f) * 0.88f;
    float marsh = biomeSmooth(0.45f, 0.80f, d.moisture) * biomeSmooth(0.10f, 0.50f, d.temperature)
        * (1.0f - biomeSmooth(0.10f, 0.35f, d.rugged));
    for (int i = 0; i < 24; ++i) weights[i] *= (1.0f - coast) / total;
    weights[9] = coast * (1.0f - marsh);
    weights[23] = coast * marsh;
}

FITS_BIOME_INLINE float biomePairShare(float first, float second, float third) {
    float a = first - third;
    float b = second - third;
    a = a > 1e-12f ? a : 1e-12f;
    b = b > 0.0f ? b : 0.0f;
    return a / (a + b);
}
