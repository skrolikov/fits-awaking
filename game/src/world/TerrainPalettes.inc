#define FITS_BIOME(id, tag, name, t, tw, m, mw, e, ew, r, rw, trees, grass, height, species, salt, soil, green)
#define FITS_BIOME_TINT(id, r, g, b, mr, mg, mb)
#define FITS_BIOME_PALETTE(id, grass, moss, soil, gravel, rock, snow) FITS_PALETTE(id, grass, moss, soil, gravel, rock, snow)
#include "BiomeCatalog.inc"
#undef FITS_BIOME
#undef FITS_BIOME_TINT
#undef FITS_BIOME_PALETTE