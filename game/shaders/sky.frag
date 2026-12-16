#version 450

layout(set = 0, binding = 0) uniform sampler2D cloudCover;
layout(set = 0, binding = 2) uniform SceneUBO {
    mat4 cascadeVP[3];
    vec4 sunDirectionExposure;
    vec4 earthCenterRadius;
    vec4 moonDirectionDistance;
    vec4 fogAnchor;
    vec4 cascadeRadius;
} sceneUBO;

layout(push_constant) uniform Sky {
    mat4 invViewProjection;
    vec4 planetCenter;
    vec4 light;
    vec4 moon;
    vec4 companion;
} sky;

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 outColor;

float hash2(vec2 p) {
    p = fract(p * vec2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return fract((p.x + p.y) * p.x);
}

vec3 hash3(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.xxy + p.yxx) * p.zyx);
}

float noise2(vec2 p) {
    vec2 cell = floor(p);
    vec2 f = fract(p);
    vec2 t = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(hash2(cell), hash2(cell + vec2(1.0, 0.0)), t.x),
               mix(hash2(cell + vec2(0.0, 1.0)), hash2(cell + vec2(1.0, 1.0)), t.x), t.y);
}

float fbm2(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += noise2(p) * a;
        p = p * 2.05 + vec2(13.1, -9.7);
        a *= 0.5;
    }
    return v;
}

float softCumulus2(vec2 p) {
    float v = 0.0;
    float a = 0.54;
    for (int i = 0; i < 4; ++i) {
        float n = noise2(p);
        v += smoothstep(0.16, 0.86, n) * a;
        p = p * 2.08 + vec2(-6.7, 11.4);
        a *= 0.48;
    }
    return v;
}

vec2 intersectSphere(vec3 origin, vec3 ray, float radius) {
    float b = dot(origin, ray);
    float c = dot(origin, origin) - radius * radius;
    float d = b * b - c;
    if (d < 0.0) return vec2(1e20, -1e20);
    float s = sqrt(d);
    return vec2(-b - s, -b + s);
}

float sampleSynoptic(vec3 dir) {
    float lon = atan(dir.z, dir.x);
    float lat = asin(clamp(dir.y, -1.0, 1.0));
    vec2 uv = vec2(lon * 0.15915494309189535 + 0.5, lat * 0.3183098861837907 + 0.5);
    return texture(cloudCover, uv).r;
}

float hgPhase(float cosTheta, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(max(1.0 + g2 - 2.0 * g * cosTheta, 0.001), 1.5));
}

vec3 filmicToneMap(vec3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    vec3 mapped = clamp((color * (a * color + b)) / (color * (c * color + d) + e), 0.0, 1.0);
    float luma = dot(mapped, vec3(0.2126, 0.7152, 0.0722));
    return clamp(mix(vec3(luma), mapped, 1.18), 0.0, 1.0);
}

float pinpointStars(vec3 ray) {
    vec3 scaled = ray * 820.0;
    vec3 cell = floor(scaled);
    vec3 rnd = hash3(cell);
    if (rnd.x < 0.965) return 0.0;
    vec3 starPos = cell + 0.25 + rnd * 0.5;
    float d = length(scaled - starPos);
    return exp(-d * d * 38.0) * smoothstep(0.965, 1.0, rnd.x);
}

struct CloudDeckSample {
    float alpha;
    float thickness;
    float ridge;
    float edge;
};

CloudDeckSample evaluateSkyClouds(vec2 domeUV, float synoptic, vec2 seed) {
    vec2 p0 = domeUV * 0.68 + seed;
    vec2 warp = vec2(
        fbm2(p0 * 0.85 + vec2(2.4, -1.7)) - 0.5,
        fbm2(p0 * 0.85 + vec2(-3.8, 2.9)) - 0.5) * 0.62;
    vec2 p1 = p0 + warp;

    float front = fbm2(p1 * 0.95);
    float billows = softCumulus2(p1 * 1.95 + vec2(4.2, 1.9));
    float detail = sceneUBO.cascadeRadius.w > 0.4 ? softCumulus2(p1 * 4.6 + vec2(-6.1, 3.7)) : billows;

    float region = clamp(0.56 + (synoptic - 0.35) * 0.20, 0.48, 0.66);
    float macroMask = smoothstep(1.0 - region, 0.78, front * 0.52 + billows * 0.48);
    float body = macroMask * (0.48 + 0.52 * (billows * 0.62 + detail * 0.38));
    float density = clamp((body - (1.0 - detail) * 0.10) * 1.45, 0.0, 1.0);

    CloudDeckSample res;
    res.alpha = smoothstep(0.06, 0.52, density);
    res.thickness = smoothstep(0.10, 0.82, density * 0.72 + billows * 0.28);
    res.ridge = clamp(billows * 0.58 + detail * 0.42, 0.0, 1.0);
    res.edge = smoothstep(0.04, 0.28, density) * (1.0 - smoothstep(0.28, 0.68, density));
    return res;
}

void main() {
    vec4 nearPoint = sky.invViewProjection * vec4(ndc, 1.0, 1.0);
    vec3 ray = normalize(nearPoint.xyz / nearPoint.w);
    vec3 up = normalize(sky.planetCenter.xyz);
    float camAlt = sky.planetCenter.w;
    float planetRadius = sky.light.w;
    vec3 sunDir = normalize(sky.light.xyz);
    vec3 moonDir = normalize(sky.moon.xyz);
    vec3 east = normalize(cross(abs(up.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), up));
    vec3 north = cross(east, up);
    vec2 seed = up.xz * 11.7 + vec2(up.y * 5.3, -up.y * 3.1);

    camAlt = abs(camAlt);
    bool cloudDeck = sky.planetCenter.w < 0.0;
    float altitude = max(camAlt, 0.0);
    float spaceFactor = smoothstep(16000.0, 62000.0, altitude);
    float above = dot(ray, up);
    float sunAngle = dot(ray, sunDir);
    float moonAngle = dot(ray, moonDir);
    float sunElev = dot(up, sunDir);
    float dayFactor = smoothstep(-0.14, 0.32, sunElev);
    float goldenHour = smoothstep(-0.08, 0.14, sunElev) * (1.0 - smoothstep(0.14, 0.42, sunElev));
    float nightFactor = 1.0 - smoothstep(-0.18, 0.04, sunElev);

    vec3 sunColorDay = vec3(1.15, 1.08, 0.96);
    vec3 sunColorSunset = vec3(1.55, 0.48, 0.09);
    vec3 sunColor = mix(sunColorDay, sunColorSunset, goldenHour);

    vec3 zenithDay = mix(vec3(0.032, 0.11, 0.32), vec3(0.018, 0.048, 0.14), goldenHour);
    vec3 midDay = mix(vec3(0.10, 0.24, 0.48), vec3(0.10, 0.14, 0.23), goldenHour);
    vec3 horizonBase = mix(vec3(0.32, 0.48, 0.68), vec3(0.42, 0.17, 0.05), goldenHour);
    float sunAzimuthGlow = pow(max(sunAngle, 0.0), 3.2);
    vec3 horizonSunGlow = vec3(0.95, 0.32, 0.05) * goldenHour * sunAzimuthGlow * 0.85;

    float elevCurve = clamp(max(above, 0.0), 0.0, 1.0);
    vec3 skyGrad = mix(horizonBase + horizonSunGlow, midDay, smoothstep(0.0, 0.22, elevCurve));
    skyGrad = mix(skyGrad, zenithDay, smoothstep(0.16, 0.78, elevCurve));

    vec3 nightSky = mix(vec3(0.008, 0.015, 0.032), vec3(0.002, 0.005, 0.012), smoothstep(0.0, 0.8, elevCurve));
    vec3 surfaceSky = mix(nightSky, skyGrad, smoothstep(-0.16, 0.10, sunElev));

    float horizonHaze = pow(1.0 - elevCurve, 4.5);
    float mie = hgPhase(sunAngle, 0.84) * (0.12 + 0.88 * horizonHaze) * smoothstep(-0.10, 0.25, sunElev);
    surfaceSky += sunColor * mie * 0.24;

    float sunLimb = 0.99998918;
    float sunDisk = smoothstep(sunLimb - 0.00002, sunLimb, sunAngle) * smoothstep(-0.02, 0.08, above);
    float sunCorona = pow(max(sunAngle, 0.0), 64.0) * smoothstep(-0.05, 0.08, above);
    surfaceSky += vec3(6.5, 5.4, 4.2) * sunDisk + sunColor * sunCorona * 0.85;

    float moonGlow = pow(max(moonAngle, 0.0), 64.0) * smoothstep(-0.02, 0.08, above);
    surfaceSky += vec3(0.20, 0.28, 0.42) * moonGlow * (0.20 + 0.80 * nightFactor);

    float moonAngRadius = 174000.0 / max(sky.moon.w, 200000.0);
    float moonCosEdge = cos(moonAngRadius);
    if (moonAngle > moonCosEdge && above > 0.0) {
        vec3 mRight = normalize(cross(up, moonDir));
        vec3 mUp = cross(moonDir, mRight);
        vec2 mDisk = vec2(dot(ray, mRight), dot(ray, mUp)) / max(sin(moonAngRadius), 1e-4);
        float r2 = dot(mDisk, mDisk);
        if (r2 < 1.0) {
            vec3 mNorm = normalize(mRight * mDisk.x + mUp * mDisk.y - moonDir * sqrt(max(1.0 - r2, 0.0)));
            float mLit = max(dot(mNorm, sunDir), 0.0);
            float maria = fbm2(mDisk * 3.2 + vec2(1.4, -0.8));
            vec3 mCol = mix(vec3(0.22, 0.23, 0.26), vec3(0.42, 0.41, 0.39), smoothstep(0.35, 0.68, maria));
            float edgeSoft = smoothstep(1.0, 0.88, r2);
            surfaceSky += mCol * (mLit * 0.90 + 0.006 * nightFactor) * edgeSoft;
        }
    }

    vec3 camFromEarth = up * (planetRadius + camAlt);
    vec2 atmoHit = intersectSphere(camFromEarth, ray, planetRadius + 46000.0);
    vec2 groundHit = intersectSphere(camFromEarth, ray, planetRadius);
    vec3 spaceColor = vec3(0.0008, 0.0014, 0.0038);
    if (spaceFactor > 0.01 || nightFactor > 0.01) {
        float starIntensity = pinpointStars(ray);
        if (starIntensity > 0.001 && groundHit.x > 1e19) {
            float starVis = max(spaceFactor, nightFactor * smoothstep(0.05, 0.35, above));
            spaceColor += vec3(0.75, 0.84, 1.0) * starIntensity * starVis * (1.0 - max(sunAngle, 0.0));
        }
        if (nightFactor > 0.01 && spaceFactor < 0.5 && starIntensity > 0.001 && above > 0.08) {
            surfaceSky += vec3(0.55, 0.65, 0.85) * starIntensity * nightFactor * smoothstep(0.08, 0.45, above);
        }
    }

    if (atmoHit.y > 0.0) {
        float t0 = max(atmoHit.x, 0.0);
        float t1 = groundHit.x > 0.0 ? min(atmoHit.y, groundHit.x) : atmoHit.y;
        if (t1 > t0) {
            float midT = (t0 + t1) * 0.5;
            vec3 samplePos = camFromEarth + ray * midT;
            vec3 sampleDir = normalize(samplePos);
            float sampleAlt = max(length(samplePos) - planetRadius, 0.0);
            float density = exp(-sampleAlt / 7500.0) * clamp((t1 - t0) / 55000.0, 0.0, 2.2);
            float sunLit = smoothstep(-0.22, 0.38, dot(sampleDir, sunDir));
            float terminatorWarm = smoothstep(-0.18, 0.08, dot(sampleDir, sunDir)) * (1.0 - smoothstep(0.08, 0.35, dot(sampleDir, sunDir)));
            vec3 limbTint = mix(vec3(0.09, 0.28, 0.65), vec3(0.85, 0.38, 0.14), terminatorWarm * 0.75);
            spaceColor += limbTint * density * sunLit * 0.95;
        }
    }
    vec3 skyColor = mix(surfaceSky, spaceColor, spaceFactor);
    if (!cloudDeck && sky.companion.w > 0.001 && dot(sky.companion.xyz, sky.companion.xyz) > 1e-4) {
        vec3 companionDir = normalize(sky.companion.xyz);
        float companionAng = acos(clamp(dot(ray, companionDir), -1.0, 1.0));
        float radius = sky.companion.w;
        float delta = companionAng - radius;
        float scale = max(radius * 0.13, 0.006);
        float shell = exp(-abs(delta) / scale);
        vec3 limbOut = ray - companionDir * dot(ray, companionDir);
        float limbSun = dot(limbOut, limbOut) > 1e-6 ? max(dot(normalize(limbOut), sunDir), 0.0) : 0.0;
        float twilight = smoothstep(-0.40, 0.72, limbSun);
        float sunsetBand = goldenHour * smoothstep(0.0, 0.75, limbSun) * exp(-abs(delta) / max(scale * 0.6, 0.003));
        vec3 chappuis = vec3(0.05, 0.16, 0.46);
        vec3 rayleigh = vec3(0.30, 0.60, 1.0);
        vec3 air = mix(mix(chappuis, rayleigh, 0.75), vec3(1.0, 0.42, 0.15), sunsetBand);
        skyColor += air * shell * twilight * 0.9;
    }
    float synoptic = sampleSynoptic(up);
    float cloudTier = sceneUBO.cascadeRadius.w;
    vec3 deckColor = vec3(0.0);
    float deckAlpha = 0.0;

    if (above > 0.008 && spaceFactor < 0.98) {
        float domeProject = 1.0 / (pow(max(above, 0.0), 0.58) + 0.20);
        vec2 rayXZ = vec2(dot(ray, east), dot(ray, north));
        vec2 sunXZ = vec2(dot(sunDir, east), dot(sunDir, north));
        vec2 domeUV = rayXZ * domeProject;

        if (cloudTier > 0.25) {
        vec2 cirrusUV = domeUV * 0.40 + vec2(1.7, -0.9);
        float cWarp = noise2(cirrusUV * 1.6);
        float cirrusStreaks = noise2(vec2(cirrusUV.x * 3.4 + cWarp * 1.4, cirrusUV.y * 1.2 - cWarp * 0.7));
        float cirrusAlpha = smoothstep(0.54, 0.84, cWarp * 0.55 + cirrusStreaks * 0.45) * smoothstep(0.01, 0.18, above) * exp(-domeProject * 0.22);
        vec3 cirrusTint = mix(vec3(0.75, 0.84, 0.96), vec3(1.15, 0.45, 0.14), goldenHour * (0.35 + 0.65 * max(sunAngle, 0.0)));
        float cirrusCover = cirrusAlpha * 0.32 * (1.0 - spaceFactor);
        vec3 cirrusColor = cirrusTint * (0.18 + 0.82 * dayFactor);
        deckColor = mix(deckColor, cirrusColor, cirrusCover);
        deckAlpha = deckAlpha + cirrusCover * (1.0 - deckAlpha);
        }

        CloudDeckSample cloud = evaluateSkyClouds(domeUV, synoptic, seed);
        CloudDeckSample sunSample = cloudTier > 0.75 ? evaluateSkyClouds(domeUV + sunXZ * 0.22, synoptic, seed) : cloud;

        if (cloud.alpha > 0.002) {
            float shadowDepth = max(sunSample.thickness - cloud.thickness * 0.55, 0.0) * 2.4 + sunSample.alpha * 0.55;
            float sunTrans = exp(-shadowDepth * 2.35);
            float normalSun = clamp(0.5 + (cloud.thickness - sunSample.thickness) * 1.4, 0.0, 1.0);

            float forwardScatter = hgPhase(sunAngle, 0.74);
            float silverLining = (cloud.edge * 1.65 + (1.0 - cloud.thickness) * 0.38) * clamp(forwardScatter * 2.9, 0.0, 2.0);

            vec3 stormShadowDay = vec3(0.14, 0.20, 0.32);
            vec3 stormShadowSunset = vec3(0.032, 0.048, 0.095);
            vec3 shadowBase = mix(stormShadowDay, stormShadowSunset, goldenHour);
            vec3 topAmbient = mix(vec3(0.52, 0.64, 0.80), vec3(0.16, 0.13, 0.18), goldenHour * 0.88);
            vec3 cloudAmbient = mix(shadowBase, topAmbient, smoothstep(0.16, 0.95, cloud.thickness * 0.62 + cloud.ridge * 0.38));

            vec3 directSun = sunColor * sunTrans * (0.18 + 0.82 * normalSun) * (0.35 + 0.65 * cloud.ridge) * (1.0 - goldenHour * 0.45);
            vec3 rimLight = mix(vec3(1.25, 1.18, 1.05), vec3(2.45, 0.82, 0.16), goldenHour) * silverLining;
            vec3 warmUnderbounce = vec3(0.82, 0.28, 0.06) * goldenHour * (1.0 - cloud.thickness * 0.78) * sunAzimuthGlow * 0.55;

            vec3 moonLight = vec3(0.16, 0.24, 0.38) * nightFactor * (0.45 + 0.55 * cloud.ridge);
            vec3 cloudColor = (cloudAmbient + directSun + rimLight + warmUnderbounce) * (0.12 + 0.88 * dayFactor) + moonLight;

            float aerial = exp(-domeProject * 0.13);
            vec3 horizonBlendSky = mix(horizonBase + horizonSunGlow * 0.42, surfaceSky, 0.58);
            cloudColor = mix(horizonBlendSky, cloudColor, aerial);

            float horizonFade = smoothstep(0.008, 0.095, above);
            float finalAlpha = cloud.alpha * horizonFade * (1.0 - spaceFactor);
            deckColor = mix(deckColor, cloudColor, finalAlpha);
            deckAlpha = deckAlpha + finalAlpha * (1.0 - deckAlpha);
        }

        if (sunAngle > 0.35 && above > 0.01 && goldenHour > 0.05) {
            float godRays = (1.0 - sunSample.alpha) * pow(max(sunAngle, 0.0), 5.5) * smoothstep(0.01, 0.28, above);
            skyColor += vec3(1.15, 0.42, 0.09) * godRays * goldenHour * 0.34 * (1.0 - spaceFactor);
        }
    }

    float vignette = 1.0 - dot(ndc, ndc) * 0.08;
    if (cloudDeck) {
        vec3 straight = deckAlpha > 0.001 ? deckColor / deckAlpha : deckColor;
        outColor = vec4(straight, deckAlpha);
        return;
    }
    outColor = vec4(skyColor * vignette, 1.0);
}
