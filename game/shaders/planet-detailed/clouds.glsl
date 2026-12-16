#ifndef FITS_SKY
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
#endif

vec2 cloudUv(vec3 dir) {
    float lon = dot(dir.xz, dir.xz) > 1e-10 ? atan(dir.z, dir.x) : 0.0;
    float lat = asin(clamp(dir.y, -1.0, 1.0));
    return vec2(lon * 0.15915494309189535 + 0.5, lat * 0.3183098861837907 + 0.5);
}

float cloudCell(vec2 p) {
    p.x = mod(p.x, 1024.0);
    p = fract(p * vec2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return fract((p.x + p.y) * p.x);
}

float cloudCoverage(vec3 up, vec3 ray) {
    const float shell = 0.00375;
    float elevation = max(dot(up, ray), 0.0);
    float reach = shell * (2.0 + shell);
    float t = reach / (sqrt(elevation * elevation + reach) + elevation);
    vec3 dir = normalize(up + t * ray);
    vec2 uv = cloudUv(dir);
    float weather = textureLod(cloudCover, uv, 0.0).r;
    vec2 p = uv * vec2(1024.0, 512.0);
    vec2 cell = floor(p);
    vec2 f = smoothstep(vec2(0.0), vec2(1.0), fract(p));
    float patchiness = mix(mix(cloudCell(cell), cloudCell(cell + vec2(1, 0)), f.x),
                           mix(cloudCell(cell + vec2(0, 1)), cloudCell(cell + vec2(1, 1)), f.x), f.y);
    patchiness = mix(patchiness, 0.5, smoothstep(0.94, 1.0, abs(dir.y)));
    return smoothstep(0.26, 0.74, mix(patchiness, weather, 0.36));
}

float moonIllumination(vec3 up, vec3 moonDir, vec3 sunDir) {
    float phase = clamp(0.5 - 0.5 * dot(moonDir, sunDir), 0.0, 1.0);
    return phase * smoothstep(0.0, 0.35, dot(up, moonDir));
}

#ifndef FITS_SKY
float sampleSynoptic(vec3 dir) {
    return textureLod(cloudCover, cloudUv(dir), 0.0).r;
}
#endif

