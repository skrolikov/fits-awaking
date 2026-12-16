SurfaceSample sampleTriplanarMaterial(vec3 pos, vec3 n, float layer, float scale, vec3 dx, vec3 dy) {
    vec3 weights = max(pow(abs(n), vec3(5.0)) - vec3(0.025), vec3(0));
    weights /= max(dot(weights, vec3(1)), 1e-4);
    if (sceneUBO.material.x < 0.5) {
        vec3 axis = abs(n);
        weights = axis.x >= axis.y && axis.x >= axis.z ? vec3(1, 0, 0)
            : (axis.y >= axis.z ? vec3(0, 1, 0) : vec3(0, 0, 1));
    }
    float frequency = scale > 0.0 ? scale : 1.0 / materialMetrics(layer).x;
    SurfaceSample result;
    result.albedo = vec3(0); result.roughness = 0.0; result.height = 0.0; result.ao = 0.0;
    vec3 gradient = vec3(0);
    if (weights.x > 0.0) {
        SurfaceSample x = stochasticMaterial(pos.zy * frequency, layer, dx.zy * frequency, dy.zy * frequency);
        result.albedo += x.albedo * weights.x; result.roughness += x.roughness * weights.x;
        result.height += x.height * weights.x; result.ao += x.ao * weights.x;
        gradient += vec3(0, x.normalXY.y, x.normalXY.x) * weights.x;
    }
    if (weights.y > 0.0) {
        SurfaceSample y = stochasticMaterial(pos.xz * frequency, layer, dx.xz * frequency, dy.xz * frequency);
        result.albedo += y.albedo * weights.y; result.roughness += y.roughness * weights.y;
        result.height += y.height * weights.y; result.ao += y.ao * weights.y;
        gradient += vec3(y.normalXY.x, 0, y.normalXY.y) * weights.y;
    }
    if (weights.z > 0.0) {
        SurfaceSample z = stochasticMaterial(pos.xy * frequency, layer, dx.xy * frequency, dy.xy * frequency);
        result.albedo += z.albedo * weights.z; result.roughness += z.roughness * weights.z;
        result.height += z.height * weights.z; result.ao += z.ao * weights.z;
        gradient += vec3(z.normalXY.x, z.normalXY.y, 0) * weights.z;
    }
    result.normalLocal = gradient - n * dot(n, gradient);
    result.normalXY = result.normalLocal.xz;
    result.albedo *= patchTint;
    return result;
}

void accumulateSurface(inout SurfaceSample result, SurfaceSample value, float weight) {
    result.albedo += value.albedo * weight;
    result.roughness += value.roughness * weight;
    result.normalLocal += value.normalLocal * weight;
    result.ao += value.ao * weight;
}

SurfaceSample sampleSlopeMaterial(vec2 uv, vec3 position, vec3 normal, float slope,
    float primary, float secondary, vec3 dx, vec3 dy) {
    float cliff = smoothstep(0.08, 0.24, slope);
    if (cliff < 0.001) return sampleBiomePlanar(uv, primary, secondary);
    SurfaceSample projected = sampleTriplanarMaterial(position, normal, primary, 0.0, dx, dy);
    if (shadeShare < 0.985 && abs(primary - secondary) > 0.5)
        projected = mixShare(projected, sampleTriplanarMaterial(position, normal, secondary, 0.0, dx, dy));
    if (cliff > 0.999) return projected;
    SurfaceSample planar = sampleBiomePlanar(uv, primary, secondary);
    projected.albedo = mix(planar.albedo, projected.albedo, cliff);
    projected.roughness = mix(planar.roughness, projected.roughness, cliff);
    projected.normalLocal = mix(planar.normalLocal, projected.normalLocal, cliff);
    projected.height = mix(planar.height, projected.height, cliff);
    projected.ao = mix(planar.ao, projected.ao, cliff);
    return projected;
}
