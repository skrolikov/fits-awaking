# World generation

Ground cover, PBR catalog, baking and visual diagnostics are described in [Terrain surfaces](TERRAIN_SURFACES.md).

## Geological terrain

`WorldSeed` derives independent subsystem seeds without changing the existing seed hashes. `Geology` samples sixteen seeded plate provinces directly in planet coordinates. Smooth weights from all provinces mix crystalline, sedimentary, volcanic and carbonate rock. Tangential plate motion provides static compression and extension proxies; mixed boundaries control fracture, volcanism and hardness. These are analytic fields, not a simulation of plate evolution.

The terrain pipeline is macro terrain -> geological relief and rock-dependent microgeometry -> climate atlas -> regional erosion -> updated rainfall-weighted drainage -> local wetness and ecological biomes -> materials and vegetation. Geological relief adds folded mountains, rifts, rock pillars, volcanic rises and sedimentary basins. Biome weights no longer change terrain height or microgeometry amplitude. The existing macro continents and authored valley remain; a smooth guard preserves the demonstration valley and cave. Geological relief fades continuously from zero at sea level to full strength at 80 m and does not lift the seabed.

CPU biome suitability and terrain shaders use the shared `BiomeModel.inc` equations and `BiomeCatalog.inc` definitions. Surface and volume vertices carry local ecological temperature, moisture, terrain ruggedness and shore influence alongside geological provinces, bedrock and wetness. GPU classification evaluates their interpolated values, so it matches CPU classification at vertices within floating-point precision; coarse triangles can still soften a boundary. See [Biomes](BIOMES.md) for the 24 profiles, inspection controls and current visual limits.

## Climate atlas

`ClimateField` surveys the geological terrain on a fixed 128 by 65 longitude/latitude lattice with periodic longitude and shared poles. The largest below-sea-level connected component, measured with latitude-dependent cell area, supplies ocean evaporation. Disconnected depressions do not become ocean sources. The atlas is cached per thread by seed and radius; camera motion and terrain LOD do not affect it.

Seeded prevailing wind belts transport humidity with 96 fixed semi-Lagrangian steps of 1800 seconds. Ocean evaporation replenishes the air. Background convection and ascent over the surveyed mountains remove vapor as precipitation, leaving less moisture downwind. The last sixteen steps supply average rainfall. Ground moisture is a precipitation-to-demand index; air humidity is a separate field. Temperature combines latitude, seeded variation and a local elevation correction. Interpolation wraps longitude, unifies both poles and projects interpolated wind back onto the local tangent plane.

Biome suitability, foliage, material shading and regional catchment runoff consume this common atlas. Terrain vertices carry sea-level temperature, ground moisture, rainfall and generated local wetness. Runtime weather uses atlas humidity and prevailing wind beneath its moving synoptic systems. Weather queries no longer evaluate vegetation or regional drainage. Rainfall in the atlas is a normalized runoff index, not instantaneous millimeters per hour.

## Regional drainage

The first drainage region is a 129 by 129 survey at 128 m spacing, spanning 16.384 km on each side near the existing valley. Its position is fixed in planet coordinates. Moving the camera and changing terrain LOD do not move or regenerate this survey. The seed and planet radius identify its bounded per-thread cache.

`Watershed` priority-floods the surveyed heights from the open boundary. Each cell records its bed, spill elevation, downstream neighbor and rainfall-weighted contributing area. Downstream links form a forest ending at boundary outlets, including on flat plateaus. Reverse traversal accumulates runoff without cycles. A below-sea-level depression is ocean only when its drainage reaches the sea without crossing higher ground; otherwise its spill elevation defines a lake.

`WorldGeneration` samples the eroded terrain before final drainage, uses lake spill levels and downstream links to lower lake beds and carve connected channel segments, and returns terrain height, generated water level/depth, wetness, cumulative erosion and loose sediment thickness. Survey borders and the demonstration cave have smooth guards. `terrainElevation`, surface meshes and `TerrainDensity` consume the same generated terrain. Surface biomes and foliage receive the resulting height and wetness. Submerged generated beds do not grow trees or grass.

## Regional erosion

`Erosion` runs twelve deterministic generation passes over the same 129 by 129 regional survey. A simultaneous thermal pass moves material from slopes exceeding a 0.65 talus grade into lower neighboring cells. A fresh priority-flood drainage forest is then calculated from the changed heights. Its downstream-first order is reversed to transport sediment from headwaters to outlets without cycles.

Transport capacity depends on rainfall-weighted contributing area and downhill grade. Unsatisfied capacity incises the bed according to rock hardness; existing loose deposits erode more readily. Surplus load deposits on gentler terrain and in ponds. Pond deposition is capped by its spill level. Both thermal and fluvial changes are bounded to 2 m per cell per pass and process; the parameters are generation controls rather than calibrated geological time steps. Routing is recomputed on every pass and once more for the final river/lake network.

The solver records heights, net height change, cumulative removed/deposited thickness, remaining loose sediment and exported solid volume. Within this fixed planar survey, the net height-volume loss equals sediment exported through its open outlets. Thermal transfers remain internal. Hardness and mobility are explicit inputs. The outermost cells are fixed; generation mobility also protects the demonstration cave and fades to zero at sea level.

At runtime, bilinear erosion corrections retain the fine geological terrain, with an additional smooth cave/border guard before final lake/channel shaping. The survey conservation budget does not include that guard blending or the later narrow-channel carving. Surface and volume vertices carry erosion and sediment values. Nearby terrain materials favor soil on deposited gentle slopes and gravel on eroded ground with little remaining sediment. This is a bounded generation prototype, not real-time erosion or a planet-wide sediment balance.

The local shallow-water grid starts from these generated water surfaces and carries additional water when it moves. Generated depth represents the catchment at equilibrium; only additional water from rain or carried excess participates in local redistribution. This prevents an equilibrium river from pumping its entire baseline volume into its neighbors every step. Generated surfaces are meshed from their sampled heights and shoreline mask rather than averaged across cells at different elevations. Dry generated vertices carry bed height into shoreline clipping; each crossing extends the wet endpoint's level to intersect that bed, so neighboring triangles agree without lifting water onto the bank. Stream surfaces steeper than a 0.25 grade remain in the drainage data but are not drawn as upright sheets; a waterfall renderer is not implemented. Water is still rendered only in the camera's local grid and below the existing 6 km altitude limit.

The coastal biome no longer adds an embankment or coastal spires. The artificial camera crater and its surrounding 215 m mound have been removed from the demonstration valley.

## Verification

From the workspace root:

```powershell
& .\Game\build.ps1 -Configuration Debug -SmokeTest
& .\Game\build.ps1 -Configuration Release -SmokeTest
& .\Game\out\release\bin\fits.exe --climate-atlas
& .\Game\out\release\bin\fits.exe --erosion-atlas
& .\Game\out\debug\bin\fits.exe --watershed-preview --validation
& .\Game\out\debug\bin\fits.exe --water-preview --validation
```

The watershed preview locates generated river and lake sites and writes `river-*.bmp` and `lake-*.bmp` beside the executable at noon, sunset and night. It waits for the requested terrain revision before capturing. The water preview captures the ocean shoreline. Both report validation errors after renderer destruction.

The climate atlas command runs without a Vulkan window and writes temperature, ground-moisture, rainfall and terrain BMP maps plus `climate-atlas.csv` beside the executable. North is at the top; longitude runs from -180 to +180 degrees. Temperature uses blue through red, moisture brown through green, and rainfall dark purple through cyan. The CSV contains normalized climate values, elevation, ocean fraction and tangent wind components.

The erosion atlas also runs without a Vulkan window. It writes `erosion-before.bmp`, `erosion-after.bmp`, `erosion-change.bmp`, `erosion-sediment.bmp`, a full-precision `erosion-survey.csv` and `erosion-budget.txt`. North is at the top. Change colors run from blue for removal through white at zero to orange for deposition, saturating at 8 m; loose sediment runs from dark to yellow, saturating at 4 m. These maps show the solver survey before final runtime guard blending and lake/channel shaping.

The unoptimized Debug smoke test allows up to eight minutes for CPU terrain and foliage generation. Its frame count, transition, upload, retirement and validation checks are unchanged; Release retains its 90 second deadline.

Tests cover normalized geological rock mixtures, seed and thread determinism, continuity at plate boundaries, cube seams and poles, deformation-driven relief, smooth coastal thresholds and shared geological factors across LODs. Drainage tests cover spill levels, inland depressions, acyclic routing, rainfall-weighted runoff conservation, flat terrain, continuity at survey cells and borders, common LOD vertices, density agreement, submerged foliage exclusion and equilibrium water with additional rainfall.

Climate tests cover ocean supply, continental drying, enhanced windward rainfall, a drier lee, isolated basins, longitude wrapping, poles, tangent wind, seed/radius cache replacement, worker determinism and common climate values in biomes, foliage and different mesh LODs.

Erosion tests cover thermal redistribution, solid-volume conservation including exports, rainfall and hardness responses, deposition at slope breaks, protected terrain, deterministic traversal and results, real regional coast/cave/border guards and common sediment values across mesh LODs.

## Current limits

Surface morphology now surveys generated height neighborhoods on a fixed sparse planet lattice. It estimates curvature, roughness and talus reception to modify loose cover; it adds no terrain deformation or moving rockfall. The renderer receives the actual four geological rock weights separately from landform province factors. See [Terrain surfaces](TERRAIN_SURFACES.md) for field resolution, cache bounds and visual diagnostics.

Mountain mesorelief uses continuous piecewise planar fields at 500, 150 and 45 m scales, with amplitudes 75, 24 and 4 m. The former 15 m displacement octave, periodic 28–52 m geometric bedding ramps and 94/147 m geometric fracture families are no longer applied to height. `RockStructure.inc` remains a subtle material-weathering helper; its relief output no longer deforms terrain.

Irregular fracture gaps use the difference between distances to the nearest two seeded sites on a jittered 180 m spatial lattice. A per-thread FIFO cache retains at most 512 cells of candidate sites. The nearest 27 candidates are normally sufficient; an omitted-cell lower bound decides when the outer ring of the 125-site neighborhood must also be checked. This avoids changing the field at cache-cell boundaries. The gap is a shape proxy, not a signed distance to a physical crack. Noise warps the query position, a weathering field localizes the cut, and rock hardness controls its nominal 7–18 m coefficient. Gap thresholds of 4 and 48 m broaden the transition for the existing mesh resolution.

A separate 210 m noise field is averaged at the query point and at offsets 180 m along both directions of the macro slope. A smaller perturbation breaks its contours. Near-zero bands lower the terrain with a nominal 15–34 m coefficient, with softer rock receiving a larger cut. These are slope-oriented procedural gullies, not a connected drainage solution or a sediment-conserving erosion simulation. Real regional erosion remains the bounded solver described above. The scenic valley's smoothed-ridge parameters are reduced to 0.025, 0.040, 0.075 and 0.120, narrowing rounded ridge shoulders while retaining the same valley layout and cave guards.

Additional deformation follows the original macro slope rather than high altitude alone. A fixed 256 m Cartesian lattice samples macro height gradients over 64 m, with smooth interpolation and a per-thread FIFO cache bounded to 8192 nodes. Each node now retains both the deformation weight and the uphill vector for the gully orientation. Seed or radius changes clear this cache. It evaluates only `macroElevation`, without recursively querying generated terrain, erosion or surface morphology. The deformation gate rises smoothly between slopes 0.01 and 0.10 in the `1 - cos(angle)` convention. It is a coarse slope envelope, not adaptive geometric error control.

The mesorelief fades in between 180 and 1250 m elevation and stays disabled within 380 m of the cave reference, fading to full strength at 950 m. Both the terrain mesh and density field evaluate this same displacement. Low coastal floors and the immediate cave area are protected. The saved review cameras currently sample roughly 9–14 m vertex spacing at their original 800 m range and 24–35 m at 2400 m. Narrow details can still alias or soften. There is no adaptive crease triangulation, tessellation or automatic preservation of every geological edge. A separate decorative rock field supplies protruding stones and compound outcrops; those meshes do not alter density or collision.

`--relief-preview --validation` captures talus, a gentler control, Highlands and the scenic massif at three saved camera poses each. The ordinary and grazing-light images, vertex/face normal views, wireframe, coverage and TAA control share the same poses. `tools/Write-TerrainShapeReview.ps1` builds `out/terrain-shape-review.html` from the preserved baseline and current `out/terrain-shape` captures. The uploaded screenshot's exact camera is unknown; these are representative diagnostic sites.

Geology is a static procedural approximation. It does not evolve continents, solve crustal mechanics, store stratigraphic layers or generate cave networks from carbonate rock. Climate is a coarse static approximation with a finite transport horizon. It does not resolve individual valleys, seasonal circulation, lake evaporation, conserved planetary water budgets or a coupled ocean/atmosphere simulation. Local rivers and lakes supply ecological wetness after drainage and do not feed back into this atlas. The authored valley and seabed floor at -42 m remain. Erosion and sediment transport run only during generation of this bounded region, without cross-region exchange, sediment grain classes, weathering, evolving soil ecology or feedback into climate. Drainage between regions, planet-wide river catchments, rainfall/evaporation balance for lake levels, arbitrary cave networks, ecological populations, world history and persistence are not implemented. The 24-biome catalog now supplies 23 surface profiles and one bounded cave profile. These profiles drive materials and vegetation; complete distinct ecosystems, unique flora for each profile and biome-specific dune, glacier or karst terrain generation remain unfinished.
