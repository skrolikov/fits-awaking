# FITS: Awakening — рендер-стек (бейзлайн 16.12.2026)

Описание **того, что реально делает движок** в стабильном бейзлайне
(коммит `18f4548`). Не путать с целевой архитектурой в
[`TARGET_STRUCTURE.md`](TARGET_STRUCTURE.md) — этот файл описывает
проходы, пайплайны и шейдеры **текущего** кода.

## Порядок проходов в одном кадре

```
1. Shadows (VulkanShadows.cpp)
   - 2048x2048 depth shadow map (sun, cached)
   - local light: 6-face cube map (2 local lights max)
   - рисуется terrain + foliage (+ character) в depth-only
2. Water reflection (VulkanWater.cpp::renderWaterReflection)
   - только если eye above plane < 6 km и маска не выключена
   - рисуется в отдельную color image (planar reflection):
     terrain -> rocks -> foliage -> character -> camp -> sky (+companion)
   - итог: waterMap (sampler2D), Hi-Z глубина, waterSceneDepth
3. Hi-Z (VulkanHiZ.cpp)
   - compute-пирамида глубины (hiz.comp)
   - используется для cloud shadow / soft shadow
4. Scene (VulkanRenderer.cpp::render)
   - clear: sky-color (surface) или space-color (orbit)
   - rocks
   - terrain:
       * altitude > 45 km и stage <= 4 -> orbitPipeline_ (planet-orbit.frag)
       * stage == 8 (wire)             -> wirePipeline_
       * иначе                          -> pipeline_ (planet.frag, 1.7 KB compact)
     выбор по draw-порядку: отсортировано по расстоянию к камере
   - moon (если onMoon или alt > 25 km)
   - foliage (trees + grass, instanced)
   - character (FBX mannequin + ragdoll)
   - camp (mesh + flame)
   - sky (skyPipeline_, 2 triangles: planet + companion-диск)
   - companion (companionPipeline_, additive blend, если dist > radius+8000)
   - water (waterPipeline_ поверх, берёт waterMap + Hi-Z + scene depth)
5. Post (VulkanPostProcess.cpp)
   - loglum (exposure)
   - post.frag: tonemap + vignette (без TAA в бейзлайне)
```

## Пайплайны и шейдеры (бейзлайн)

| Pipeline            | Vertex shader   | Fragment shader        | Использование                              |
| ------------------- | --------------- | ---------------------- | ------------------------------------------ |
| `pipeline_`         | `planet.vert`   | `planet.frag` (1.7 KB) | **F2 surface terrain** (компактный)         |
| `orbitPipeline_`    | `planet.vert`   | `planet-orbit.frag`    | F1 orbit terrain (alt > 45 km)              |
| `wirePipeline_`     | `planet.vert`   | `planet.frag`          | stage 8 (wireframe, line mode)              |
| `rockPipeline_`     | `rock.vert`     | `rock.frag`            | rocks / outcrops                            |
| `foliagePipeline_`  | `foliage.vert`  | `foliage.frag`         | trees                                       |
| `grassPipeline_`    | `grass.vert`    | `grass.frag`           | grass clumps                                |
| `skyPipeline_`      | `sky.vert`      | `sky.frag`             | atmosphere + sun + moon + companion disc    |
| `companionPipeline_`| `planet.vert`   | `companion.frag`       | companion planet (additive)                 |
| `waterPipeline_`    | `water.vert`    | `water.frag`           | water surface mesh + reflection             |
| `characterPipeline_`| `character.vert`| `character.frag`       | mannequin                                   |
| `campPipeline_`     | (mesh)          | `campfire.frag`        | camp mesh                                   |
| `flamePipeline_`    | `flame.vert`    | `flame.frag`           | camp fire                                   |
| `shadowTerrainPipeline_`  | `planet.vert`  | (depth only)           | shadow pass terrain                         |
| `shadowFoliagePipeline_`  | `foliage.vert` | `foliage-shadow.frag`  | shadow pass foliage                         |
| `shadowRockPipeline_`     | `rock.vert`    | (depth only)           | shadow pass rocks                           |
| `shadowCharacterPipeline_`| `character.vert` | (depth only)         | shadow pass character                       |
| `shadowCampPipeline_`     | (mesh)         | (depth only)           | shadow pass camp                            |
| `hizPipeline_`      | —              | `hiz.comp`             | Hi-Z compute                                |
| `loglumPipeline_`   | `post.vert`    | `loglum.frag`          | exposure                                    |
| `postPipeline_`     | `post.vert`    | `post.frag`            | tonemap + vignette                          |
| `uiPipeline_` (VisorOverlay) | `ui.vert` | `ui.frag`             | diegetic HUD, visor menu                    |

**`planet-detailed.frag` в бейзлайне не рендерится по умолчанию.** Он
существует в дереве, компилируется в `.spv`, и доступен через флаг
**`--pbr`** (выкл по умолчанию). Флаг включает lazy-сборку
`detailedPipeline_` и переключение на него в `render()`. **Эксперимент
на Intel Arc (17.12.2026): пайплайн собирается (131 мс), но на рендере
поверхности драйвер сбрасывает GPU — `VK_ERROR_DEVICE_LOST`.** Это
твёрдая потеря устройства, не ловится try/catch. Поэтому **по умолчанию
флаг выключен** и baseline остаётся стабильным. См.
`docs/agents/DECISION_LOG.md` O-001.

## Descriptor set (set 0, `cloudSet_`)

Единый set для большинства пайплайнов (terrain, water, rocks, foliage,
character, camp, companion). Биндинги:

| Binding | Тип              | Суть                                    |
| ------- | ---------------- | --------------------------------------- |
| 0       | `sampler2D`      | cloudCover                              |
| 1       | `sampler2DArray` | shadowMap (sun, 2048²)                  |
| 2       | UBO              | SceneUBO (cascadeVP[3], sun, earth, moon, fog, local lights[2], hydro, material) |
| 3       | `sampler2DArray` | terrainAlbedoRough                      |
| 4       | `sampler2DArray` | terrainNormalHeightAo                   |
| 5       | `sampler2DArray` | grassAlbedo                             |
| 6       | `sampler2DArray` | localShadowMap (6-face)                 |
| 8       | `sampler2D`      | waterMap (reflection)                   |
| 9       | `sampler2D`      | Hi-Z depth                              |
| 10      | `sampler2D`      | waterSceneDepth                         |
| 12      | UBO              | WaterViewUniforms                       |

`skyPipelineLayout_` — отдельный layout, но тот же `cloudSet_`.
`foliagePipelineLayout_` — отдельный layout для instancing.

## Push constants (terrain, vertex stage)

```cpp
struct PushConstants {
    glm::mat4 viewProjection;
    glm::vec4 patchRelative;   // xyz = camera-relative chunk origin, w = LOD level (F3)
    glm::vec4 patchDirection;  // xyz = radial direction, w = planet radius
    glm::vec4 sunDirection;    // xyz = sun, w = render stage (1..13)
};
```

128 байт. Фрагментный шейдер читает `sunLight.w` как stage для diagnostic
path-ов (1=GEO, 2=MAT, 3=LIT, 4=FULL, 12=biome role, 13=albedo only).

## Координатная модель

- **CPU:** `double` (`glm::dvec3`) для всех мировых позиций, камеры,
  планетных центров.
- **GPU:** `float` относительно камеры. `VulkanRenderer` вычитает
  `camera.position` в `double` до конверсии patch origins в `float`
  (`cameraRelative(world, camera)`).
- **Depth:** reversed Z (`D32_SFLOAT`, clear 0.0, `VK_COMPARE_OP_GREATER_OR_EQUAL`).
- **Планета:** origin в центре Земли. Companion-планета и луна — на
  кеплеровских кругах (kinematic, не n-body).

## Что НЕ в бейзлайне

- TAA — нет (только tonemap + vignette в `post.frag`).
- Shadow cascades — нет (один 2048²-мап + 6-face local).
- Mesh shaders — нет.
- GPU-driven culling — нет (CPU frustum + distance sort в `VulkanRenderer.cpp`).
- `planet-detailed.frag` — скомпилирован в `.spv`, но не привязан к
  пайплайну. **Не включать обратно без проверки на Intel Arc TDR.**

## Известные проблемы

1. **Орбитальная картинка чёрная/белая** — `planet-orbit.frag` требует
   отдельной работы. Ф1 стабильно 480–500 FPS, но визуал — placeholder.
2. **CPU-пауза при входе на поверхность** — генерация 384 чанков
   занимает 6.3–7.0 с (один `std::jthread`, коалесценция mailbox-а).
   Оптимизация — в `docs/agents/DECISION_LOG.md` как открытая задача.
3. **`Water reflection`** — при eye < 6 km рисует полный сцен в
   reflection-тарт (terrain + foliage + rocks + character + sky). Стабильно,
   но ~3 ms GPU. Кандидат на mip-кач или skip по углу при масштабировании.

## Диагностика (как читать smoke-лог)

```
Creating terrain graphics pipeline          <- pipeline_ (planet.frag) — НОРМА
Created terrain graphics pipeline in X ms   <- X должно быть < 5 ms
Creating terrain PBR graphics pipeline      <- АГЕНТСКИЙ БИНАРНИК, пересобрать!
Terrain #N: 384 chunks, LOD 13, ...         <- surface-ready
Foliage: 49324 trees ...                    <- upload done
Water reflection: active | eye above plane  <- reflection pass активен
Screenshot: .../smoke-surface.bmp           <- кадр снят
Shutdown: N frames, M validation errors     <- M должно быть 0
```

Если в логе есть `terrain PBR` — **бинарник старше исходников**. Лечится
touch-ом всех `.cpp/.h/.glsl` (см. `STABLE_BASELINE.md`).
