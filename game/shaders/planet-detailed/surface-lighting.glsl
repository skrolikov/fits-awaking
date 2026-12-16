    float daylight = max(dot(n, light), 0.0);
    float orbitBlend = smoothstep(14000.0, 45000.0, distanceToCamera);
    float cloudRidge = 0.5;
    float shadowRidge = 0.5;
    float cloudMass = 0.0;
    float groundCloudShadow = 0.0;
    if (orbitBlend > 0.001) {
        float viewCos = max(dot(radial, view), 0.22);
        vec3 cloudParallaxDir = normalize(radial + (view - radial * dot(radial, view)) * (0.0042 / viewCos));
        cloudMass = planetaryCloudDeck(cloudParallaxDir, cloudRidge);
        groundCloudShadow = cloudMass;
        shadowRidge = cloudRidge;
    }
    float localCloudWave = sceneUBO.cascadeRadius.w < 0.2 ? 0.0 : noise(terrainPosition * 0.00045 + light * 2.3);
    float localCloudShadow = sceneUBO.cascadeRadius.w < 0.2 ? 0.0 : smoothstep(0.52, 0.78, localCloudWave) * (1.0 - orbitBlend);

    float sunShadow = sampleSunShadow(relativePosition, daylight);
    float cloudShadowFactor = mix(1.0, 0.52, max(groundCloudShadow, localCloudShadow * 0.75) * (1.0 - interior));
    float shadowFactor = sunShadow * cloudShadowFactor;
    float valleyAO = mix(0.68, 1.0, smoothstep(-40.0, 320.0, terrainHeight)) * (1.0 - slope * 0.22);

    vec3 sunColor = mix(vec3(1.08, 1.02, 0.94), vec3(1.70, 0.85, 0.36), goldenHour) * smoothstep(-0.08, 0.15, planetSun);
    float skyDomeBump = clamp(0.65 + 0.35 * dot(n, radial), 0.30, 1.0);
    vec3 skyAmbient = mix(vec3(0.022, 0.036, 0.068), mix(vec3(0.18, 0.24, 0.32), vec3(0.22, 0.19, 0.23), goldenHour), dayFactor) * skyDomeBump;
    skyAmbient += vec3(0.045, 0.050, 0.032) * dayFactor * (1.0 - max(dot(n, radial), 0.0));
    vec3 caveFill = vec3(0.085, 0.078, 0.068);
    vec3 ambient = mix(skyAmbient * valleyAO * microAO, caveFill * microAO, interior);

    vec3 halfVector = normalize(light + view);
    float gloss = clamp(1.0 - surfaceRoughness, 0.05, 0.85);
    float landSpec = pow(max(dot(n, halfVector), 0.0), mix(12.0, 64.0, gloss)) * gloss * 0.18 * shore;
    float grazingRim = pow(1.0 - max(dot(n, view), 0.0), 2.5) * pow(max(dot(-view, light), 0.0), 2.0) * (1.0 - interior) * (1.0 - orbitBlend);

    vec3 color = albedo * (ambient + (daylight + grazingRim * 0.42) * shadowFactor * sunColor * (1.0 - interior) + localLighting(relativePosition, n) * (1.0 - interior))
               + sunColor * landSpec * daylight * shadowFactor * (1.0 - interior);
    float lamp = (0.55 + 0.45 * max(dot(n, view), 0.0)) * 1.6 / (1.0 + distanceToCamera * distanceToCamera / 900.0);
    color += albedo * vec3(1.05, 0.98, 0.90) * lamp * interior;

    float specPower = mix(420.0, 180.0, goldenHour);
    float oceanSpec = pow(max(dot(n, halfVector), 0.0), specPower) * (1.0 - cloudMass * 0.9);
    float ndotv = max(dot(n, view), 0.0);
    float waterFresnel = mix(0.02, 1.0, pow(1.0 - ndotv, 5.0));
    float sunForwardReflect = pow(max(dot(-view, light), 0.0), 3.2);
    vec3 skyReflect = mix(vec3(0.10, 0.22, 0.42), vec3(0.78, 0.40, 0.16) + vec3(0.55, 0.28, 0.08) * sunForwardReflect, goldenHour) * dayFactor;
    color = mix(color, skyReflect * shadowFactor, waterMask * waterFresnel * 0.85 * (1.0 - orbitBlend));
    color += waterMask * sunColor * oceanSpec * shadowFactor * (0.55 + 0.9 * goldenHour);

    if (orbitBlend > 0.001 && interior < 0.01) {
        float selfShadow = mix(cloudMass, cloudRidge, 0.35);
        float cloudSun = smoothstep(-0.08, 0.65, planetSun) * mix(0.68, 1.08, cloudRidge) * mix(1.0, 0.72, selfShadow * 0.65);
        vec3 cloudDay = mix(vec3(0.96, 0.97, 0.99), vec3(1.15, 0.78, 0.52), goldenHour * 0.75);
        vec3 cloudLit = mix(vec3(0.06, 0.09, 0.16), cloudDay, clamp(cloudSun, 0.0, 1.0));
        color = mix(color, cloudLit, cloudMass * orbitBlend * 0.92);
    }

    float rim = pow(1.0 - max(dot(radial, view), 0.0), 3.6);
    vec3 rimTint = mix(vec3(0.065, 0.20, 0.44), vec3(0.75, 0.36, 0.16), goldenHour * 0.65);
    color += rimTint * rim * smoothstep(-0.18, 0.55, planetSun) * orbitBlend * (1.0 - interior);

    float aerial = (1.0 - exp(-distanceToCamera * 0.000055)) * dayFactor * (1.0 - interior);
    color = mix(color, vec3(0.18, 0.24, 0.30), aerial);
    color = acesFilm(color * exposure);
    outColor = vec4(color, 1.0);
