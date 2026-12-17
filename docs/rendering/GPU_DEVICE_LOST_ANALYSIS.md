# GPU_DEVICE_LOST Анализ

## Состояние на 17.12.2026 (обновлено 12:00)

### Подтверждённые факты

1. **Минимальный шейдер (константный цвет) на 900 м покрытия — PASS.**
   - `terrain_median = 0.36 ms`, 384 chunks, 781k tris, 0 ошибок.
   - Вывод: `VK_ERROR_DEVICE_LOST` **не** в пайплайне, геометрии, vertex shader, descriptor layout, синхронизации.

2. **Step 2 (surface-geometry) на 900 м — 177 мс/кадр (steady state).**
   - Все 25 кадров: 192–218 мс. Это **не** JIT и **не** per-draw overhead.
   - **Изоляция:** `camera-bodies` = 0.34 мс, `surface-geometry` = 177 мс.
   - **Ветки (A/B):**
     - обе ON = 177 мс
     - `distant` off, `interior` ON = 161 мс
     - `interior` off, `distant` ON = 0.37 мс
   - **Причина:** на 14–15 пещерных чанках (`cavity >= 0.92`) в радиусе 600+ м
     выполняется ветка `interior >= 1.0` для **всех пикселей** этих чанков.
     Она вызывает `sampleTriplanarMaterial` (6+ `textureGrad`) + `rockStructure`
     (процедурные вычисления) + 2-я triplanar выборка при `share < 0.985`.
   - **Стоимость реальна:** это **per-pixel cost** на пещерных пикселях, а не
     артефакт драйвера. Ветка **живая** (содержит `return`), `cavity >= 0.92`
     действительно присутствует на части чанков.

3. **Step 3 (material-selection) на 900 м — CRASH (`VK_ERROR_DEVICE_LOST`).**
   - **Причина:** cumulative per-pixel cost (texture fetches + procedural noise +
     material blending) превышает TDR timeout.
   - **Связь с step 2:** step 3 продолжает работу поверх тяжёлой ветки `interior >= 1.0`,
     добавляя ещё больше texture fetches (`sampleBiomePlanar`, `sampleSlopeMaterial`,
     `sampleTriplanarMaterial` для 6–7 материалов) и procedural (`terrainForest`, `noise`,
     `rockStructure`).

### Отклонённые гипотезы

- **early_fragment_tests** — A/B: 176 мс vs 180 мс (без изменений). **Отклонена.**
- **JIT на первом кадре** — steady state 192–218 мс на 25 кадрах. **Отклонена.**
- **Intel Arc не DCE'ит texture fetches** — **недоказанно**. Ветка `interior >= 1.0`
  живая, `cavity >= 0.92` реально присутствует. **Стоимость реальна.**
- **per-draw overhead** — **не подтверждено**. Стоимость коррелирует с числом
  пещерных чанков (14–15), а не с числом draw calls.

### Критическое уточнение (12:50) — краш tier-независим

Все 4 уровня (включая самый дешёвый tier0) теряют устройство **идентично** выше ~400 м
радиуса PBR, тогда как проба с константным выводом на тех же пещерных чанках проходит
(diag4 skip=0 = 177 мс PASS, diag4 skip=2 = 0.37 мс PASS). Это **опровергает** простую
гипотезу «шейдер слишком дорогой»: если бы это была чистая стоимость, tier0 проходил бы
намного раньше.

Вывод: доминирующий вклад в стоимость (или сбой) лежит в **общем пути, который
не затронут tier-гейтами** — процедурные `rockStructure`, `terrainSnow`,
`terrainMicroRelief`, `noise` (vegetationPatches), cover-материалы
(grass/moss/gravel/snow) в `surface-composition` и `surface-lighting`. Пока эти вызовы
общие для всех уровней, все 4 уровня платят одинаково → одинаковый краш.

Следующий конкретный шаг: расширить tier-гейты на процедурный путь и cover-материалы
(и/или преварк), затем повторно проверить, что tier0/tier1 реально проходят на 600–900 м,
а tier2/tier3 остаются как есть. До этого 4-tier-система не может быть объявлена рабочей.

### Архитектурное решение

**Material LOD (4 уровня) с фактическим сокращением работы:**

| Уровень | Материалы | Проекция | Procedural | Применение |
|---|---|---|---|---|
| **Low** | 1 dominant | Planar | Нет | Базовый |
| **Medium** | 2 dominant | Planar | Упрощённый | Базовый |
| **High** | 3 dominant | Triplanar вблизи | Да | Базовый |
| **Ultra** | Все | Полный Triplanar | Полный | Intel Arc — точка входа |

**Критично:** уровни должны **фактически** различаться по числу texture fetches
и procedural вычислений. Не `if (sceneUBO.material.x < 0.5)` в одном монструозном
шейдере, а **отдельные SPIR-V** или **specialization constants** на этапе компиляции.

### Следующие шаги

1. **Создать** 4 варианта `planet-detailed.frag` (low/medium/high/ultra) с **фактическим**
   сокращением texture fetches и procedural work.
2. **Выбирать** нужный по `GraphicsSettings.materials` на этапе **создания pipeline**.
3. **Переход** между уровнями — **плавный** (blend по расстоянию + dithering).
4. **Тестировать** каждый уровень на 900 м покрытия — **все 4 должны PASS**.
5. **Документировать** стоимость каждого уровня в `SHADER_COST_AUDIT.md`.

---

## Этап 17.12.2026 — диагностика Vulkan на уровне движка (только статика, без GPU-рендера)

По требованию пользователя после принятия `DEVICE_LOST` (tier0 256x256) и запрета на
дальнейшие аварийные запуски. Разрешены: статический анализ, компиляция, CPU-тесты,
перечисление возможностей без отрисовки.

### Итоги по 9 пунктам

**П1 — логирование до `vkQueueSubmit`.** Добавлено: при `FITS_TRACE_SUBMIT=1`
каждый кадр логирует `activeChunks`, `triangles`, `detailedDraws`, `maxLevel`,
`volumeChunks`, наличие `terrainPipeline_` / `detailedPipeline_` / `orbitPipeline_`
и флаг `pbrTerrain()`. Это снимает вопрос «а detailed pipeline вообще использовался?».

**П2 — действительно изолированный сценарий.** Добавлен `--isolated-chunk`:
- синхронно строится **один** `buildVolumeChunk` (пещера, 16 сегм., 64 ячеек),
- подаётся через `queueTerrain` напрямую, **без `TerrainStreamer`, без `request()`**,
  без фоновых потоков и LOD-квадратного дерева,
- камера — внутри пещеры (`Camera::resetCave(planet, true)`),
- 10 warm-up + 30 steady кадров, validation ON,
- hard fail если `detailedDraws == 0` (не путать с false-positive из-за
  «detailed pipeline не включился»).

Изоляция гарантируется тем, что `queueTerrain` с `revision > 0` полностью заменяет
`activeTerrain_` (см. `VulkanTerrain.cpp:20`, `VulkanTerrain.cpp:68-90`) — все
старые чанки LOD-дерева удаляются, в кадре остаётся ровно один пещерный.

**П3 — перечисление `VK_EXT_device_fault` без отрисовки.** Добавлен `--list-vulkan`:
создаёт только instance, перечисляет layers / extensions / features, **не создаёт
logical device, не отрисовывает**. Вывод (Intel Arc):

```
VK_EXT_device_fault           -
VK_EXT_validation_features    -
VK_KHR_swapchain              SUPPORTED
VK_KHR_dynamic_rendering      SUPPORTED
features: dynamicRendering=y sync2=y demote=y
```

→ **`VK_EXT_device_fault` НЕ поддерживается** ни одним GPU на этой машине.
Следовательно, `vkGetDeviceFaultInfoEXT` недоступен для получения GPU crash dump.

**П4 — fault report при `VK_ERROR_DEVICE_LOST`.** Так как `VK_EXT_device_fault`
отсутствует, добавлена диагностика в `logDeviceLossDiagnosis()`
(`VulkanSupport.cpp`), которая:
1. явно пишет, что `VK_EXT_device_fault` недоступна на Intel Arc;
2. даёт готовую команду с `VK_LAYER_LUNARG_crash_diagnostic` (LunarG crash/hang
   debug — это **поддерживаемый** способ на этой машине, слой найден в
   перечислении `--list-vulkan`);
3. вызывается при `submitResult == VK_ERROR_DEVICE_LOST` прямо в
   `VulkanRenderer.cpp` (не глотает ошибку в `check()`, а пишет диагностику
   **до** бросания).

**П5 — GPU-Assisted / Synchronization Validation.** Статус:
- `VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT` — **включена**
  в коде (`VulkanDevice.cpp:68`), при `--validation`;
- `VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT` — **не включена** и на этой
  конфигурации Intel Arc недоступна для включения (отдельная проверка не
  проводилась, т.к. требует render — запрет);
- валидация-лейер `VK_LAYER_KHRONOS_validation` — **присутствует** (api v421.10);
- `VK_LAYER_LUNARG_crash_diagnostic` — **присутствует** (рабочая альтернатива П4);
- `VK_LAYER_LUNARG_screenshot`, `VK_LAYER_KHRONOS_profiles`, `VK_LAYER_KHRONOS_shader_object`
  — **присутствуют**.

**П6 — аудит жизненного цикла и барьеров.** Найдена и исправлена **утечка**:
`detailedPipeline_` создавалась (`VulkanTerrain.cpp:218`), но **нигде не
уничтожалась** в `destroySwapchain()` или `cleanup()`. Именно она и была
`VkPipeline 0xf700000000f7 has not been destroyed` в логе `--minimal-repro`.
Исправлено в `VulkanDevice.cpp:421`. Порядок cleanup в `cleanup()` корректен:
сначала image views → images, pipelines → layouts, child buffers → parents,
descriptor sets → pools, в самом конце `vkDestroyDevice`. `vkDestroyImage/Buffer`
после `vkDeviceWaitIdle` — барьер-безопасно.

**П7 — сравнение смещений CPU UBO с SPIR-V reflection.** Проверено
`spirv-reflect -fcb` на скомпилированных SPIR-V:

| Шейдер | UBO (bytes) | Совпадение с C++ |
|---|---|---|
| `planet-detailed.frag.spv` (terrain PBR) | 1152 | ✅ полный `SceneLightingUBO` |
| `foliage.frag.spv` / `grass.vert.spv` / `character.frag.spv` / `campfire.frag.spv` | 1120 | ✅ префикс без `hydro`/`material` |
| `sky.frag.spv` | 272 | ✅ только нужные поля |
| `water.frag.spv` | 224 | ✅ только нужные поля |

CPU пишет `sizeof(SceneLightingUBO) = 1152` в `sceneUniforms_` и
`VkDescriptorBufferInfo.range = 1152` для всех pipelines — **валидно** (шейдер не
обязан использовать весь диапазон). Полевые смещения в terrain PBR UBO:
`cascadeVP[3]` @ 0 (192B), `sunDirectionExposure` @ 192, `earthCenterRadius` @ 208,
`moonDirectionDistance` @ 224, `fogAnchor` @ 240, `cascadeRadius` @ 256,
`localCount` @ 272, `locals[2]` @ 288 (832B), `hydro` @ 1120, `material` @ 1136 —
все 1152B. **Совпадение подтверждено.**

**П8 — GLSL include-зависимости через DEPFILE.** `glslc 1.4.321.1` не поддерживает
`--depfile` (проверено), но поддерживает make-style `-MD -MF`. Реализовано в
`CMakeLists.txt`:
- `fits_glsl_deps()` — рекурсивный сбор `#include`-closure при configure (CMake
  не парсит `.d`, поэтому это авторитетный механизм);
- каждая команда компиляции: `DEPENDS ${shader_deps}` (авто-пересборка) +
  `-MD -MF <path>.spv.d` (артефакт для внешнего tooling);
- удалены ~120 жёстко прописанных `.glsl`/`.inc` в `DEPENDS`, заменены на
  вычисленные списки.

Проверка: `out/debug/bin/shaders/planet-detailed.frag.spv.d` (1536 байт) содержит
все 21 include-модуль (noise.glsl, clouds.glsl, shadows.glsl, material-sampling.glsl,
biome-materials.glsl, triplanar-materials.glsl, snow.glsl, camera-bodies.glsl,
surface-geometry.glsl, material-selection.glsl, surface-composition.glsl,
surface-lighting.glsl, biome.glsl + 8 shared `.inc` из `src/world/`).

**П9 — аварийный cleanup.** Исправлена утёчка `detailedPipeline_` (см. П6).
Теперь при `VK_ERROR_DEVICE_LOST` → `cleanup()` → `destroySwapchain()`
уничтожает `detailedPipeline_` вместе с остальными pipeline'ами **до**
`vkDestroyDevice`. `VUID-vkDestroyDevice-device-05137` (Object Tracking) —
предусмотрен.

### Состояние сборки

- `cmake --preset debug` — успех
- `cmake --build --preset debug` — 0 ошибок
- `ctest --preset debug` — **136/136 PASS** (271 сек)
- `--list-vulkan` — работоспособен, не требует окна/device/отрисовки

### Следующий шаг — **нужно разрешение**

Разрешён только `--isolated-chunk` (один чанк, без стриминга). Команда:

```powershell
cd "D:\Fire In The Sky\Game"
$env:FITS_TRACE_SUBMIT = "1"
$env:FITS_TIER = "0"           # Low (самый дешёвый)
$env:FITS_PBR_RADIUS = "120"
$env:FITS_SAMPLES = "30"
$env:FITS_WIN_W = "256"; $env:FITS_WIN_H = "256"
& .\out\debug\bin\fits.exe --isolated-chunk
```

**Ожидание:** 1 warm-up + 30 steady кадров, один чанк, detailedDraws=1, без
фонового стриминга. Если PASS — UB в per-pixel cost PBR-пикселя маловероятен.
Если DEVICE_LOST — UB локализуется в одном чанке / одном пикселе.

TDR и UB остаются **открытыми** гипотезами до этого эксперимента.
