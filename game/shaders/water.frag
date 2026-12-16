#version 450

layout(location = 0) in vec3 relativePosition;
layout(location = 1) in float waterDepth;
layout(location = 2) in vec3 surfaceNormal;
layout(location = 3) in float shoreEdge;
layout(location = 4) flat in vec3 waveUp;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 1) uniform sampler2DArray shadowMap;
layout(set = 0, binding = 10) uniform sampler2D groundDepth;
layout(set = 0, binding = 11) uniform sampler2D sceneColor;
layout(set = 0, binding = 12) uniform WaterView {
    mat4 viewProjection;
    mat4 invViewProjection;
    mat4 reflectionViewProjection;
    vec4 reflectionPlane;
    vec4 reflectionSettings;
} waterView;
layout(set = 0, binding = 13) uniform sampler2D reflectionColor;
layout(set = 0, binding = 2) uniform SceneUBO {
    mat4 cascadeVP[3];
    vec4 sunDirectionExposure;
    vec4 earthCenterRadius;
    vec4 moonDirectionDistance;
    vec4 fogAnchor;
    vec4 cascadeRadius;
    vec4 localCount;
} sceneUBO;

float hash(vec2 p) {
    p = fract(p * vec2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return fract((p.x + p.y) * p.x);
}

float noise(vec2 p) {
    vec2 cell = floor(p);
    vec2 f = fract(p);
    vec2 t = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(cell), hash(cell + vec2(1.0, 0.0)), t.x),
        mix(hash(cell + vec2(0.0, 1.0)), hash(cell + vec2(1.0)), t.x), t.y);
}

void wave(inout vec2 slope, inout float variance, vec2 uv, vec2 direction,
    float wavelength, float steepness, float phase, float time) {
    float k = 6.2831853 / wavelength;
    float angle = dot(uv, direction) * k - sqrt(9.81 * k) * time + phase;
    float resolved = 1.0 - smoothstep(0.7, 3.0, fwidth(angle));
    slope += direction * cos(angle) * steepness * resolved;
    variance += steepness * steepness * (1.0 - resolved * resolved) * 0.5;
}

float sunVisibility() {
    float distanceToCamera = length(relativePosition);
    if (distanceToCamera >= sceneUBO.cascadeRadius.z) return 1.0;
    int cascade = distanceToCamera < sceneUBO.cascadeRadius.x ? 0
        : (distanceToCamera < sceneUBO.cascadeRadius.y ? 1 : 2);
    vec4 clip = sceneUBO.cascadeVP[cascade] * vec4(relativePosition, 1.0);
    vec3 p = clip.xyz / clip.w;
    vec2 uv = p.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.01))) || any(greaterThan(uv, vec2(0.99)))
        || p.z <= 0.0 || p.z >= 1.0) return 1.0;
    float bias = cascade == 0 ? 0.00018 : (cascade == 1 ? 0.0007 : 0.0018);
    vec2 texel = vec2(sceneUBO.localCount.z);
    float visibility = 0.0;
    for (int y = -1; y <= 1; y += 2) {
        for (int x = -1; x <= 1; x += 2) {
            visibility += float(p.z - bias <= texture(shadowMap,
                vec3(uv + vec2(x, y) * texel, float(cascade))).r);
        }
    }
    return visibility * 0.25;
}

vec3 reflectedSky(vec3 ray, vec3 up, vec3 light, float sunElevation, float goldenHour) {
    float elevation = max(dot(ray, up), 0.0);
    vec3 zenith = mix(vec3(0.032, 0.11, 0.32), vec3(0.018, 0.048, 0.14), goldenHour);
    vec3 middle = mix(vec3(0.10, 0.24, 0.48), vec3(0.10, 0.14, 0.23), goldenHour);
    vec3 horizon = mix(vec3(0.32, 0.48, 0.68), vec3(0.42, 0.17, 0.05), goldenHour);
    horizon += vec3(0.95, 0.32, 0.05) * goldenHour * pow(max(dot(ray, light), 0.0), 3.2) * 0.85;
    vec3 daylight = mix(horizon, middle, smoothstep(0.0, 0.22, elevation));
    daylight = mix(daylight, zenith, smoothstep(0.16, 0.78, elevation));
    vec3 night = mix(vec3(0.008, 0.015, 0.032), vec3(0.002, 0.005, 0.012), elevation);
    return mix(night, daylight, smoothstep(-0.16, 0.10, sunElevation));
}

vec3 scenePosition(vec2 uv, float depth) {
    vec4 position = waterView.invViewProjection * vec4(uv * 2.0 - 1.0, depth, 1.0);
    return position.xyz / max(position.w, 1e-9);
}

vec4 planarReflection(vec3 normal, vec3 baseNormal) {
    if (waterView.reflectionSettings.x < 0.5) return vec4(0.0);
    vec4 clip = waterView.reflectionViewProjection * vec4(relativePosition, 1.0);
    if (clip.w <= 0.0) return vec4(0.0);
    vec2 uv = clip.xy / clip.w * vec2(0.5, -0.5) + 0.5;
    vec3 offset = (normal - baseNormal) * min(length(relativePosition), 40.0) * 0.35;
    vec4 ripple = waterView.reflectionViewProjection * vec4(relativePosition + offset, 1.0);
    vec2 rippleUv = ripple.xy / max(ripple.w, 0.001) * vec2(0.5, -0.5) + 0.5;
    uv += clamp(rippleUv - uv, vec2(-0.006), vec2(0.006));
    vec2 edge = min(uv, 1.0 - uv);
    float confidence = smoothstep(0.0, 0.015, min(edge.x, edge.y));
    return vec4(textureLod(reflectionColor, uv, 0.0).rgb, confidence);
}

vec3 transmittedScene(vec2 uv, vec3 up, vec3 fallback, inout float column) {
    ivec2 size = textureSize(groundDepth, 0);
    vec2 pixel = uv * vec2(size) - 0.5;
    ivec2 base = ivec2(floor(pixel));
    vec2 fraction = fract(pixel);
    vec3 color = vec3(0.0);
    float weight = 0.0;
    float depthSum = 0.0;
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            ivec2 tap = base + ivec2(x, y);
            if (any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, size))) continue;
            float depth = texelFetch(groundDepth, tap, 0).r;
            vec3 position = scenePosition((vec2(tap) + 0.5) / vec2(size), depth);
            float below = -dot(position - relativePosition, up);
            if (depth <= 0.0 || below <= 0.0 || abs(below - column) > max(0.25, column * 0.4)) continue;
            vec2 weights = mix(1.0 - fraction, fraction, vec2(x, y));
            float w = weights.x * weights.y;
            color += texelFetch(sceneColor, tap, 0).rgb * w;
            depthSum += below * w;
            weight += w;
        }
    }
    if (weight < 0.001) return fallback;
    column = min(max(waterDepth, 0.0), mix(column, depthSum / weight, weight));
    return mix(fallback, color / weight, weight);
}

void main() {
    float time = sceneUBO.localCount.w;
    vec3 light = normalize(sceneUBO.sunDirectionExposure.xyz);
    vec3 view = normalize(-relativePosition);
    vec3 up = normalize(sceneUBO.earthCenterRadius.xyz);
    float sceneDepth = texelFetch(groundDepth, ivec2(gl_FragCoord.xy), 0).r;
    vec2 screenUv = gl_FragCoord.xy / vec2(textureSize(groundDepth, 0));
    vec3 bottom = scenePosition(screenUv, sceneDepth);
    float visibleColumn = max(-dot(bottom - relativePosition, up), 0.0);
    float depth = min(max(waterDepth, 0.0), visibleColumn);
    vec3 textureUp = normalize(waveUp);
    vec3 east = normalize(cross(abs(textureUp.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), textureUp));
    vec3 north = cross(east, textureUp);
    vec3 anchored = relativePosition + sceneUBO.fogAnchor.xyz;
    vec2 uv = vec2(dot(anchored, east), dot(anchored, north));
    float shoreNoise = noise(uv * 0.045 + vec2(time * 0.035, 0.0));
    vec3 dx = dFdx(relativePosition);
    vec3 dy = dFdy(relativePosition);
    vec3 geometricNormal = normalize(cross(dx, dy));
    vec3 edgeGradient = (cross(dy, geometricNormal) * dFdx(waterDepth)
        + cross(geometricNormal, dx) * dFdy(waterDepth))
        / max(abs(dot(dx, cross(dy, geometricNormal))), 1e-8);
    float shoreDistance = max(waterDepth, 0.0) / max(length(edgeGradient), 0.00001);
    float pixelMeters = max(length(dx), length(dy));
    float coverage = smoothstep(0.0, max(0.03, fwidth(depth)), depth);

    vec2 slope = vec2(0.0);
    float variance = 0.0;
    vec2 waveUv = uv + vec2(noise(uv * 0.045), noise(uv * 0.06 + 12.7)) * 3.5;
    wave(slope, variance, waveUv, vec2(0.96, 0.28), 19.0, 0.035, 0.0, time);
    wave(slope, variance, waveUv, vec2(0.80, -0.60), 8.3, 0.040, 1.7, time);
    wave(slope, variance, waveUv, vec2(0.35, 0.93675), 3.7, 0.045, 3.2, time);
    wave(slope, variance, waveUv, vec2(-0.60, 0.80), 1.6, 0.038, 0.8, time);
    wave(slope, variance, waveUv, vec2(0.995, -0.09987), 0.73, 0.030, 2.4, time);
    wave(slope, variance, waveUv, vec2(-0.28, -0.96), 0.31, 0.022, 4.1, time);
    if (coverage < 0.005) discard;
    float column = depth;
    slope *= smoothstep(0.0, 0.7, column);
    vec3 normal = normalize(normalize(surfaceNormal) - east * slope.x - north * slope.y);
    float nv = max(dot(normal, view), 0.001);
    float nl = max(dot(normal, light), 0.0);
    float fresnel = 0.02037 + 0.97963 * pow(1.0 - nv, 5.0);
    float sunElevation = dot(up, light);
    float day = smoothstep(-0.08, 0.15, sunElevation);
    float goldenHour = smoothstep(-0.08, 0.14, sunElevation) * (1.0 - smoothstep(0.14, 0.42, sunElevation));
    vec3 sunColor = mix(vec3(1.38, 1.24, 1.06), vec3(2.25, 0.96, 0.34), goldenHour) * day;
    float shadow = sunVisibility();
    vec3 reflectionRay = reflect(-view, normal);
    vec3 reflection = reflectedSky(reflectionRay, up, light, sunElevation, goldenHour);
    vec4 reflected = planarReflection(normal, normalize(surfaceNormal));
    reflection = mix(reflection, reflected.rgb, reflected.a);

    vec3 refractionRay = refract(-view, normal, 1.0 / 1.333);
    vec3 flatRefraction = refract(-view, normalize(surfaceNormal), 1.0 / 1.333);
    float refractionDistance = min(column / max(-dot(refractionRay, up), 0.15), 3.0);
    vec3 distortion = (refractionRay - flatRefraction) * refractionDistance;
    vec4 refractedClip = waterView.viewProjection * vec4(relativePosition + distortion, 1.0);
    vec2 refractedUv = refractedClip.xy / max(refractedClip.w, 0.001) * 0.5 + 0.5;
    vec2 maxOffset = vec2(8.0) / vec2(textureSize(groundDepth, 0));
    float edgeFade = 1.0 - smoothstep(0.08, 0.30, fwidth(visibleColumn));
    refractedUv = screenUv + clamp(refractedUv - screenUv, -maxOffset, maxOffset)
        * smoothstep(0.0, 0.22, column) * edgeFade;
    vec3 transmitted = transmittedScene(refractedUv, up,
        texelFetch(sceneColor, ivec2(gl_FragCoord.xy), 0).rgb, column);

    float refractedCosine = sqrt(1.0 - (1.0 - nv * nv) / (1.333 * 1.333));
    float opticalPath = min(column / refractedCosine, 80.0);
    vec3 transmission = exp(-vec3(0.30, 0.105, 0.060) * opticalPath);
    vec3 scattering = vec3(0.016, 0.105, 0.115)
        * (vec3(0.10, 0.15, 0.24) + sunColor * (0.22 + 0.78 * nl * shadow));
    vec3 radiance = reflection * fresnel
        + (transmitted * transmission + scattering * (1.0 - transmission)) * (1.0 - fresnel);

    vec3 halfVector = normalize(light + view);
    float nh = max(dot(normal, halfVector), 0.0);
    float vh = max(dot(view, halfVector), 0.001);
    float alpha2 = max(0.0016 + variance * 1.5, 0.0016);
    float denominator = nh * nh * (alpha2 - 1.0) + 1.0;
    float distribution = alpha2 / max(3.14159265 * denominator * denominator, 1e-7);
    float smithV = 2.0 * nv / (nv + sqrt(alpha2 + (1.0 - alpha2) * nv * nv));
    float smithL = 2.0 * nl / max(nl + sqrt(alpha2 + (1.0 - alpha2) * nl * nl), 0.001);
    float sunFresnel = 0.02037 + 0.97963 * pow(1.0 - vh, 5.0);
    radiance += sunColor * distribution * smithV * smithL * sunFresnel
        / max(4.0 * nv, 0.004) * shadow;

    float foamNoise = noise(uv * 2.7 + vec2(time * 0.12, -time * 0.08));
    float wash = 0.28 + 0.20 * sin(time * 1.15 + shoreNoise * 6.2831853);
    float foam = (1.0 - smoothstep(wash, wash + max(0.25, pixelMeters), max(shoreDistance, 0.0)))
        * smoothstep(0.38, 0.75, foamNoise) * 0.48;
    foam *= 1.0 - smoothstep(4.0, 10.0, pixelMeters);
    vec3 foamColor = vec3(0.65, 0.69, 0.65) * (vec3(0.10, 0.15, 0.24) + sunColor * shadow * 0.6);
    radiance = mix(radiance, foamColor, foam);
    if (waterView.reflectionSettings.y > 0.5) radiance = reflection;
    outColor = vec4(radiance * coverage, coverage);
}
