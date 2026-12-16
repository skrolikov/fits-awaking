vec3 radial = normalize(radialDirection);
vec3 normal = normalize(mix(radial, normalize(worldNormal), 0.72));
vec3 light = normalize(sunLight.xyz);
float land = smoothstep(-90.0, 170.0, terrainHeight);
float latitude = abs(radial.y);
float snowLine = mix(4200.0, 650.0, smoothstep(0.50, 0.91, latitude));
float snow = max(smoothstep(0.94, 0.99, latitude),
    smoothstep(snowLine, snowLine + 500.0, max(terrainHeight, 0.0))) * land;
float diffuse = max(dot(normal, light), 0.0);
