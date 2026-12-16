if (stage == 1) {
    outColor = vec4(toneMap(vec3(0.52, 0.50, 0.48) * (0.22 + diffuse * 0.78)), 1.0);
    return;
}
