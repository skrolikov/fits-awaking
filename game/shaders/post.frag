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

vec3 clipNeighborhood(vec3 color, vec3 center, vec2 texel, out vec3 detail) {
    vec3 cmin = center;
    vec3 cmax = center;
    vec3 mean = vec3(0.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec3 sampleColor = texture(hdrColor, uv + vec2(x, y) * texel).rgb;
            cmin = min(cmin, sampleColor);
            cmax = max(cmax, sampleColor);
            mean += sampleColor;
        }
    }
    detail = center - mean / 9.0;
    return clamp(color, cmin, cmax);
}

void main() {
    vec2 texel = 1.0 / vec2(textureSize(hdrColor, 0));
    vec3 current = texture(hdrColor, uv).rgb;
    float depth = texture(sceneDepth, uv).r;
    vec3 resolved = current;
    vec3 detail = vec3(0.0);
    if (params.settings.y > 0.5) {
        vec2 ndc = uv * 2.0 - 1.0;
        vec4 world = post.invViewProjection * vec4(ndc, depth, 1.0);
        world /= max(world.w, 1e-6);
        vec3 previous = world.xyz + params.cameraDelta.xyz;
        vec4 prevClip = post.prevViewProjection * vec4(previous, 1.0);
        vec2 prevUv = prevClip.xy / max(prevClip.w, 1e-6) * 0.5 + 0.5;
        if (prevUv.x > 0.0 && prevUv.x < 1.0 && prevUv.y > 0.0 && prevUv.y < 1.0) {
            vec3 history = clipNeighborhood(texture(historyColor, prevUv).rgb, current, texel, detail);
            float dist = length(world.xyz);
            float farness = smoothstep(130.0, 700.0, dist);
            float keep = mix(0.03, 0.65, farness);
            float motion = length((prevUv - uv) / texel);
            keep *= 1.0 - smoothstep(0.5, 8.0, motion) * 0.65;
            resolved = mix(current, history, keep);
        }
    }
    resolvedOut = vec4(max(resolved, vec3(0.0)), 1.0);
    display = params.settings.z >= 5.0 || params.settings.w > 0.5 ? vec4(current, 1.0)
        : vec4(acesFilm(max(resolved + detail * 0.12, vec3(0.0)) * max(params.settings.x, 0.02)), 1.0);
}
