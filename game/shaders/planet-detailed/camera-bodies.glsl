    float distanceToCamera = length(relativePosition);
    vec3 light = normalize(length(sceneUBO.sunDirectionExposure.xyz) > 0.001 ? sceneUBO.sunDirectionExposure.xyz : sunLight.xyz);
    float exposure = max(sceneUBO.sunDirectionExposure.w, 0.25);
    int stage = clamp(int(round(sunLight.w)), 1, 11);
    vec3 view = normalize(-relativePosition);

    if (cavityWeight < -1.5) {
        vec3 radial = normalize(radialDirection);
        vec3 n = normalize(worldNormal);
        float ndotl = max(dot(n, light), 0.0);
        float landW = smoothstep(-280.0, 900.0, terrainHeight);
        float lat = abs(radial.y);
        float snowLine = mix(4300.0, 700.0, smoothstep(0.48, 0.90, lat));
        float iceW = max(smoothstep(0.94, 0.99, lat), smoothstep(snowLine, snowLine + 700.0, max(terrainHeight, 0.0)));
        vec3 ocean = vec3(0.04, 0.14, 0.26);
        vec3 ground = vec3(0.20, 0.28, 0.14);
        vec3 ice = vec3(0.84, 0.88, 0.92);
        vec3 albedo = mix(mix(ocean, ground, landW), ice, iceW);
        float cloud = smoothstep(0.42, 0.68, fbm(radial * 3.4));
        albedo = mix(albedo, vec3(0.95, 0.97, 0.98), cloud * 0.82);
        albedo = mix(albedo, vec3(0.10, 0.22, 0.16), (1.0 - cloud) * landW * 0.35);
        if (stage == 1) {
            outColor = vec4(acesFilm(vec3(0.55, 0.62, 0.70) * (0.22 + 0.78 * ndotl) * exposure), 1.0);
            return;
        }
        if (stage == 2) {
            outColor = vec4(acesFilm(albedo * exposure), 1.0);
            return;
        }
        float sunFace = dot(radial, light);
        float day = smoothstep(-0.32, 0.58, sunFace);
        day = day * day * (3.0 - 2.0 * day);
        float twilight = smoothstep(-0.62, 0.18, sunFace);
        float grazing = pow(clamp(1.0 - max(dot(radial, view), 0.0), 0.0, 1.0), 1.45);
        vec3 color = albedo * vec3(1.10, 1.02, 0.94) * ndotl * day;
        vec3 ozone = mix(vec3(0.08, 0.22, 0.55), vec3(0.32, 0.62, 1.0), 0.7);
        color += ozone * grazing * twilight * 0.42;
        float alpha = clamp(day + grazing * twilight * 0.28, 0.0, 1.0);
        float limbSoft = smoothstep(0.0, 0.28, max(dot(radial, view), 0.0));
        alpha *= mix(0.15, 1.0, limbSoft);
        outColor = vec4(acesFilm(color * exposure), alpha);
        return;
    }

    float bodyRadius = cavityWeight < -0.5 ? 174000.0 : 640000.0;
    vec3 radial = normalize(sceneUBO.earthCenterRadius.xyz + relativePosition / bodyRadius);

    vec3 east = normalize(cross(abs(radial.y) < 0.95 ? vec3(0, 1, 0) : vec3(1, 0, 0), radial));
    vec3 north = cross(east, radial);
    vec3 worldPos = terrainPosition;
    vec3 refUp = normalize(sceneUBO.earthCenterRadius.xyz + (relativePosition - terrainPosition) / bodyRadius);
    vec3 refEast = normalize(cross(abs(refUp.y) < 0.95 ? vec3(0, 1, 0) : vec3(1, 0, 0), refUp));
    vec3 refNorth = cross(refEast, refUp);
    vec2 horizonUV = vec2(dot(worldPos, refEast), dot(worldPos, refNorth));
    vec3 localPos = vec3(horizonUV.x, dot(worldPos, refUp), horizonUV.y);
    planarDerivativeX = dFdx(horizonUV);
    planarDerivativeY = dFdy(horizonUV);
    vec3 localDerivativeX = dFdx(localPos), localDerivativeY = dFdy(localPos);
    vec3 worldDerivativeX = dFdx(worldPos), worldDerivativeY = dFdy(worldPos);
    prepareTexturePatches(horizonUV);

    if (cavityWeight < -0.5) {
        vec3 baseN = normalize(mix(radial, normalize(worldNormal), 1.0 - smoothstep(45000.0, 500000.0, distanceToCamera)));
        vec3 exaggeratedN = normalize(radial + (baseN - radial) * 2.8);
        float closeTex = 1.0 - smoothstep(400.0, 18000.0, distanceToCamera);
        SurfaceSample moonGravel = sampleHorizonPlanar(horizonUV * 0.5, 19.0, 0.5);
        SurfaceSample moonRock = sampleTriplanarMaterial(worldPos, exaggeratedN, 25.0, 0.125, worldDerivativeX, worldDerivativeY);
        float slope = 1.0 - max(dot(exaggeratedN, radial), 0.0);
        float rockW = smoothstep(0.08, 0.32, slope);
        vec2 microN = mix(moonGravel.normalXY, moonRock.normalXY, rockW) * closeTex * 1.15;
        vec3 n = normalize(exaggeratedN + east * microN.x + north * microN.y);

        float regolithDetail = fbm(radial * 85.0) * 0.5 + mix(moonGravel.height, moonRock.height, rockW) * 0.5;
        float maria = smoothstep(-550.0, 220.0, terrainHeight);
        vec3 mareBasalt = vec3(0.075, 0.078, 0.085) * (0.62 + 0.68 * regolithDetail);
        vec3 highlandAnorthosite = vec3(0.18, 0.175, 0.168) * (0.65 + 0.62 * regolithDetail);
        vec3 moonAlbedo = mix(mareBasalt, highlandAnorthosite, maria);
        vec3 texTint = mix(moonGravel.albedo, moonRock.albedo, rockW);
        float lumaTex = dot(texTint, vec3(0.333));
        moonAlbedo = mix(moonAlbedo, moonAlbedo * (0.55 + lumaTex * 1.65), closeTex);
        float microAO = mix(1.0, 0.45 + 0.55 * mix(moonGravel.ao, moonRock.ao, rockW), closeTex);

        float ndotl = max(dot(n, light), 0.0);
        float ndotv = max(dot(n, view), 0.05);
        float lommelSeeliger = ndotl / max(ndotl + ndotv * 0.75, 0.05);
        float terminator = smoothstep(-0.02, 0.08, dot(radial, light));
        float shadow = sampleSunShadow(relativePosition, ndotl);
        float spaceView = smoothstep(12000.0, 90000.0, distanceToCamera);
        vec3 earthshine = vec3(0.008, 0.014, 0.024) * max(dot(n, -radial), 0.2) * microAO * mix(1.0, 0.06, spaceView);
        vec3 moonLit = moonAlbedo * (earthshine + vec3(1.55, 1.48, 1.38) * lommelSeeliger * terminator * shadow * microAO);
        outColor = vec4(acesFilm(moonLit * exposure), 1.0);
        return;
    }
