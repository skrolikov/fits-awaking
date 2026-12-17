    float rawCavity = clamp(cavityWeight, 0.0, 1.0);
    bool surfaceRock = biomeHollow < -0.5;
    float normalDetail = max(rawCavity, 1.0 - smoothstep(5000.0, 100000.0, distanceToCamera));
    vec3 uploadedN = normalize(mix(radial, normalize(worldNormal), normalDetail));
    vec3 faceTangent = cross(dFdx(relativePosition), dFdy(relativePosition));
    float faceLen = length(faceTangent);
    // Degenerate screen-space derivatives (silhouette / sub-pixel pixels) can make the
    // cross product zero-length; normalizing that is undefined and yields NaN.
    vec3 faceN = faceLen > 1e-9 ? faceTangent / faceLen : uploadedN;
    if (dot(faceN, uploadedN) < 0.0) faceN = -faceN;
    float correction = max(0.25 - dot(uploadedN, faceN), 0.0) * (1.0 - rawCavity)
        * (1.0 - smoothstep(2500.0, 6000.0, distanceToCamera));
    vec3 geomN = normalize(uploadedN + faceN * correction);
    float slope = 1.0 - max(dot(geomN, radial), 0.0);
    float underground = smoothstep(0.92, 0.999, rawCavity) + rawCavity * (1.0 - smoothstep(0.05, 0.45, dot(geomN, radial)));
    float interior = clamp(underground, 0.0, 1.0);
    float planetSun = dot(radial, light);
    float goldenHour = smoothstep(-0.08, 0.14, planetSun) * (1.0 - smoothstep(0.16, 0.42, planetSun));
    float dayFactor = smoothstep(-0.16, 0.24, planetSun);

    if (stage == 7 || stage == 9) {
        vec3 debugNormal = stage == 9 ? faceN : uploadedN;
        outColor = vec4(vec3(dot(debugNormal, east), dot(debugNormal, radial), dot(debugNormal, north)) * 0.5 + 0.5, 1.0);
        return;
    }
    if (stage == 8) {
        outColor = vec4(0.55, 0.85, 0.65, 1);
        return;
    }
    if (stage == 1) {
        float clayDiff = max(dot(geomN, light), 0.0) * 0.75 + 0.22;
        outColor = vec4(acesFilm(vec3(0.52, 0.50, 0.48) * clayDiff * exposure), 1.0);
        return;
    }

    if (distanceToCamera > 18000.0 && interior < 0.01) {
        float landW = smoothstep(-120.0, 380.0, terrainHeight);
        float lat = abs(radial.y);
        float ice = terrainSnow(radial, normalize(worldNormal), terrainHeight) * landW;
        vec3 tint = biomeBlend;
        vec3 albedo = mix(vec3(0.012, 0.045, 0.095), vec3(0.085, 0.115, 0.055) * tint, landW);
        albedo = mix(albedo, vec3(0.78, 0.83, 0.90), ice);
        float cloud = smoothstep(0.48, 0.74, sampleSynoptic(radial) * 0.72 + noise(radial * 5.5) * 0.28);
        vec3 n = normalize(mix(radial, geomN, 0.25));
        float ndotl = max(dot(n, light), 0.0);
        float day = smoothstep(-0.22, 0.42, dot(radial, light));
        day = day * day * (3.0 - 2.0 * day);
        if (stage == 2) {
            outColor = vec4(acesFilm(mix(albedo, vec3(0.95), cloud * 0.8) * exposure), 1.0);
            return;
        }
        vec3 color = albedo * vec3(1.08, 1.02, 0.94) * (0.035 + ndotl * day);
        float oceanSpec = pow(max(dot(n, normalize(light + view)), 0.0), mix(180.0, 64.0, goldenHour)) * (1.0 - landW) * day;
        color += vec3(1.35, 1.22, 1.02) * oceanSpec * (0.45 + goldenHour);
        vec3 cloudLit = mix(vec3(0.05, 0.07, 0.12), mix(vec3(0.96, 0.97, 0.99), vec3(1.12, 0.78, 0.52), goldenHour * 0.7), day);
        color = mix(color, cloudLit, cloud * 0.88);
        outColor = vec4(acesFilm(color * exposure), 1.0);
        return;
    }

    if (interior >= 1.0 && stage <= 4) {
        float rockLayer, secondaryLayer, share;
        resolveBedrock(rockLayer, secondaryLayer, share);
        SurfaceSample stone;
        stone.albedo = vec3(0.24, 0.22, 0.20); stone.roughness = 1.0;
        stone.normalXY = vec2(0); stone.normalLocal = vec3(0); stone.height = 0.5; stone.ao = 1.0;
#if FITS_MAT_TIER >= 3
        vec3 localNormal = vec3(dot(geomN, refEast), dot(geomN, refUp), dot(geomN, refNorth));
        stone = sampleTriplanarMaterial(localPos, localNormal, rockLayer, 0.0, localDerivativeX, localDerivativeY);
        if (share < 0.985 && abs(rockLayer - secondaryLayer) > 0.5)
            stone = mixSurfaceShare(stone, sampleTriplanarMaterial(localPos, localNormal, secondaryLayer, 0.0, localDerivativeX, localDerivativeY), share);
        vec3 geologicalPosition = materialPosition(radial);
        RockStructure structure = rockStructure(geologicalPosition.x, geologicalPosition.y, geologicalPosition.z, terrainHeight,
            bedrockWeights.y, dot(bedrockWeights, vec4(0.95, 0.45, 0.80, 0.60)), sceneUBO.material.y);
        stone.albedo *= (1.0 - structure.joint * 0.035);
#else
        stone = mixSurfaceShare(sampleBiomePlanar(horizonUV, rockLayer, secondaryLayer), stone, share);
#endif
        vec3 albedo = stone.albedo;
        if (biomeHollow > 0.01) albedo *= mix(1.0, 0.78, biomeHollow);
        float detail = 1.0 - smoothstep(450.0, 1800.0, distanceToCamera);
        float ao = mix(1.0, clamp(stone.ao, 0.3, 1.0), detail);
        if (stage == 2) {
            outColor = vec4(acesFilm(albedo * ao * 1.35 * exposure), 1.0);
            return;
        }
        vec3 gradient = stone.normalLocal * detail;
        vec3 normal = normalize(geomN + refEast * gradient.x + refUp * gradient.y + refNorth * gradient.z);
        float lamp = (0.55 + 0.45 * max(dot(normal, view), 0.0)) * 1.6
            / (1.0 + distanceToCamera * distanceToCamera / 900.0);
        vec3 color = albedo * (vec3(0.085, 0.078, 0.068) * ao + vec3(1.05, 0.98, 0.90) * lamp);
        outColor = vec4(acesFilm(color * exposure), 1.0);
        return;
    }

