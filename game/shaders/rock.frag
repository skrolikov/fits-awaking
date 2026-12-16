#version 450

layout(location = 0) in vec3 worldNormal;
layout(location = 7) flat in vec4 sunLight;
layout(location = 10) in vec4 bedrock;
layout(location = 0) out vec4 outColor;

vec3 toneMap(vec3 color) {
    color = max(color, vec3(0.0));
    return clamp((color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec3 normal = normalize(worldNormal);
    float diffuse = max(dot(normal, normalize(sunLight.xyz)), 0.0);
    vec3 albedo = mix(vec3(0.20, 0.18, 0.15), vec3(0.36, 0.32, 0.27), clamp(bedrock.x, 0.0, 1.0));
    outColor = vec4(toneMap(albedo * (vec3(0.24, 0.25, 0.27) + diffuse * vec3(0.90, 0.86, 0.78))), 1.0);
}
