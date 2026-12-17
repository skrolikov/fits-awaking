    float moisture = clamp(climaticFields.y - slope * 0.35 + climaticFields.w * 0.30, 0.0, 1.0);
    float temperature = climaticFields.x - max(terrainHeight - 400.0, 0.0) / 4200.0;
    float materialSlope = clamp(1.0 - max(dot(uploadedN, radial), 0.0), 0.0, 1.0);
    vec3 localN = vec3(dot(geomN, refEast), dot(geomN, refUp), dot(geomN, refNorth));
    if (!surfaceRock && biomeHollow <= 0.45) {
        vec3 selection;
        resolveCatalogBiome(biomeEnvironment, geologicalProvinces, bedrockWeights.w, climaticFields.w, terrainHeight, selection, shadeSurface);
        shadePrimary = selection.x; shadeSecondary = selection.y; shadeShare = selection.z;
    }
    else { shadePrimary = 0.0; shadeSecondary = 0.0; shadeShare = 1.0; }
    if (biomeHollow > 0.45) { shadePrimary = 11.0; shadeSecondary = 11.0; shadeShare = 1.0; }
    if (stage == 11) {
        outColor = vec4(mix(biomeMapColor(shadeSecondary), biomeMapColor(shadePrimary), shadeShare), 1);
        return;
    }
    float grassL, mossL, soilL, gravelL, rockL, snowL;
    float grassB, mossB, soilB, gravelB, rockB, snowB;
    surfaceLayers(shadePrimary, grassL, mossL, soilL, gravelL, rockL, snowL);
    surfaceLayers(shadeSecondary, grassB, mossB, soilB, gravelB, rockB, snowB);
    vec3 geologyPosition = materialPosition(radial);
    float landform = surfaceRock ? 0.0 : clamp(0.65 - terrainMicroRelief(radial * bodyRadius) * 0.07, 0.0, 1.0);
    float vegetationPatches = surfaceRock ? 0.0 : noise(geologyPosition * 0.027) * 0.65 + noise(geologyPosition * 0.09) * 0.35;
    float soilDepth = surfaceRock ? 0.0 : surfaceSoilDepth(materialSlope, landform, moisture, erosionFields.y, erosionFields.x, geologicalProvinces.y) * shadeSurface.x;
    float shapeConfidence = clamp(morphologicalFields.w, 0.0, 1.0);
    float concavity = morphologicalFields.x * shapeConfidence;
    float talus = morphologicalFields.y * shapeConfidence;
    if (stage == 6) {
        outColor = vec4(0.10 + max(-concavity, 0.0) * 0.80, 0.10 + talus * 0.90,
            0.10 + max(concavity, 0.0) * 0.80, 1.0);
        return;
    }
    float shapeDetail = 1.0 - smoothstep(2000.0, 4000.0, distanceToCamera);
    talus *= shapeDetail;
    soilDepth = surfaceRegolithDepth(soilDepth, materialSlope, concavity * shapeDetail, talus);
    RockStructure structure = rockStructure(geologyPosition.x, geologyPosition.y, geologyPosition.z, terrainHeight,
        bedrockWeights.y, dot(bedrockWeights, vec4(0.95, 0.45, 0.80, 0.60)), sceneUBO.material.y);
    float rockShare;
    resolveBedrock(rockL, rockB, rockShare);
    float snowCover = terrainSnow(radial, uploadedN, terrainHeight);
    float retention = 1.0 - smoothstep(0.04, 0.30, materialSlope);
    float rockRelief = materialMetrics(rockL).y;
    float groundRelief = materialMetrics(soilL).y;
    float completeGroundDepth = rockRelief + groundRelief * 0.5 + 0.025
        + (1.0 - retention) * rockRelief * 0.35;
    bool snowOccludes = snowCover >= 1.0 && interior <= 0.0;
    bool buriedRock = !surfaceRock && interior < 0.001 && soilDepth > completeGroundDepth;
    SurfaceSample rock;
    rock.albedo = vec3(0); rock.roughness = 1.0; rock.height = 0.5; rock.ao = 1.0;
    rock.normalXY = vec2(0); rock.normalLocal = vec3(0);
    bool detailedMaterials = sceneUBO.material.x >= 0.5;
    if (detailedMaterials && !buriedRock && !snowOccludes) {
#if FITS_MAT_TIER >= 3
        rock = sampleTriplanarMaterial(localPos, localN, rockL, 0.0, localDerivativeX, localDerivativeY);
        if (rockShare < 0.985 && abs(rockL - rockB) > 0.5)
            rock = mixSurfaceShare(rock, sampleTriplanarMaterial(localPos, localN, rockB, 0.0, localDerivativeX, localDerivativeY), rockShare);
        rock.albedo *= 1.0 - structure.joint * 0.035;
        rock.roughness = min(1.0, rock.roughness + structure.joint * 0.03);
#elif FITS_MAT_TIER == 2
        rock = sampleTriplanarMaterial(localPos, localN, rockL, 0.0, localDerivativeX, localDerivativeY);
        rock.albedo *= 1.0 - structure.joint * 0.035;
        rock.roughness = min(1.0, rock.roughness + structure.joint * 0.03);
#elif FITS_MAT_TIER == 1
        rock = mixSurfaceShare(sampleBiomePlanar(horizonUV, rockL, rockB), rock, rockShare);
#else
        rock = sampleBiomePlanar(horizonUV, rockL, rockL);
#endif
    }
    SurfaceSample ground = rock;
#if FITS_MAT_TIER >= 3
    if (detailedMaterials && soilDepth > 0.0 && !snowOccludes && interior < 0.999 && !surfaceRock)
        ground = sampleSlopeMaterial(horizonUV, localPos, localN, materialSlope,
            soilL, soilB, localDerivativeX, localDerivativeY);
#else
    if (detailedMaterials && soilDepth > 0.0 && !snowOccludes && interior < 0.999 && !surfaceRock) {
        ground = sampleBiomePlanar(horizonUV, soilL, soilB);
#if FITS_MAT_TIER == 0
        ground = mixSurfaceShare(sampleBiomePlanar(horizonUV, soilL, soilL), ground, 0.5);
#endif
    }
#endif
    SurfaceCoverInput coverInput;
    coverInput.slope = materialSlope;
    coverInput.moisture = moisture;
    coverInput.temperature = temperature;
    coverInput.soilDepth = soilDepth;
    coverInput.rockHeight = rock.height;
    coverInput.groundHeight = ground.height;
    coverInput.rockRelief = materialMetrics(rockL).y;
    coverInput.groundRelief = materialMetrics(soilL).y;
    coverInput.erosion = erosionFields.x;
    coverInput.sediment = erosionFields.y;
    coverInput.vegetation = mix(0.65, 1.0, smoothstep(0.20, 0.80, vegetationPatches)) * (1.0 - geologicalProvinces.y * 0.9) * shadeSurface.y;
    coverInput.shelter = clamp(0.35 + moisture * 0.65 - materialSlope, 0.0, 1.0);
    coverInput.shore = (1.0 - smoothstep(4.0, 35.0, terrainHeight)) * (1.0 - smoothstep(0.1, 0.3, materialSlope));
    coverInput.snow = max(snowCover, biomeOf(14.0) * (1.0 - smoothstep(-0.30, 0.05, temperature))
        * (1.0 - smoothstep(0.25, 0.65, materialSlope)));
    coverInput.cavity = interior;
    coverInput.talus = talus;
    float coverFill = soilDepth + (ground.height - 0.5) * coverInput.groundRelief
        - (rock.height - 0.5) * coverInput.rockRelief
        - (1.0 - retention) * coverInput.rockRelief * 0.35;
    coverInput.filterWidth = min(coverInput.rockRelief * 0.5, fwidth(coverFill));
    SurfaceCover covers = evaluateSurfaceCover(coverInput);
    if (stage == 5) {
        outColor = vec4(vec3(0.24, 0.27, 0.30) * covers.rock + vec3(0.5, 0.22, 0.07) * covers.soil
            + vec3(0.7, 0.5, 0.2) * covers.gravel + vec3(0.08, 0.65, 0.10) * covers.grass
            + vec3(0.10, 0.35, 0.25) * covers.moss + vec3(0.95, 0.97, 1.0) * covers.snow, 1.0);
        return;
    }

#if FITS_MAT_TIER >= 3
    if (!detailedMaterials) {
        if (covers.rock > 0.001) {
            rock = sampleTriplanarMaterial(localPos, localN, rockL, 0.0, localDerivativeX, localDerivativeY);
            if (rockShare < 0.985 && abs(rockL - rockB) > 0.5)
                rock = mixSurfaceShare(rock, sampleTriplanarMaterial(localPos, localN, rockB, 0.0, localDerivativeX, localDerivativeY), rockShare);
            rock.albedo *= 1.0 - structure.joint * 0.035;
            rock.roughness = min(1.0, rock.roughness + structure.joint * 0.03);
        }
        if (covers.soil > 0.001)
            ground = sampleSlopeMaterial(horizonUV, localPos, localN, materialSlope,
                soilL, soilB, localDerivativeX, localDerivativeY);
    }
#endif

    vec3 mesoNormal = vec3(0);
#if FITS_MAT_TIER >= 3
    float macroRockWeight = (sceneUBO.material.x < 0.5 ? 0.0 : 0.35) * (1.0 - smoothstep(0.0, 0.5, interior));
    if (covers.rock > 0.01 && macroRockWeight > 0.001) {
        SurfaceSample macroRock = sampleTriplanarMaterial(localPos, localN, rockL, 1.0 / (materialMetrics(rockL).x * 12.0), localDerivativeX, localDerivativeY);
        if (rockShare < 0.985 && abs(rockL - rockB) > 0.5) {
            SurfaceSample secondaryMacro = sampleTriplanarMaterial(localPos, localN, rockB, 1.0 / (materialMetrics(rockB).x * 12.0), localDerivativeX, localDerivativeY);
            macroRock.albedo = mix(secondaryMacro.albedo, macroRock.albedo, rockShare);
            macroRock.normalLocal = mix(secondaryMacro.normalLocal, macroRock.normalLocal, rockShare);
            macroRock.ao = mix(secondaryMacro.ao, macroRock.ao, rockShare);
        }
        rock.albedo = mix(rock.albedo, macroRock.albedo, macroRockWeight);
        mesoNormal = macroRock.normalLocal * 0.75 * covers.rock;
    }
#endif
