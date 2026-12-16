struct SurfaceCoverInput {
    float slope;
    float moisture;
    float temperature;
    float soilDepth;
    float rockHeight;
    float groundHeight;
    float rockRelief;
    float groundRelief;
    float erosion;
    float sediment;
    float vegetation;
    float shelter;
    float shore;
    float snow;
    float cavity;
    float filterWidth;
    float talus;
};

struct SurfaceCover {
    float grass;
    float moss;
    float soil;
    float gravel;
    float rock;
    float snow;
};

FITS_SURFACE_INLINE float surfaceClamp(float value, float low, float high) {
    return value < low ? low : (value > high ? high : value);
}

FITS_SURFACE_INLINE float surfaceSmooth(float low, float high, float value) {
    float t = surfaceClamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

FITS_SURFACE_INLINE float surfacePaletteShare(float best, float second, float third) {
    float firstWeight = surfaceClamp(best - third, 0.000001f, 1.0f);
    float secondWeight = surfaceClamp(second - third, 0.0f, 1.0f);
    return firstWeight / (firstWeight + secondWeight);
}

FITS_SURFACE_INLINE float surfaceSoilDepth(float slope, float landform, float moisture, float sediment, float erosion, float volcanic) {
    float retention = 1.0f - surfaceSmooth(0.04f, 0.30f, slope);
    float background = 0.04f + 0.80f * landform * landform + 0.12f * moisture;
    float deposited = surfaceClamp(sediment, 0.0f, 2.0f) * 0.35f;
    float stripped = 1.0f - surfaceSmooth(0.2f, 5.0f, erosion) * 0.65f;
    return (background * stripped * (1.0f - volcanic * 0.85f) + deposited) * retention;
}

FITS_SURFACE_INLINE float surfaceRegolithDepth(float depth, float slope, float concavity, float talus) {
    float crest = surfaceSmooth(0.05f, 0.75f, -concavity);
    float hollow = surfaceSmooth(0.05f, 0.75f, concavity);
    float retention = 1.0f - surfaceSmooth(0.04f, 0.30f, slope);
    return depth * (1.0f - crest * 0.55f) + retention * (hollow * 0.18f + surfaceClamp(talus, 0.0f, 1.0f) * 0.22f);
}

FITS_SURFACE_INLINE SurfaceCover evaluateSurfaceCover(SurfaceCoverInput data) {
    float slope = surfaceClamp(data.slope, 0.0f, 1.0f);
    float moisture = surfaceClamp(data.moisture, 0.0f, 1.0f);
    float retention = 1.0f - surfaceSmooth(0.04f, 0.30f, slope);
    float rock = (data.rockHeight - 0.5f) * data.rockRelief;
    float ground = (data.groundHeight - 0.5f) * data.groundRelief;
    float fill = data.soilDepth + ground - rock - (1.0f - retention) * data.rockRelief * 0.35f;
    float edge = 0.025f + surfaceClamp(data.filterWidth, 0.0f, data.rockRelief);
    float cover = surfaceSmooth(-edge, edge, fill) * surfaceSmooth(0.0f, 0.015f, data.soilDepth);
    float soilSupport = surfaceSmooth(0.04f, 0.18f, data.soilDepth);
    float waterSupport = surfaceSmooth(0.08f, 0.52f, moisture);
    float warmth = surfaceSmooth(-0.20f, 0.40f, data.temperature);
    float habitat = soilSupport < waterSupport ? soilSupport : waterSupport;
    habitat = habitat < warmth ? habitat : warmth;
    float greenery = habitat * surfaceClamp(data.vegetation, 0.0f, 1.0f)
        * (1.0f - surfaceSmooth(0.12f, 0.32f, slope));
    greenery *= 1.0f - surfaceClamp(data.shore, 0.0f, 1.0f) * 0.9f;
    greenery *= 1.0f - surfaceClamp(data.talus, 0.0f, 1.0f) * 0.65f;
    float moss = surfaceSmooth(0.55f, 0.90f, moisture) * surfaceClamp(data.shelter, 0.0f, 1.0f);
    float gravel = surfaceClamp(data.shore * 0.85f + data.talus * 0.85f + surfaceSmooth(0.04f, 0.24f, slope)
        * (0.2f + surfaceSmooth(0.2f, 4.0f, data.erosion) * 0.7f)
        * (1.0f - surfaceSmooth(0.05f, 0.5f, data.sediment)), 0.0f, 1.0f);
    float cavity = surfaceClamp(data.cavity, 0.0f, 1.0f);
    float snow = surfaceClamp(data.snow, 0.0f, 1.0f) * (1.0f - cavity);
    float exposed = 1.0f - snow - cavity;
    SurfaceCover result;
    result.rock = (1.0f - cover) * exposed + cavity;
    result.grass = cover * greenery * (1.0f - moss) * exposed;
    result.moss = cover * greenery * moss * exposed;
    result.soil = cover * (1.0f - greenery) * (1.0f - gravel) * exposed;
    result.gravel = cover * (1.0f - greenery) * gravel * exposed;
    result.snow = snow;
    return result;
}
