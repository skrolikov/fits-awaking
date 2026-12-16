#version 450

layout(set = 0, binding = 0) uniform sampler2D hdrColor;
layout(location = 0) in vec2 uv;
layout(location = 0) out float logLuminance;

void main() {
    vec2 size = vec2(textureSize(hdrColor, 0));
    vec2 block = size / vec2(96.0, 64.0);
    vec2 origin = (gl_FragCoord.xy - 0.5) * block;
    float sum = 0.0;
    const int taps = 4;
    for (int y = 0; y < taps; ++y) {
        for (int x = 0; x < taps; ++x) {
            vec2 sampleUv = (origin + (vec2(x, y) + 0.5) * block / float(taps)) / size;
            vec3 color = texture(hdrColor, clamp(sampleUv, vec2(0.0), vec2(1.0))).rgb;
            sum += log2(max(dot(color, vec3(0.2126, 0.7152, 0.0722)), 1e-5));
        }
    }
    logLuminance = sum / float(taps * taps);
}
