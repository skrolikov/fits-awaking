struct ForestPattern {
    float canopy;
    float understory;
    float litter;
};

FITS_FOREST_INLINE float forestClamp(float x, float low, float high) {
    return x < low ? low : (x > high ? high : x);
}

FITS_FOREST_INLINE float forestSmooth(float low, float high, float x) {
    float t = forestClamp((x - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

FITS_FOREST_INLINE ForestPattern forestPattern(float stand, float opening, float detail) {
    ForestPattern result;
    result.canopy = forestSmooth(-0.25f, 0.32f, stand) * (1.0f - 0.85f * forestSmooth(0.20f, 0.62f, opening));
    result.understory = result.canopy * (0.25f + 0.75f * forestSmooth(-0.20f, 0.45f, detail));
    result.litter = forestSmooth(0.15f, 0.78f, result.canopy);
    return result;
}

FITS_FOREST_INLINE float treeCrownSpread(int species, float variation) {
    float width = species == 0 || species == 2 ? 1.40f : (species == 3 ? 1.12f : (species == 6 ? 1.28f : 1.22f));
    return width * (0.94f + 0.12f * forestClamp(variation, 0.0f, 1.0f));
}
