# SHADER_COST_AUDIT — статический аудит UB и стоимости

## Статус: статический анализ завершён, GPU-тесты **не выполнялись** (запрещено директивой)

Фиксация состояния на 17.12.2026 ~13:30. GPU-тесты **не проходят** (все уровни PBR теряют
устройство, как только пещерные чанки проходят через detailed pipeline). Это состояние
закоммичено как есть; материал-LOD сохранён.

---

## 1. Что проверено статически (без GPU)

### 1.1. SPIR-V — валиден на всех уровнях

`spirv-val --target-env vulkan1.3` — **OK** для:
- `planet-detailed.frag.spv` (Ultra)
- `planet-detailed-tier0/1/2.spv`
- все диагностические пробы

Вывод: сбой **не** в невалидном SPIR-V, не в ошибке компиляции.

### 1.2. CPU↔GPU UBO — согласован

`SceneLightingUBO` (CPU) = **1152 байт** = 72 × `vec4`.
GLSL-декларация `SceneUBO` = `cascadeVP[3]`(12) + 6×`vec4` + `locals[2]`(52) + `hydro` + `material` = **72 × `vec4` = 1152 байт**.
`LocalLightGPU` = 416 байт = 26 × `vec4` (2 × `vec4` + 6 × `mat4`).

Вывод: рассинхронизация полей UBO **исключена**.

### 1.3. Деления, найденные в реальном пути

| Выражение | Файл:строка | Оценка |
|---|---|---|
| `1.0 / materialMetrics(layer).x` | material-sampling:126, triplanar:9 | **Безопасно.** Мин. `tile` = 1.4 (TerrainMaterials.inc), деление на ноль исключено. |
| `1.0 / (materialMetrics(rockL).x * 12.0)` | material-selection:115 | **Безопасно.** |
| `(horizonUV - hydro.xy) / (hydro.z * hydro.w)` | composition:40 | **Безопасно.** `hydro.w == 0` когда нет воды → ветка `if (hydro.w > 1.0)` не выполняется; CPU пишет `vec4(0)` (VulkanRenderer.cpp:299). |
| `sc.xyz / sc.w` | shadows:20 (`sampleSunShadow`) | **КАНДИДАТ.** `sc.w` не защищён от 0. |
| `sc.xyz / max(sc.w, 1e-5)` | shadows:49 (`sampleLocalShadow`) | **Безопасно.** Сibling-функция защищена. |

### 1.4. Нормализация нулевых векторов

| Выражение | Файл:строка | Оценка |
|---|---|---|
| `normalize(cross(dFdx(relativePosition), dFdy(relativePosition)))` | surface-geometry:5 | **КАНДИДАТ.** `cross` двух экранных производных может быть нулевым вектором (вырожденный пиксель). `normalize(0)` = **NaN** в GLSL (не в C++). |
| `normalize(worldNormal)` | surface-geometry:4, camera-bodies:9 | `worldNormal` — атрибутивный, не может быть 0 (генерация гарантирует). |
| `normalize(light + view)` | surface-lighting:29 | `light`/`view` — нормализованные, сумма = 0 только если anti-parallel, редкий случай. |
| `normalize(-relativePosition)` | camera-bodies:5 | `distanceToCamera > 0` по построению. |

### 1.5. `fwidth` в неоднородной ветке

`coverInput.filterWidth = min(rockRelief * 0.5, fwidth(coverFill))` — material-selection:102.
`fwidth` вызывается **после** `if (!surfaceRock && biomeHollow <= 0.45)`, но **до**
`if (stage == 5)`. Это **не** неоднородная ветка — `fwidth` вызывается для всех пикселей.
**Безопасно.**

### 1.6. Текстура-массивы

`textureGrad(terrainAlbedoRough, vec3(uv, layer), dx, dy)` — material-sampling:86,107.
`layer` = `grassL/grassB/mossL/.../snowL/snowB` (0–42 по TerrainMaterials.inc) или
`rockL/rockB/soilL/soilB` (тоже 0–42). **Границы соблюдены.**

---

## 2. Две реальные статические UB-гипотезы

### Гипотеза 1: `faceN` = NaN на вырожденных пикселях

`surface-geometry.glsl:5`
```glsl
vec3 faceN = normalize(cross(dFdx(relativePosition), dFdy(relativePosition)));
```

`dFdx` и `dFdy` — экранные производные `relativePosition` (= `worldPos - camera`).
На **вырожденных** пикселях (края треугольников, z-fighting, очень далёкие/близкие точки)
`dFdx ≈ 0` и/или `dFdy ≈ 0`, `cross → 0`, `normalize(0) = NaN`.

NaN в `faceN` → `geomN` → `slope` → `interior` → `localN`, `localPos` → все текстура-координаты,
все `normalize(...)` в composition и lighting. **Весь дальнейший путь — NaN.**

**Почему это согласуется с данными:** константный вывод (step1, diag4-skip2) проходит —
DCE вырезает всё, включая `faceN`. Реальный шейдер (step4, tier0, Ultra) крашится — `faceN`
вычисляется, и на вырожденных пикселях даёт NaN. На Intel Arc NaN в определённом ALU-контексте
может вызывать GPU fault / hang, а не просто мусор в пикселе.

**Но:** я **не могу** утверждать, что это причина. Это одна из двух гипотез.

### Гипотеза 2: `sc.xyz / sc.w` = NaN/Inf в `sampleSunShadow`

`shadows.glsl:20`
```glsl
vec4 sc = sceneUBO.cascadeVP[id] * vec4(relPos, 1.0);
vec3 proj = sc.xyz / sc.w;   // <— sc.w не защищён
```

Сibling-функция `sampleLocalShadow` (shadows.glsl:49) **явно** защищает: `max(sc.w, 1e-5)`.
Это значит, что в коде **знают**, что `sc.w` может быть 0, и защищают. `sampleSunShadow`
забыла.

`sc.w == 0` → `proj = ±Inf`. `uv = proj.xy * 0.5 + 0.5` = Inf. Bounds-check
`uv.x <= 0.01 || uv.x >= 0.99` с Inf → `Inf >= 0.99` = true → return 1.0. **Inf отловлен.**
`sc.w == 0` и `proj.z == 0` (0/0) → NaN → `NaN <= 0.0` = false, `NaN >= 1.0` = false →
**NaN не отловлен** → `shadowPcf(id, uv, proj.z, bias)` с NaN → NaN shadow → NaN color.

**Но:** `sc.w == 0` и `proj.z == 0` одновременно — редкий случай (точка на clip-plane).
Менее вероятен, чем Гипотеза 1.

---

## 3. Артефакты в диагностическом инструментарии (ИСПРАВЛЕНЫ)

### 3.1. `FITS_MAT_TIER` не был определён в пробах

`planet-diag2/3/5.frag` включали shared модули с `#if FITS_MAT_TIER >= 3`, но **не
определяли** `FITS_MAT_TIER`. В GLSL `#if` с неопределённым идентификатором = **0**.
Все пробы молча работали на **Low**-пути, а не на Ultra.

**Исправлено:** `#define FITS_MAT_TIER 3` добавлено в diag2, diag3, diag5.
Цифры "step2 = 35 мс", "step3 = 371 мс" были **Low**-стоимостью, не Ultra.
Правильные Ultra-цифры не измерялись.

### 3.2. Бенчмарк не считал `detailedDraws == 0` за ошибку

`--material-bench` на r=100–300 м с `detailedDraws=0` печатал "PASS" — это **ложноположительный
результат** (PBR-путь не exercised).

**Исправлено:** бенчмарк теперь бросает `runtime_error`, если `detailedDraws == 0`.

### 3.3. glslc DEPFILE

Не реализован (опциональный пункт директивы). CMake уже перечисляет все include'ы вручную,
и glslc `#include` работает. Если нужно — добавить в следующий раунд.

---

## 4. Что НЕ доказано (и не должно объявляться доказанным)

- **TDR-бюджет** как причина. Совокупная стоимость на 15 пещерных чанках может быть ~400 мс
  (что согласуется с TDR), но это **одна** из двух гипотез, не доказана.
- **NaN/Inf как причина.** Две кандидаты (Гипотезы 1 и 2), но не доказаны.
- **"Intel Arc"** как причина. Ни одна из гипотез не специфична для Intel — это общий
  GLSL/SPIR-V UB.

## 5. Следующие шаги (требуют разрешения на GPU-тест)

1. **VK_EXT_device_fault** — получить точную причину сбоя от драйвера (один запуск).
2. **GPU-Assisted Validation** (если доступен) — по пиксельный отчёт NaN/Inf.
3. **Минимальный сценарий:** один detailed-чанк, 256×256, только пещера → изолировать.
4. **A/B:** faceN guard (`max(length(cross), eps)`) + shadow guard (`max(sc.w, 1e-5)`) —
   если краш уходит, подтверждает одну из гипотез.

**Перед каждым из этих шагов — запрос разрешения.**
