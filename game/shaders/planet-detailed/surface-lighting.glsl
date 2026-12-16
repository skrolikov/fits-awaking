    float skyView = clamp(dot(geomN, radial) * 0.5 + 0.5, 0.0, 1.0);
    float moon = moonIllumination(radial, sceneUBO.moonDirectionDistance.xyz, light);
    vec3 nightAmbient = vec3(0.012, 0.020, 0.038) + vec3(0.016, 0.023, 0.040) * moon;
    vec3 dayAmbient = mix(vec3(0.18, 0.235, 0.30), vec3(0.205, 0.18, 0.20), goldenHour);
    vec3 skyAmbient = mix(nightAmbient, dayAmbient, dayFactor);
    vec3 groundBounce = vec3(0.085, 0.076, 0.060) * dayFactor;
    vec3 ambient = mix(groundBounce, skyAmbient, skyView);
    ambient = mix(ambient, vec3(0.085, 0.078, 0.068), interior) * microAO;

    float daylight = max(dot(n, light), 0.0) * smoothstep(-0.12, 0.10, dot(geomN, light));
    float sunStrength = smoothstep(-0.08, 0.15, planetSun) * (1.0 - interior);
    vec3 sunlight = vec3(0.0);
    if (sunStrength > 0.0 && daylight > 0.0) {
        float visibility = sampleSunShadow(relativePosition, dot(geomN, light));
        if (sceneUBO.cascadeRadius.w > 0.2 && visibility > 0.0 && terrainHeight < 3000.0) {
            float cover = cloudCoverage(radial, light) * (1.0 - smoothstep(1600.0, 3000.0, terrainHeight));
            visibility *= 1.0 - 0.27 * cover * smoothstep(0.008, 0.095, planetSun);
        }
        sunlight = mix(vec3(1.08, 1.02, 0.94), vec3(1.50, 0.82, 0.40), goldenHour) * sunStrength * visibility;
    }

    vec3 halfVector = light + view;
    halfVector *= inversesqrt(max(dot(halfVector, halfVector), 1e-6));
    float nh = clamp(dot(n, halfVector), 0.0, 1.0);
    float gloss = clamp(1.0 - surfaceRoughness, 0.05, 0.85);
    float landSpec = pow(nh, mix(12.0, 64.0, gloss)) * gloss * 0.14 * shore;
    vec3 lamps = localLighting(relativePosition, n) * (1.0 - interior);
    vec3 color = albedo * (ambient + lamps) + (albedo + landSpec) * sunlight * daylight;
    float nv = clamp(dot(n, view), 0.0, 1.0);
    float lamp = (0.55 + 0.45 * nv) * 1.6 / (1.0 + distanceToCamera * distanceToCamera / 900.0);
    color += albedo * vec3(1.05, 0.98, 0.90) * lamp * interior;

    if (waterMask > 0.0) {
        float fresnel = mix(0.02, 1.0, pow(1.0 - nv, 5.0));
        vec3 reflection = mix(vec3(0.10, 0.22, 0.42), vec3(0.48, 0.24, 0.12), goldenHour);
        color = mix(color, mix(nightAmbient, reflection, dayFactor), waterMask * fresnel * 0.85);
        float glint = pow(nh, mix(420.0, 180.0, goldenHour));
        color += sunlight * glint * waterMask * smoothstep(0.0, 0.12, daylight) * 0.65;
    }

    outColor = vec4(color * exposure, 1.0);
