vec3 ambient = mix(vec3(0.24, 0.27, 0.30), vec3(0.08, 0.075, 0.07), interior);
vec3 color = albedo * (ambient + diffuse * vec3(0.90, 0.86, 0.78));
color += albedo * (1.0 - land) * pow(max(dot(normal, normalize(light - normalize(relativePosition))), 0.0), 72.0) * 0.32;
color = mix(color, albedo * vec3(0.20, 0.18, 0.15), interior);
outColor = vec4(toneMap(color), 1.0);
