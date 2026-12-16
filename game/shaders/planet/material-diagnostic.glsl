if (stage == 2) {
    outColor = vec4(toneMap(albedo), 1.0);
} else if (stage == 5) {
    outColor = vec4(landColor, 1.0);
} else if (stage == 6) {
    outColor = vec4(vec3(clamp(1.0 - dot(normal, radial), 0.0, 1.0)), 1.0);
} else if (stage == 7 || stage == 9) {
    outColor = vec4(normal * 0.5 + 0.5, 1.0);
} else if (stage == 8) {
    outColor = vec4(lodColor, 0.85, 1.0 - lodColor, 1.0);
} else if (stage == 10) {
    outColor = vec4(normal * 0.5 + 0.5, 1.0);
} else if (stage == 11) {
    outColor = vec4(tint, 1.0);
} else {
#include "lighting.glsl"
}
