vec3 materialPosition(vec3 radial) {
    return mat3(vec3(0.36, -0.48, 0.80), vec3(0.80, 0.60, 0.0), vec3(-0.48, 0.64, 0.60)) * (radial * 640000.0);
}

float terrainSnow(vec3 radial, vec3 normal, float height) {
    float slope = clamp(1.0 - max(dot(normal, radial), 0.0), 0.0, 1.0);
    float latitude = abs(radial.y);
    float snowLine = mix(4300.0, 700.0, smoothstep(0.48, 0.90, latitude));
    if (latitude <= 0.94 && height <= snowLine - 350.0) return 0.0;
    vec3 position = materialPosition(radial);
    float drift = noise(position * 0.0032) * 0.62 + noise(position * 0.009 + vec3(4.0, 1.0, 7.0)) * 0.38;
    float shelf = smoothstep(snowLine, snowLine + 650.0, height) * smoothstep(0.58, 0.86, drift)
        * (1.0 - smoothstep(0.46, 0.74, slope));
    float couloir = smoothstep(0.74, 0.94, drift) * smoothstep(snowLine - 350.0, snowLine + 250.0, height)
        * (1.0 - smoothstep(0.55, 0.82, slope));
    vec3 northAxis = vec3(0.0, 1.0, 0.0) - radial * radial.y;
    float axisLength = length(northAxis);
    float equatorFacing = axisLength > 0.08 ? max(dot(normal, northAxis / axisLength * (radial.y < 0.0 ? 1.0 : -1.0)), 0.0) : 0.0;
    float melt = smoothstep(0.12, 0.55, equatorFacing * smoothstep(0.08, 0.28, slope));
    return clamp(max(smoothstep(0.94, 0.99, latitude), shelf) * (1.0 - melt)
        + couloir * mix(0.55, 1.0, 1.0 - melt), 0.0, 1.0);
}

