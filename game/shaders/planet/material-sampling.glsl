vec3 grassA = texture(terrainAlbedoRough, vec3(materialUv, layerA.x)).rgb;
vec3 mossA = texture(terrainAlbedoRough, vec3(materialUv, layerA.y)).rgb;
vec3 soilA = texture(terrainAlbedoRough, vec3(materialUv, layerA.z)).rgb;
vec3 rockA = texture(terrainAlbedoRough, vec3(materialUv, rockSnowA.x)).rgb;
vec3 grassB = texture(terrainAlbedoRough, vec3(materialUv, layerB.x)).rgb;
vec3 mossB = texture(terrainAlbedoRough, vec3(materialUv, layerB.y)).rgb;
vec3 soilB = texture(terrainAlbedoRough, vec3(materialUv, layerB.z)).rgb;
vec3 rockB = texture(terrainAlbedoRough, vec3(materialUv, rockSnowB.x)).rgb;
vec3 groundA = grassA * weights.x + mossA * weights.y + soilA * weights.z;
vec3 groundB = grassB * weights.x + mossB * weights.y + soilB * weights.z;
vec3 materialA = mix(groundA, rockA, rock);
vec3 materialB = mix(groundB, rockB, rock);
vec3 materialColor = mix(materialA, materialB, 1.0 - biomeShare);
vec3 landColor = materialColor * tint;
vec3 albedo = mix(vec3(0.035, 0.12, 0.20), landColor, land);
albedo = mix(albedo, texture(terrainAlbedoRough, vec3(materialUv, rockSnowA.y)).rgb * biomeShare
    + texture(terrainAlbedoRough, vec3(materialUv, rockSnowB.y)).rgb * (1.0 - biomeShare), snow);
float interior = smoothstep(0.90, 0.999, clamp(cavityWeight, 0.0, 1.0));
