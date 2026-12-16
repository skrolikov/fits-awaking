struct RockStructure {
    FITS_ROCK_REAL relief;
    FITS_ROCK_REAL joint;
    FITS_ROCK_REAL bed;
};

FITS_ROCK_INLINE FITS_ROCK_REAL rockSmooth(FITS_ROCK_REAL low, FITS_ROCK_REAL high, FITS_ROCK_REAL value) {
    FITS_ROCK_REAL t = (value - low) / (high - low);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

FITS_ROCK_INLINE FITS_ROCK_REAL rockFract(FITS_ROCK_REAL value) {
    return value - FITS_ROCK_FLOOR(value);
}

FITS_ROCK_INLINE RockStructure rockStructure(FITS_ROCK_REAL x, FITS_ROCK_REAL y, FITS_ROCK_REAL z,
    FITS_ROCK_REAL elevation, FITS_ROCK_REAL sedimentary, FITS_ROCK_REAL hardness, FITS_ROCK_REAL seedPhase) {
    FITS_ROCK_REAL spacing = 52.0f - 24.0f * sedimentary;
    FITS_ROCK_REAL bed = rockFract((elevation + x * 0.16f + z * 0.07f) / spacing + seedPhase);
    FITS_ROCK_REAL ledge = rockSmooth(0.34f, 0.58f, bed) - bed;
    FITS_ROCK_REAL first = rockFract((x + z * 0.21f + y * 0.09f) / 94.0f + seedPhase + 0.5f) - 0.5f;
    FITS_ROCK_REAL second = rockFract((z - x * 0.16f + y * 0.13f) / 147.0f - seedPhase + 0.5f) - 0.5f;
    first = first < 0.0f ? -first : first;
    second = second < 0.0f ? -second : second;
    FITS_ROCK_REAL jointA = 1.0f - rockSmooth(0.02f, 0.16f, first);
    FITS_ROCK_REAL jointB = 1.0f - rockSmooth(0.025f, 0.13f, second);
    RockStructure result;
    result.relief = ledge * (18.0f + 10.0f * sedimentary)
        - (jointA + jointB * 0.55f) * (5.0f + 9.0f * hardness) * (1.0f - sedimentary * 0.5f);
    result.joint = jointA > jointB ? jointA : jointB;
    result.bed = bed;
    return result;
}
