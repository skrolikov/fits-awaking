#version 450

layout(set = 0, binding = 0) uniform sampler2D hdrColor;
layout(set = 0, binding = 1) uniform sampler2D sceneDepth;
layout(set = 0, binding = 2) uniform sampler2D historyColor;
layout(set = 0, binding = 3) uniform PostParams {
    vec4 settings;
    vec4 cameraDelta;
} params;

layout(push_constant) uniform PostPush {
    mat4 invViewProjection;
    mat4 prevViewProjection;
} post;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 display;
layout(location = 1) out vec4 resolvedOut;

vec3 acesFilm(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    vec3 mapped = clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
    float luma = dot(mapped, vec3(0.2126, 0.7152, 0.0722));
    return clamp(mix(vec3(luma), mapped, 0.94), 0.0, 1.0);
}

vec3 toYCoCg(vec3 rgb) {
    float halfRB = (rgb.r + rgb.b) * 0.5;
    return vec3((rgb.g + halfRB) * 0.5, (rgb.r - rgb.b) * 0.5, (rgb.g - halfRB) * 0.5);
}

vec3 fromYCoCg(vec3 color) {
    float halfRB = color.x - color.z;
    return vec3(halfRB + color.y, color.x + color.z, halfRB - color.y);
}

vec3 clipNeighborhood(ivec2 pixel, ivec2 size, vec3 center, vec3 history) {
    vec3 lo = center;
    vec3 hi = center;
    vec3 sum = center;
    vec3 sumSq = center * center;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            if (x == 0 && y == 0) continue;
            ivec2 p = clamp(pixel + ivec2(x, y), ivec2(0), size - 1);
            vec3 sampleColor = toYCoCg(texelFetch(hdrColor, p, 0).rgb);
            lo = min(lo, sampleColor);
            hi = max(hi, sampleColor);
            sum += sampleColor;
            sumSq += sampleColor * sampleColor;
        }
    }
    vec3 mean = sum / 9.0;
    vec3 radius = 1.25 * sqrt(max(sumSq / 9.0 - mean * mean, vec3(0.0)));
    lo = min(center, max(lo, mean - radius));
    hi = max(center, min(hi, mean + radius));
    vec3 delta = history - center;
    vec3 reach = mix(center - lo, hi - center, greaterThan(delta, vec3(0.0)));
    vec3 ratio = abs(delta) / max(reach, vec3(1e-6));
    return center + delta / max(1.0, max(ratio.x, max(ratio.y, ratio.z)));
}

vec4 sampleHistory(vec2 position, ivec2 size, float expectedSqrtDepth) {
    ivec2 base = ivec2(floor(position));
    vec2 f = fract(position);
    vec4 result = vec4(0.0);
    for (int y = 0; y <= 1; ++y) {
        for (int x = 0; x <= 1; ++x) {
            ivec2 p = clamp(base + ivec2(x, y), ivec2(0), size - 1);
            vec4 tap = texelFetch(historyColor, p, 0);
            if ((tap.a == 0.0) != (expectedSqrtDepth == 0.0)) continue;
            float error = abs(tap.a - expectedSqrtDepth) / max(expectedSqrtDepth, 1e-6);
            float confidence = 1.0 - smoothstep(0.0025, 0.01, error);
            vec2 weight = mix(1.0 - f, f, vec2(x, y));
            result += vec4(tap.rgb, 1.0) * (weight.x * weight.y * confidence);
        }
    }
    return result;
}

vec3 resolveTemporal(ivec2 pixel, vec3 current, vec4 relative, float viewDepth) {
    bool sky = viewDepth == 0.0;
    float w = sky ? 0.0 : relative.w;
    vec4 prevClip = post.prevViewProjection * vec4(relative.xyz + params.cameraDelta.xyz * w, w);
    if (prevClip.w <= 0.0 || (!sky && (prevClip.z <= 0.0 || prevClip.z > prevClip.w))) return current;
    vec2 prevUv = prevClip.xy / prevClip.w * 0.5 + 0.5;
    if (any(lessThanEqual(prevUv, vec2(0.0))) || any(greaterThanEqual(prevUv, vec2(1.0)))) return current;

    ivec2 size = textureSize(hdrColor, 0);
    vec2 position = prevUv * vec2(size) - 0.5;
    float motion = length(position - vec2(pixel));
    float keep = mix(0.88, 0.42, smoothstep(0.25, 8.0, motion)) * (1.0 - smoothstep(8.0, 48.0, motion));
    if (keep <= 0.0) return current;

    vec4 sampleSum = sampleHistory(position, size, sqrt(prevClip.w * viewDepth));
    if (sampleSum.a < 0.05) return current;
    vec3 history = toYCoCg(sampleSum.rgb / sampleSum.a);
    vec3 center = toYCoCg(current);
    vec3 difference = abs(history - center);
    float change = max(difference.x, max(difference.y, difference.z)) / (0.02 + center.x + history.x);
    keep *= sampleSum.a * (1.0 - 0.90 * smoothstep(0.15, 0.75, change));
    vec3 clipped = clipNeighborhood(pixel, size, center, history);
    return mix(current, fromYCoCg(clipped), keep);
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec3 current = texelFetch(hdrColor, pixel, 0).rgb;
    float depth = texelFetch(sceneDepth, pixel, 0).r;
    vec4 relative = post.invViewProjection * vec4(uv * 2.0 - 1.0, depth, 1.0);
    float viewDepth = depth > 0.0 ? 1.0 / relative.w : 0.0;
    vec3 resolved = params.settings.y > 0.5 ? resolveTemporal(pixel, current, relative, viewDepth) : current;
    resolvedOut = vec4(max(resolved, vec3(0.0)), sqrt(viewDepth));
    display = params.settings.z >= 5.0 || params.settings.w > 0.5 ? vec4(current, 1.0)
        : vec4(acesFilm(resolvedOut.rgb * max(params.settings.x, 0.02)), 1.0);
}
