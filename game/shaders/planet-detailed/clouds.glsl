vec3 acesFilm(vec3 x) { return x; }

float shadePrimary = 8.0;
float shadeSecondary = 8.0;
float shadeShare = 1.0;
vec3 shadeSurface = vec3(1);

float biomeOf(float id) {
    float presence = 0.0;
    if (abs(shadePrimary - id) < 0.5) presence += shadeShare;
    if (abs(shadeSecondary - id) < 0.5) presence += 1.0 - shadeShare;
    return clamp(presence, 0.0, 1.0);
}


float sampleSynoptic(vec3 dir) {
    float lon = atan(dir.z, dir.x);
    float lat = asin(clamp(dir.y, -1.0, 1.0));
    vec2 uv = vec2(lon * 0.15915494309189535 + 0.5, lat * 0.3183098861837907 + 0.5);
    return texture(cloudCover, uv).r;
}

float planetaryCloudDeck(vec3 dir, out float ridgeDetail) {
    vec3 w1 = vec3(
        fbm(dir * 3.8 + vec3(1.7, -2.3, 0.9)) - 0.5,
        fbm(dir * 3.8 + vec3(-3.4, 1.2, 4.1)) - 0.5,
        fbm(dir * 3.8 + vec3(2.8, 4.5, -1.9)) - 0.5);
    vec3 p1 = normalize(dir + w1 * 0.28);
    vec3 w2 = vec3(
        fbm(p1 * 8.2 + vec3(-2.1, 3.7, 1.4)) - 0.5,
        fbm(p1 * 8.2 + vec3(4.3, -1.8, -2.9)) - 0.5,
        fbm(p1 * 8.2 + vec3(-1.5, -3.2, 3.6)) - 0.5);
    vec3 swirled = normalize(p1 + w2 * 0.16);

    float synoptic = sampleSynoptic(swirled);
    float fronts = fbm(swirled * 6.5 + w2 * 1.8);
    float bands = fbm(swirled * 15.0 - w1 * 2.2);
    float cells = fbm(swirled * 36.0 + w2 * 2.5);
    float cumulus = 1.0 - abs(noise(dir * 92.0) * 2.0 - 1.0);

    ridgeDetail = clamp(bands * 0.40 + cells * 0.38 + cumulus * 0.22, 0.0, 1.0);
    float weatherStream = smoothstep(0.42, 0.68, fronts * 0.62 + bands * 0.38);
    float combined = mix(weatherStream, synoptic, 0.32) * 0.72 + cells * 0.28;
    float wispy = smoothstep(0.28, 0.76, cells * 0.64 + cumulus * 0.36);
    return clamp(smoothstep(0.35, 0.64, combined) * wispy, 0.0, 1.0);
}

