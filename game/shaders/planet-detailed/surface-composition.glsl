    SurfaceSample base;
    base.albedo = vec3(0); base.roughness = 0.0; base.normalXY = vec2(0); base.normalLocal = vec3(0); base.height = 0.0; base.ao = 0.0;
    accumulateSurface(base, rock, covers.rock);
    accumulateSurface(base, ground, covers.soil);
    if (covers.grass > 0.001) {
        SurfaceSample lowCover = sampleBiomePlanar(horizonUV, grassL, grassB);
        float woodland = forestSmooth(0.55, 0.95, shadeSurface.z);
        if (woodland > 0.001 && !surfaceRock && interior < 0.001) {
            ForestPattern forest = terrainForest(radial * (bodyRadius + terrainHeight));
            float glade = woodland * (1.0 - forest.litter);
            if (glade > 0.015) lowCover = mixSurfaceShare(lowCover, sampleHorizonPlanar(horizonUV, 39.0), 1.0 - glade);
        }
        accumulateSurface(base, lowCover, covers.grass);
    }
    if (covers.moss > 0.001) accumulateSurface(base, sampleBiomePlanar(horizonUV, mossL, mossB), covers.moss);
    if (covers.gravel > 0.001) accumulateSurface(base, sampleSlopeMaterial(horizonUV, localPos, localN, materialSlope,
        gravelL, gravelB, localDerivativeX, localDerivativeY), covers.gravel);
    if (covers.snow > 0.001) accumulateSurface(base, sampleBiomePlanar(horizonUV, snowL, snowB), covers.snow);
    float normalFade = 1.0 - smoothstep(450.0, 1800.0, distanceToCamera);
    vec3 landAlbedo = base.albedo;
    float surfaceRoughness = base.roughness;
    float microAO = mix(1.0, clamp(base.ao, 0.3, 1.0), normalFade);
    vec3 detailNormal = base.normalLocal * normalFade + mesoNormal * (1.0 - smoothstep(3000.0, 10000.0, distanceToCamera));
    vec3 n = normalize(geomN + refEast * detailNormal.x + refUp * detailNormal.y + refNorth * detailNormal.z);
    if (stage == 10) {
        outColor = vec4(vec3(dot(n, east), dot(n, radial), dot(n, north)) * 0.5 + 0.5, 1.0);
        return;
    }
    float mire = min(1.0, biomeOf(6.0) + biomeOf(23.0));
    float mirror = biomeOf(10.0);
    float ash = biomeOf(4.0);

    float coastH = terrainHeight;
    float seaShore = smoothstep(-2.0, 6.0, coastH);
    float waterDepth = 0.0;
    float hydroWeight = 0.0;
    if (sceneUBO.hydro.w > 1.0) {
        vec2 hydroUv = (horizonUV - sceneUBO.hydro.xy) / (sceneUBO.hydro.z * sceneUBO.hydro.w) + 0.5;
        float hydroEdge = min(min(hydroUv.x, 1.0 - hydroUv.x), min(hydroUv.y, 1.0 - hydroUv.y));
        if (hydroEdge > 0.0) {
            waterDepth = texture(waterMap, clamp(hydroUv, 0.0, 1.0)).r;
            hydroWeight = smoothstep(0.0, 0.06, hydroEdge);
        }
    }
    float shore = surfaceRock ? 1.0 : mix(seaShore, 1.0, hydroWeight);
    float bog = mire * (1.0 - smoothstep(2.0, 22.0, terrainHeight)) * (1.0 - interior);
    landAlbedo = mix(landAlbedo, vec3(0.030, 0.045, 0.032), bog * 0.55);
    if (biomeHollow > 0.01) landAlbedo *= mix(1.0, 0.78, biomeHollow);
    surfaceRoughness = mix(surfaceRoughness, 0.16, mirror * 0.82);
    surfaceRoughness = mix(surfaceRoughness, 0.96, ash * 0.45);

    landAlbedo *= mix(1.0, 0.58, smoothstep(0.08, 1.4, waterDepth) * hydroWeight * (1.0 - interior));
    float column = mix(max(-coastH, 0.0), waterDepth, hydroWeight);
    float depth = clamp(column / 18.0, 0.0, 1.0);
    vec3 waterCol = mix(vec3(0.045, 0.16, 0.145), vec3(0.008, 0.032, 0.055), depth);
    vec3 albedo = mix(waterCol, landAlbedo, max(shore, interior));
    float waterMask = (1.0 - shore) * (1.0 - interior);
    if (waterMask > 0.0) {
        float waveA = noise(localPos * 0.07);
        float waveB = noise(localPos * 0.19 + vec3(4.2, 1.0, 8.0));
        vec3 waterN = normalize(radial + east * waveA * 0.035 + north * waveB * 0.035);
        n = normalize(mix(n, waterN, waterMask));
        surfaceRoughness = mix(surfaceRoughness, 0.08, waterMask);
    }

    if (stage == 2) {
        outColor = vec4(acesFilm(albedo * microAO * 1.35 * exposure), 1.0);
        return;
    }

