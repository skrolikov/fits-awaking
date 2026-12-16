# Biome profiles

The native engine has 24 stable biome IDs: 23 surface profiles and The Hollow for the bounded demonstration cave. `src/world/BiomeCatalog.inc` defines their climate preferences, vegetation, material palettes, soil retention and diagnostic colors. Existing IDs 0–11 retain their meaning. Ocean is separate from these profiles.

| ID | Profile | Surface character |
| --- | --- | --- |
| 0 | The Highlands | Exposed uplands, thin soil, sparse conifers |
| 1 | The Spires | Hot dry geological province, pale ground, sparse shrubs |
| 2 | The Elderwood | Moist broadleaf woodland, litter and moss |
| 3 | Frostlands | Cold dry ground, sparse vegetation, climatic snow |
| 4 | Ashlands | Volcanic province, dark rock and little vegetation |
| 5 | Verdant Wilds | Warm wet woodland, taller broadleaf trees |
| 6 | The Mire | Wet gentle terrain, organic ground and mixed vegetation |
| 7 | Redlands | Dry rugged sedimentary province, exposed reddish ground |
| 8 | Sunfields | Warm grassy terrain, open woodland |
| 9 | Shattered Coast | Shore influence, pale ground and sparse shrubs |
| 10 | Mirrorlands | Dry flat salt-province ground, almost no vegetation |
| 11 | The Hollow | Existing bounded cave, exposed underground rock |
| 12 | Boreal Taiga | Cool moist conifer woodland |
| 13 | Tundra | Cold ground, low shrubs and limited grass |
| 14 | Glacial Crown | Cold snow-covered ground, no trees |
| 15 | Dry Steppe | Dry grassland, very sparse shrubs |
| 16 | Golden Savanna | Warm open grassland with sparse trees |
| 17 | Dune Sea | Hot dry pale soil, very little vegetation |
| 18 | Stone Desert | Dry rugged ground, thin soil and exposed rock |
| 19 | Cloud Forest | Moist rugged woodland with mixed existing species |
| 20 | Temperate Rainforest | Cool wet woodland with taller trees and moss |
| 21 | Windward Heath | Cool exposed ground with low shrubs |
| 22 | Limestone Karst | Carbonate province, light rock and patchy soil |
| 23 | Tidal Marsh | Warm moist gentle coast, low vegetation and wet ground |

## Distribution and rendering

`BiomeModel.inc` supplies the same suitability equations to C++ and GLSL. Temperature and moisture come from the existing climate atlas at the generated terrain elevation. Ruggedness comes from the fixed macro-slope field and geological fractures, rather than camera LOD. Geological provinces distinguish volcanic, sedimentary, salt and spire regions; carbonate bedrock supports the karst profile. Smooth shore influence divides coastal ground between coast and marsh. Volcanic suitability does not require hot weather.

There is no sequence of flat height bands for the catalog. Elevation still affects local climate, alpine suitability, the shore and snow. Suitability weights remain continuous; the dominant profile can change at their crossing. The shader samples at most two palettes and fades a changing second candidate against the third score. Far terrain receives interpolated RGB biome tint rather than interpolated numeric IDs.

Surface and cave meshes upload four ecological drivers per vertex alongside existing geology, bedrock and wetness. The shader evaluates the shared model on interpolated drivers. Exact vertex reconstruction is tested across mesh resolutions; coarse triangle interpolation can still soften small boundaries. This is not pixel-for-pixel identity with CPU point sampling everywhere.

Each profile selects six roles from the 43-layer PBR pack and varies soil retention and vegetation support. Rock material continues to follow actual bedrock mixtures. Icecap adds cold snow support. Vegetation varies density, grass selection, tree species compatibility and height; tree stands have clustered density with clearings. Soil depth and submerged terrain suppress plant placement. The authored demonstration valley retains its vegetation guard. Tree survival uses local temperature rather than a fixed altitude cutoff.

## Forest structure

Tree candidate cells now use a fixed 18 by 18 grid at every camera height. Placement no longer shifts toward a hardcoded valley axis above 120 m. A separate random test thins distant candidates smoothly between 700 and 2400 m before expensive ground and ecological queries. This retains a denser near forest within the existing instance budget; distance thinning and budget exhaustion can still change the active subset as the camera moves.

`ForestModel.inc` shares the scalar stand pattern and crown proportions with GLSL. World-fixed seeded noise supplies roughly 250 m stands and 588 m openings. A smaller 36 m field groups understory. Dense stands boost compatible mature-tree density; openings remain. The near field adds shrubs and saplings within 180 m and below 800 m camera clearance. It reserves at most 2000 existing tree-budget slots, or one eighth of the budget when smaller. These instances reuse Bush and compatible tree meshes at 0.85–2.75 m and 2–5 m heights. They count toward the existing tree total and are also reported separately as understory.

Four source scans extend the pack: Grass001 for living cover in openings, Ground045 for dark organic soil, Ground047 for moss and litter, and Ground001 for cooler mossy ground. Only woodland palettes use the new forest substrates. The material evaluates the same seeded stand/opening fields in float planet coordinates to blend living cover into broad openings. This is a litter-distribution heuristic, not accumulation under exact individual crowns or simulated decomposition.

Crown width varies by species and instance orientation seed. The vertex transform preserves random yaw when applying lean, and the same geometry transform is used in sunlight, reflection and shadow passes. Tree LOD uses the batch's actual maximum height rather than treating saplings as 20 m trees. Leaf shadows now use an alpha-tested fragment shader matching visible leaf cutouts; the former 0.42 shadow-only canopy contraction has been removed. Shadows remain limited to the existing local range and resolution.

## Inspecting the result

In an ordinary game session, PageDown/PageUp visit saved representative surface locations. B toggles the biome diagnostic view; 4 restores full rendering. F4/F5 visit the existing cave. The saved locations are camera bookmarks for the default seed 4550, not manually placed biome regions. The engine verifies a bookmark's current dominant profile before visiting it.

```powershell
& .\Game\out\release\bin\fits.exe --biome-atlas
& .\Game\out\release\bin\fits.exe --biome-preview --validation
& .\Game\out\release\bin\fits.exe --forest-preview --validation
```

The atlas command runs without a Vulkan window. It surveys 256 by 128 planet directions, reports approximate area fractions weighted by latitude, and refines coast crossings to locate narrow shoreline habitats. It writes `biome-atlas.bmp`, `biome-transitions.bmp` and `biome-sites.csv` beside the executable. Fractions include ocean in their denominator. Narrow refined coastal sites need not occupy a sample in the coarse area estimate. Representative confidence is the normalized full suitability weight, not a visual-quality score. CSV columns after elevation describe catalog preferences and vegetation/material multipliers, rather than measured conditions or cover percentages at the representative point.

The preview regenerates the atlas, waits for each requested terrain revision, selects local daylight, and writes native overview, ground and biome-map BMP captures for every found surface profile. Its logged tree and grass counts describe resident streamed instances, including neighboring habitats. The logged biome-map GPU time is diagnostic-view time, not full-scene performance. Validation is checked after renderer destruction.

The forest preview uses the packaged sites without rerunning the atlas. It visits Elderwood, Verdant, Taiga, Cloud Forest and Temperate Rainforest, plus Steppe as an open-land control. Both previews also capture ground views without directional shadows for these six sites. `& .\Game\tools\Write-BiomeReview.ps1` builds the local biome report with a comparison slider when the preserved `out/forest-before` captures and current native captures are available.

To update packaged bookmarks after changing the default generation, copy the regenerated `Game/out/release/bin/biome-sites.csv` to `Game/assets/biomes/default-sites.csv`, then rebuild. CMake copies this small file beside each executable. Generation does not depend on these bookmarks.

After the native preview and smoke test, run `& .\Game\tools\Write-BiomeReview.ps1` to regenerate `Game/out/biomes-review.html`. The local report embeds survey metadata and links directly to native BMP captures. It does not need a server or external packages.

## Profiling and presentation

`--profile --validation` compares component masks as well as forced shadow updates. Disabling post effects still resolves HDR to the display and transitions color/depth images for the next frame. It disables temporal blending and tone mapping and invalidates temporal history. Skipping the entire resolve previously left incorrect image layouts when switching masks; the profiler now checks this path too.

The Release profile on the local AMD integrated GPU at 1280 by 800 measured about 84 ms GPU time for the default ground-overlook full scene, with about 55 ms in terrain. Forcing shadow-map updates every frame measured about 10 ms for the shadow pass; ordinary stationary frames reuse the cached map. These are timings for that one diagnostic scene, not a frame-rate claim for every biome. Accurate leaf cutouts cost more when the map is refreshed. Material shading remains a substantial performance limit on this device.

## Visual scope

This stage expands procedural ecological and material profiles. It reuses seven existing tree species and the current grass library. Savanna does not yet have unique acacias, the wet forests have no new tropical plant library, and heath has no dedicated flowering heather assets. Dune Sea does not add dune geometry or sand transport; Glacial Crown does not simulate glaciers; Limestone Karst does not create a planet-wide cave network; Tidal Marsh has no tide simulation. Forest succession, ecological populations, terrain persistence and biome-specific fauna are absent.

The [concept art](../Concept%20-%20Arts/Arts/) remains a visual reference. Current geometry resolution, tree models, atmospheric depth and biome-specific landmarks still limit resemblance to it. Understory reuses scaled existing meshes; there are no new dedicated fern, bramble or deadwood models, no plant collisions and no ecological succession. Distinct profiles and forest structure are a foundation for developing individual landscapes, not a claim that all 24 are finished ecosystems.
