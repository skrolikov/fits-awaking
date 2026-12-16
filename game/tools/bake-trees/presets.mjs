/** FITS art-direction presets. Leaf textures are branch/spray cards — short twigs + dense fans hide sticks. */

function deciduousBase() {
  return {
    type: 'deciduous',
    bark: { textured: true, flatShading: false, textureScale: { x: 1, y: 5 } },
    branch: {
      levels: 3,
      angle: { 1: 52, 2: 48, 3: 36 },
      children: { 0: 6, 1: 4, 2: 3 },
      force: { direction: { x: 0, y: 1, z: 0 }, strength: 0.014 },
      gnarliness: { 0: 0.06, 1: 0.14, 2: 0.18, 3: 0.08 },
      length: { 0: 34, 1: 14, 2: 7.5, 3: 3.8 },
      radius: { 0: 1.35, 1: 0.72, 2: 0.58, 3: 0.7 },
      sections: { 0: 12, 1: 8, 2: 6, 3: 4 },
      segments: { 0: 10, 1: 7, 2: 5, 3: 4 },
      start: { 1: 0.38, 2: 0.14, 3: 0.05 },
      taper: { 0: 0.72, 1: 0.62, 2: 0.7, 3: 0.78 },
      twist: { 0: 0.08, 1: 0.12, 2: 0.04, 3: 0 },
    },
    leaves: {
      billboard: 'double',
      angle: 38,
      count: 26,
      start: 0.04,
      size: 2.35,
      sizeVariance: 0.28,
      aspect: 0.72,
      clusters: 2,
      flipV: true,
      roundedNormals: true,
      alphaTest: 0.4,
      tint: 0xffffff,
    },
    trellis: { enabled: false },
  };
}

function evergreenBase() {
  // Shared evergreen skeleton. Length on laterals already scales as (1 - height)
  // inside the generator — that is what builds the cone.
  return {
    type: 'evergreen',
    bark: { textured: true, flatShading: false, textureScale: { x: 1, y: 2 }, tint: 0xffffff },
    branch: {
      levels: 2,
      angle: { 1: 108, 2: 48, 3: 20 },
      children: { 0: 36, 1: 5, 2: 0 },
      force: { direction: { x: 0, y: 1, z: 0 }, strength: -0.014 },
      gnarliness: { 0: 0.03, 1: 0.07, 2: 0.05, 3: 0 },
      length: { 0: 44, 1: 16, 2: 4.2, 3: 1 },
      radius: { 0: 1.1, 1: 0.42, 2: 0.2, 3: 0.15 },
      sections: { 0: 14, 1: 9, 2: 5, 3: 3 },
      segments: { 0: 9, 1: 6, 2: 4, 3: 3 },
      start: { 1: 0.08, 2: 0.28, 3: 0.1 },
      taper: { 0: 0.85, 1: 0.82, 2: 0.9, 3: 0.9 },
      twist: { 0: 0.03, 1: 0.04, 2: 0, 3: 0 },
    },
    leaves: {
      type: 'pine',
      billboard: 'double',
      angle: 14,
      count: 12,
      start: 0.08,
      size: 2.55,
      sizeVariance: 0.18,
      aspect: 0.48,
      clusters: 2,
      flipV: true,
      roundedNormals: true,
      alphaTest: 0.28,
      tint: 0xffffff,
    },
    trellis: { enabled: false },
  };
}

function clone(obj) {
  return JSON.parse(JSON.stringify(obj));
}

function mutate(base, patch) {
  const out = clone(base);
  const apply = (target, src) => {
    for (const key of Object.keys(src)) {
      if (src[key] && typeof src[key] === 'object' && !Array.isArray(src[key])) {
        if (!target[key]) target[key] = {};
        apply(target[key], src[key]);
      } else target[key] = src[key];
    }
  };
  apply(out, patch);
  return out;
}

function ash(size) {
  const d = deciduousBase();
  if (size === 'small') {
    return mutate(d, {
      seed: 26867,
      bark: { type: 'Bark001', tint: 0xcec7be, textureScale: { x: 0.5, y: 5 } },
      branch: {
        levels: 3,
        children: { 0: 7, 1: 4, 2: 3 },
        length: { 0: 24, 1: 12, 2: 7, 3: 3.8 },
        radius: { 0: 0.9, 1: 0.55, 2: 0.48, 3: 0.65 },
        start: { 1: 0.42, 2: 0.2, 3: 0.05 },
        angle: { 1: 48, 2: 58, 3: 40 },
      },
      leaves: { type: 'ash', count: 20, size: 1.85, aspect: 0.68, clusters: 2, angle: 42 },
    });
  }
  if (size === 'large') {
    return mutate(d, {
      seed: 41201,
      bark: { type: 'Bark001', tint: 0xc8c0b4, textureScale: { x: 0.5, y: 6 } },
      branch: {
        children: { 0: 8, 1: 5, 2: 3 },
        length: { 0: 46, 1: 20, 2: 11, 3: 5 },
        radius: { 0: 1.85, 1: 0.85, 2: 0.62, 3: 0.7 },
        gnarliness: { 0: 0.05, 1: 0.16, 2: 0.2, 3: 0.1 },
      },
      leaves: { type: 'ash', count: 26, size: 2.35, aspect: 0.7, clusters: 2, angle: 40 },
    });
  }
  return mutate(d, {
    seed: 36330,
    bark: { type: 'Bark001', tint: 0xcec7be, textureScale: { x: 0.5, y: 5 } },
    branch: {
      children: { 0: 7, 1: 4, 2: 3 },
      length: { 0: 38, 1: 17, 2: 9.5, 3: 4.6 },
      radius: { 0: 1.45, 1: 0.7, 2: 0.55, 3: 0.7 },
      angle: { 1: 50, 2: 55, 3: 38 },
    },
    leaves: { type: 'ash', count: 24, size: 2.15, aspect: 0.7, clusters: 2, angle: 44 },
  });
}

function aspen(size) {
  const d = deciduousBase();
  if (size === 'small') {
    return mutate(d, {
      seed: 15110,
      bark: { type: 'Bark002', tint: 0xffffff, textureScale: { x: 1, y: 3 } },
      branch: {
        levels: 2,
        children: { 0: 9, 1: 4, 2: 0 },
        length: { 0: 28, 1: 7.5, 2: 4.5, 3: 1 },
        radius: { 0: 0.55, 1: 0.34, 2: 0.4, 3: 0.4 },
        start: { 1: 0.55, 2: 0.2, 3: 0 },
        angle: { 1: 70, 2: 36, 3: 20 },
        taper: { 0: 0.45, 1: 0.35, 2: 0.6, 3: 0.7 },
        force: { strength: 0.018 },
      },
      leaves: { type: 'aspen', count: 16, size: 1.7, aspect: 0.85, clusters: 2, angle: 28, tint: 0xfff9e2 },
    });
  }
  if (size === 'large') {
    return mutate(d, {
      seed: 22044,
      bark: { type: 'Bark002', tint: 0xffffff, textureScale: { x: 1, y: 4 } },
      branch: {
        levels: 2,
        children: { 0: 12, 1: 4, 2: 0 },
        length: { 0: 58, 1: 9, 2: 5.5, 3: 1 },
        radius: { 0: 0.85, 1: 0.4, 2: 0.45, 3: 0.4 },
        start: { 1: 0.52, 2: 0.22, 3: 0 },
        angle: { 1: 72, 2: 34, 3: 18 },
        taper: { 0: 0.4, 1: 0.28, 2: 0.65, 3: 0.7 },
        force: { strength: 0.02 },
      },
      leaves: { type: 'aspen', count: 18, size: 2.1, aspect: 0.82, clusters: 2, angle: 30, tint: 0xfff5d6 },
    });
  }
  return mutate(d, {
    seed: 18020,
    bark: { type: 'Bark002', tint: 0xffffff, textureScale: { x: 1, y: 3 } },
    branch: {
      levels: 2,
      children: { 0: 11, 1: 4, 2: 0 },
      length: { 0: 46, 1: 8, 2: 5, 3: 1 },
      radius: { 0: 0.7, 1: 0.38, 2: 0.42, 3: 0.4 },
      start: { 1: 0.54, 2: 0.22, 3: 0 },
      angle: { 1: 74, 2: 34, 3: 16 },
      taper: { 0: 0.42, 1: 0.3, 2: 0.65, 3: 0.7 },
      force: { strength: 0.016 },
      gnarliness: { 0: 0.04, 1: 0.1, 2: 0.12, 3: 0.02 },
    },
    leaves: { type: 'aspen', count: 17, size: 1.95, aspect: 0.84, clusters: 2, angle: 30, tint: 0xfff9e2 },
  });
}

function oak(size) {
  const d = deciduousBase();
  if (size === 'small') {
    return mutate(d, {
      seed: 30112,
      bark: { type: 'Bark001', tint: 0xfff691, textureScale: { x: 1, y: 8 } },
      branch: {
        children: { 0: 5, 1: 4, 2: 3 },
        length: { 0: 22, 1: 11, 2: 8, 3: 4.2 },
        radius: { 0: 1.05, 1: 0.7, 2: 0.55, 3: 0.7 },
        angle: { 1: 55, 2: 52, 3: 34 },
        start: { 1: 0.4, 2: 0.1, 3: 0.1 },
      },
      leaves: { type: 'oak', count: 18, size: 2.0, aspect: 0.78, clusters: 2, angle: 36, tint: 0xd5e1cd },
    });
  }
  if (size === 'large') {
    return mutate(d, {
      seed: 48002,
      bark: { type: 'Bark001', tint: 0xfff0c8, textureScale: { x: 1, y: 10 } },
      branch: {
        children: { 0: 7, 1: 5, 2: 4 },
        length: { 0: 42, 1: 18, 2: 12, 3: 6 },
        radius: { 0: 1.9, 1: 0.95, 2: 0.7, 3: 0.85 },
        angle: { 1: 58, 2: 50, 3: 32 },
        gnarliness: { 0: 0.04, 1: 0.12, 2: 0.2, 3: 0.12 },
        force: { strength: 0.018 },
      },
      leaves: { type: 'oak', count: 24, size: 2.45, aspect: 0.75, clusters: 2, angle: 40, tint: 0xd5e1cd },
    });
  }
  return mutate(d, {
    seed: 35729,
    bark: { type: 'Bark001', tint: 0xfff691, textureScale: { x: 1, y: 10 } },
    branch: {
      children: { 0: 6, 1: 4, 2: 3 },
      length: { 0: 34, 1: 14, 2: 10, 3: 5 },
      radius: { 0: 1.5, 1: 0.85, 2: 0.62, 3: 0.75 },
      angle: { 1: 54, 2: 52, 3: 34 },
      start: { 1: 0.42, 2: 0.12, 3: 0.1 },
      gnarliness: { 0: 0.02, 1: 0.1, 2: 0.16, 3: 0.1 },
      force: { strength: 0.016 },
    },
    leaves: { type: 'oak', count: 22, size: 2.25, aspect: 0.76, clusters: 2, angle: 38, tint: 0xd5e1cd },
  });
}

function pine(size) {
  // Tall pine: bare lower trunk, open mid laterals, needle tufts at tips (not a full cone).
  const e = evergreenBase();
  if (size === 'small') {
    return mutate(e, {
      seed: 11744,
      bark: { tint: 0xe8c4a0 },
      branch: {
        children: { 0: 16, 1: 3, 2: 0 },
        length: { 0: 42, 1: 9, 2: 4.0, 3: 1 },
        radius: { 0: 0.85, 1: 0.36, 2: 0.18, 3: 0.14 },
        start: { 1: 0.48, 2: 0.45, 3: 0.1 },
        angle: { 1: 92, 2: 36, 3: 18 },
        force: { strength: -0.006 },
        gnarliness: { 0: 0.04, 1: 0.1, 2: 0.08, 3: 0 },
      },
      leaves: { count: 8, start: 0.35, size: 2.8, aspect: 0.5, clusters: 2, angle: 10 },
    });
  }
  if (size === 'large') {
    return mutate(e, {
      seed: 44166,
      bark: { tint: 0xe8c4a0 },
      branch: {
        children: { 0: 22, 1: 4, 2: 0 },
        length: { 0: 72, 1: 14, 2: 5.2, 3: 1 },
        radius: { 0: 1.55, 1: 0.48, 2: 0.22, 3: 0.16 },
        start: { 1: 0.52, 2: 0.42, 3: 0.1 },
        angle: { 1: 88, 2: 34, 3: 16 },
        force: { strength: -0.005 },
        gnarliness: { 0: 0.04, 1: 0.12, 2: 0.08, 3: 0 },
      },
      leaves: { count: 9, start: 0.4, size: 3.2, aspect: 0.52, clusters: 2, angle: 12 },
    });
  }
  return mutate(e, {
    seed: 13977,
    bark: { tint: 0xe8c4a0 },
    branch: {
      children: { 0: 18, 1: 3, 2: 0 },
      length: { 0: 58, 1: 11, 2: 4.6, 3: 1 },
      radius: { 0: 1.2, 1: 0.42, 2: 0.2, 3: 0.15 },
      start: { 1: 0.5, 2: 0.45, 3: 0.1 },
      angle: { 1: 90, 2: 36, 3: 18 },
      force: { strength: -0.006 },
      gnarliness: { 0: 0.04, 1: 0.1, 2: 0.08, 3: 0 },
    },
    leaves: { count: 8, start: 0.38, size: 3.0, aspect: 0.5, clusters: 2, angle: 10 },
  });
}

function fir(size) {
  // Spruce/fir: wide skirt — length[1] is large; generator multiplies by (1 - height).
  const e = evergreenBase();
  if (size === 'small') {
    return mutate(e, {
      seed: 7721,
      branch: {
        children: { 0: 42, 1: 5, 2: 0 },
        length: { 0: 26, 1: 18, 2: 3.8, 3: 1 },
        radius: { 0: 0.75, 1: 0.34, 2: 0.17, 3: 0.13 },
        start: { 1: 0.04, 2: 0.2, 3: 0.08 },
        angle: { 1: 116, 2: 48, 3: 22 },
        force: { strength: -0.02 },
        gnarliness: { 0: 0.02, 1: 0.06, 2: 0.05, 3: 0 },
      },
      leaves: { type: 'pine', count: 11, start: 0.05, size: 2.2, aspect: 0.46, clusters: 2, angle: 14, tint: 0xd0e8e0 },
    });
  }
  if (size === 'large') {
    return mutate(e, {
      seed: 9913,
      branch: {
        children: { 0: 52, 1: 6, 2: 0 },
        length: { 0: 48, 1: 26, 2: 5.0, 3: 1 },
        radius: { 0: 1.35, 1: 0.46, 2: 0.2, 3: 0.15 },
        start: { 1: 0.04, 2: 0.18, 3: 0.08 },
        angle: { 1: 122, 2: 50, 3: 20 },
        force: { strength: -0.022 },
      },
      leaves: { type: 'pine', count: 13, start: 0.04, size: 2.6, aspect: 0.48, clusters: 2, angle: 16, tint: 0xc8e0d8 },
    });
  }
  return mutate(e, {
    seed: 8840,
    branch: {
      children: { 0: 46, 1: 5, 2: 0 },
      length: { 0: 38, 1: 22, 2: 4.4, 3: 1 },
      radius: { 0: 1.05, 1: 0.4, 2: 0.19, 3: 0.14 },
      start: { 1: 0.04, 2: 0.2, 3: 0.08 },
      angle: { 1: 118, 2: 50, 3: 20 },
      force: { strength: -0.021 },
    },
    leaves: { type: 'pine', count: 12, start: 0.05, size: 2.4, aspect: 0.48, clusters: 2, angle: 14, tint: 0xd0e4dc },
  });
}

function birch(size) {
  const d = deciduousBase();
  if (size === 'small') {
    return mutate(d, {
      seed: 6101,
      bark: { type: 'Bark002', tint: 0xfff8f0, textureScale: { x: 0.8, y: 4 } },
      branch: {
        levels: 2,
        children: { 0: 8, 1: 4, 2: 0 },
        length: { 0: 30, 1: 8, 2: 4.5, 3: 1 },
        radius: { 0: 0.48, 1: 0.28, 2: 0.35, 3: 0.35 },
        start: { 1: 0.58, 2: 0.18, 3: 0 },
        angle: { 1: 62, 2: 40, 3: 24 },
        taper: { 0: 0.5, 1: 0.4, 2: 0.65, 3: 0.7 },
        force: { strength: 0.012 },
        gnarliness: { 0: 0.03, 1: 0.12, 2: 0.1, 3: 0.02 },
      },
      leaves: { type: 'aspen', count: 18, size: 1.45, aspect: 0.62, clusters: 2, angle: 34, tint: 0xe8f5c8 },
    });
  }
  if (size === 'large') {
    return mutate(d, {
      seed: 6299,
      bark: { type: 'Bark002', tint: 0xfffaf4, textureScale: { x: 0.8, y: 5 } },
      branch: {
        levels: 2,
        children: { 0: 11, 1: 5, 2: 0 },
        length: { 0: 55, 1: 11, 2: 5.5, 3: 1 },
        radius: { 0: 0.72, 1: 0.34, 2: 0.38, 3: 0.35 },
        start: { 1: 0.5, 2: 0.16, 3: 0 },
        angle: { 1: 64, 2: 38, 3: 22 },
        taper: { 0: 0.48, 1: 0.36, 2: 0.65, 3: 0.7 },
        force: { strength: 0.014 },
      },
      leaves: { type: 'aspen', count: 20, size: 1.7, aspect: 0.6, clusters: 2, angle: 36, tint: 0xe4f2c0 },
    });
  }
  return mutate(d, {
    seed: 6205,
    bark: { type: 'Bark002', tint: 0xfff8f0, textureScale: { x: 0.8, y: 4 } },
    branch: {
      levels: 2,
      children: { 0: 10, 1: 4, 2: 0 },
      length: { 0: 42, 1: 9.5, 2: 5, 3: 1 },
      radius: { 0: 0.58, 1: 0.3, 2: 0.36, 3: 0.35 },
      start: { 1: 0.55, 2: 0.16, 3: 0 },
      angle: { 1: 63, 2: 38, 3: 22 },
      taper: { 0: 0.48, 1: 0.38, 2: 0.65, 3: 0.7 },
      force: { strength: 0.013 },
      gnarliness: { 0: 0.03, 1: 0.11, 2: 0.1, 3: 0.02 },
    },
    leaves: { type: 'aspen', count: 19, size: 1.55, aspect: 0.6, clusters: 2, angle: 35, tint: 0xe6f3c4 },
  });
}

function bush(variant) {
  const d = deciduousBase();
  const tints = [0xe0ffd5, 0xffc878, 0xe8a050];
  if (variant === 1) {
    return mutate(d, {
      seed: 45590,
      bark: { type: 'Bark001', tint: 0xcec7be, textureScale: { x: 0.5, y: 3 } },
      branch: {
        levels: 2,
        children: { 0: 8, 1: 5, 2: 0 },
        length: { 0: 0.2, 1: 7.5, 2: 3.8, 3: 2 },
        radius: { 0: 0.55, 1: 0.55, 2: 0.4, 3: 0.4 },
        sections: { 0: 4, 1: 7, 2: 5, 3: 3 },
        segments: { 0: 5, 1: 5, 2: 4, 3: 3 },
        start: { 1: 0.35, 2: 0.12, 3: 0 },
        angle: { 1: 48, 2: 46, 3: 30 },
        force: { strength: 0.006 },
        gnarliness: { 0: 0.05, 1: 0.16, 2: 0.14, 3: 0.08 },
        taper: { 0: 0.6, 1: 0.7, 2: 0.75, 3: 0.8 },
      },
      leaves: { type: 'aspen', count: 22, size: 2.4, aspect: 0.78, clusters: 2, angle: 42, tint: tints[0] },
    });
  }
  if (variant === 3) {
    return mutate(d, {
      seed: 47011,
      bark: { type: 'Bark001', tint: 0xc4b8a8, textureScale: { x: 0.5, y: 3 } },
      branch: {
        levels: 2,
        children: { 0: 9, 1: 5, 2: 0 },
        length: { 0: 0.18, 1: 8.5, 2: 4.2, 3: 2 },
        radius: { 0: 0.58, 1: 0.58, 2: 0.42, 3: 0.4 },
        sections: { 0: 4, 1: 7, 2: 5, 3: 3 },
        segments: { 0: 5, 1: 5, 2: 4, 3: 3 },
        start: { 1: 0.32, 2: 0.1, 3: 0 },
        angle: { 1: 44, 2: 44, 3: 28 },
        force: { strength: 0.004 },
        taper: { 0: 0.6, 1: 0.7, 2: 0.75, 3: 0.8 },
      },
      leaves: { type: 'aspen', count: 24, size: 2.55, aspect: 0.76, clusters: 2, angle: 44, tint: tints[2] },
    });
  }
  return mutate(d, {
    seed: 46220,
    bark: { type: 'Bark001', tint: 0xcec7be, textureScale: { x: 0.5, y: 3 } },
    branch: {
      levels: 2,
      children: { 0: 8, 1: 5, 2: 0 },
      length: { 0: 0.18, 1: 8, 2: 4, 3: 2 },
      radius: { 0: 0.56, 1: 0.56, 2: 0.4, 3: 0.4 },
      sections: { 0: 4, 1: 7, 2: 5, 3: 3 },
      segments: { 0: 5, 1: 5, 2: 4, 3: 3 },
      start: { 1: 0.34, 2: 0.1, 3: 0 },
      angle: { 1: 46, 2: 44, 3: 28 },
      force: { strength: 0.005 },
      taper: { 0: 0.6, 1: 0.7, 2: 0.75, 3: 0.8 },
    },
    leaves: { type: 'aspen', count: 23, size: 2.45, aspect: 0.78, clusters: 2, angle: 42, tint: tints[1] },
  });
}

function variants(factory) {
  return [
    factory('small'),
    factory('medium'),
    factory('large'),
    mutate(factory('medium'), { seed: 21011 }),
    mutate(factory('medium'), { seed: 21047 }),
    mutate(factory('large'), { seed: 21083 }),
  ];
}

export const SPECIES = [
  {
    id: 0,
    name: 'ash',
    barkFile: 'Bark001_1K-JPG_Color.jpg',
    leafFile: 'ash.png',
    presets: variants(ash),
  },
  {
    id: 1,
    name: 'aspen',
    barkFile: 'Bark002_1K-JPG_Color.jpg',
    leafFile: 'aspen.png',
    presets: variants(aspen),
  },
  {
    id: 2,
    name: 'oak',
    barkFile: 'Bark001_1K-JPG_Color.jpg',
    leafFile: 'oak.png',
    presets: variants(oak),
  },
  {
    id: 3,
    name: 'pine',
    barkFile: 'Bark003_1K-JPG_Color.jpg',
    leafFile: 'pine.png',
    presets: variants(pine),
  },
  {
    id: 4,
    name: 'bush',
    barkFile: 'Bark001_1K-JPG_Color.jpg',
    leafFile: 'aspen.png',
    presets: [bush(1), bush(2), bush(3), mutate(bush(2), { seed: 21011 }), mutate(bush(2), { seed: 21047 }), mutate(bush(3), { seed: 21083 })],
  },
  {
    id: 5,
    name: 'birch',
    barkFile: 'Bark002_1K-JPG_Color.jpg',
    leafFile: 'aspen.png',
    leafModulate: { brightness: 1.05, saturation: 1.15, hue: 20 },
    presets: variants(birch),
  },
  {
    id: 6,
    name: 'fir',
    barkFile: 'Bark003_1K-JPG_Color.jpg',
    leafFile: 'pine.png',
    leafModulate: { brightness: 0.88, saturation: 1.1, hue: -8 },
    presets: variants(fir),
  },
];
