# MINIMAL-REPRO — минимальный воспроизводимый сценарий

## Статус

**Подготовлен, НЕ запущен** (по требованию: сначала подготовить сценарий, GPU-тест —
после явного разрешения). Компилируется, 136/136 unit tests зелёные.

## Запуск (когда будет разрешение)

```
fits.exe --minimal-repro              # tier=Ultra(3), pbrRadius=60m, samples=30, validation=ON
fits.exe --minimal-repro  (FITS_TIER=1)      # tier=Medium
fits.exe --minimal-repro  (FITS_TIER=0)      # tier=Low
fits.exe --minimal-repro  (FITS_PBR_RADIUS=40)
```

`--minimal-repro` принудительно включает `--pbr` и `--validation`.

## Зафиксированные параметры (одна переменная за раз)

| Параметр | Значение | Примечание |
|---|---|---|
| Камера | `Camera::resetCave(planet, true)` — **внутри** демонстрационной пещеры | `passage().back()`, focal 24 mm, inspection=1. Точная конфигурация, дающая `interior>=1.0` на пикселях. |
| Покрытие | `pbrTerrainRadius = 60 m` (по умолчанию) | Достаточно, чтобы 1–3 чанка вошли в detailed pipeline, мало — чтобы не было 15 fullscreen. |
| Разрешение | Окно 1280×800 (базовое) — см. примечание | *См. ограничение ниже:* размер окна задаётся в `run()`, не в `runMinimalRepro`; для 256×256 нужен отдельный флаг. |
| Material LOD | `FITS_TIER` 0..3 (по умолчанию 3=Ultra) | Один уровень за запуск; сравнение = серия запусков с разными `FITS_TIER`. |
| SPIR-V | логируется при создании pipeline (`Pipeline fragment SPIR-V: ...`) | Убирает догадку «что реально загружено». |
| Сэмпл | 30 кадров (10 warm-up + 30 steady) | Достаточно для steady state, мало для TDR. |
| Валидация | **ON** (принудительно) | Любой VUID-ошибка → ненулевой exit code. |
| Mask | terrain only (без foliage/props) | Исключает мешающие draw calls. |

## Что сценарий проверяет (и что он НЕ может доказать)

**Проверяет:** рендерит ли **хотя бы один** пещерный чанк через **детальный** pipeline
(`detailedDraws > 0`) без `VK_ERROR_DEVICE_LOST` и без validation errors на каждом уровне.

**НЕ доказывает:** TDR-cost (30 кадров могут уложиться в бюджет при любом объёме пикселей)
и UB (NaN на вырожденном пикселе может не попасть в 30 кадров). Для дискриминации нужно
масштабирование: `--minimal-repro` при `FITS_PBR_RADIUS = 60 / 120 / 240 / 480 / 960` —
если краш появляется **порогово** с ростом радиуса → TDR-cost; если крашит **на любом**
радиусе (включая 60 m) → UB / data-dependent.

## Ограничения (честно)

1. **Размер окна** не меняется в `runMinimalRepro` (1280×800). Для строгого 256×256 нужен
   отдельный флаг — **не реализован**, чтобы не раздувать сценарий.
2. **Один запуск ≠ доказательство.** Любой PASS/CRASH здесь — одна точка. Требуется
   пороговое масштабирование (радиус) + повтор на 2–3 уровнях, чтобы выделить причину.
3. **detailedDraws=0 → fail** (guard). Сценарий отбрасывает ложноположительный результат,
   когда PBR-путь не exercised.

## Следующий шаг (требует разрешения)

Пороговое масштабирование: запустить `--minimal-repro` при `FITS_PBR_RADIUS` = 60, 120, 240,
480, 960 (каждый — один запуск, validation ON, фиксированный tier). Результат — кривая
PASS/CRASH по радиусу. Это и есть «один чистый эксперимент, который дискриминирует
TDR-cost и UB».

## 7. РЕЗУЛЬТАТ единственного разрешённого GPU-запуска (17.12.2026 14:45)

Параметры (подтверждены в логе): **tier0 (Low), 256×256, pbrRadius=60 m, валидация ON,
10 warm-up + 30 steady, terrain-only, камера `resetCave(inside)`**.

Фактически привязан SPIR-V: **`planet-detailed-tier0.spv` (detailed=true)**.

Итог: **`VkResult -4` (VK_ERROR_DEVICE_LOST)** — `Submit frame failed`.

Факты из лога (`logs/2026-12-17_14-45-minimal-repro-tier0.log`):
- Компиляция PBR-пайплайна: **9275 мс** (JIT/first-use).
- Terrain: 27 чанков LOD 2, затем 384 чанка LOD 14 / 819 k triangles (в cache).
- **Ни один steady-кадр не напечатан** — сбой **до** steady-цикла (в warm-up/первой PBR-отрисовке).
- После сбоя: `vkDestroyDevice(): VkPipeline 0xf700000000f7 has not been destroyed` —
  это **последствие** device loss (устройство разрушается до полного cleanup), не причина.

### Интерпретация (НЕ окончательный вывод)

Сбой на **минимальном** покрытии (256×256, tier0/Low — самый дешёвый уровень) **слабо
совместим** с чисто TDR-cost (объём пикселей слишком мал, чтобы превысить 2-секундный
TDR-бюджет) и **совместим** с data-dependent UB (NaN/OOB) в `planet-detailed-tier0.spv`.

Это **одна точка** (один запуск, один tier, один радиус, одна камера). **Не доказывает** ни
TDR, ни UB окончательно. Требуются:
1. Запуск на **другом** радиусе/чанке (зависимость от покрытия) — требует отдельного разрешения.
2. **VK_EXT_device_fault** (точный отчёт драйвера) — требует отдельного разрешения.
3. Статический анализ SPIR-V: `spirv-dis` на `OpExtInstImport` вызовы, которые могут
   генерировать NaN (может быть сделано без GPU).

### Валидация (важное наблюдение)

Валидация была **ВКЛЮЧЕНА** (`validation=ON`), но **не напечатала** ни одного
VUID-ошибки **до** device loss — только 10 benign interface warnings (уже разобраны выше).
Это **не** доказывает, что сбой не VUID-нарушение (validation может не поспевать при
hang), но это **слабо** согласуется с грубым VUID-нарушением (OOB texture, invalid
descriptor), которое обычно ловится до device loss.

## 8. Новый сценарий `--isolated-chunk` (17.12.2026 15:30) — подготовлен, НЕ запущен

Предыдущий запуск **не был** изолированным: фоновый `TerrainStreamer` загрузил
27 + 384 чанка (819 k triangles) до сбоя, и `detailedDraws` не был измерен.
`--isolated-chunk` устраняет оба фактора:

1. **Ноль фонового стриминга.** `runIsolatedChunk` (`main.cpp`) синхронно строит
   ровно один `buildVolumeChunk` (пещера, 16 сегм., 64 ячеек) и подаёт его через
   `queueTerrain` с `revision=1`. `queueTerrain` (revision > 0) **полностью заменяет**
   `activeTerrain_` — все чанки из стартового LOD-дерева (`initial`) удаляются.
   В кадре остаётся **один** чанк. `TerrainStreamer` не получает `request()` и не
   работает вообще.
2. **Измеряемый `detailedDraws`.** Guard: `maxDetailed == 0` → fail. Плюс
   `FITS_TRACE_SUBMIT=1` печатает `detailedDraws`, `chunks`, `tris`, pipeline'ы
   **каждый кадр перед `vkQueueSubmit`**.

Параметры (одна переменная за раз, как раньше):
`FITS_TIER` (0..3), `FITS_PBR_RADIUS` (по умолч. 120), `FITS_SAMPLES` (30),
`FITS_WIN_W`/`FITS_WIN_H` (256×256 для минимума). Validation ON (принудительно).

```powershell
$env:FITS_TRACE_SUBMIT="1"; $env:FITS_TIER="0"; $env:FITS_PBR_RADIUS="120"
$env:FITS_SAMPLES="30"; $env:FITS_WIN_W="256"; $env:FITS_WIN_H="256"
& .\out\debug\bin\fits.exe --isolated-chunk
```

**Дискриминация:** один чанк + один tier + малое покрытие.
- PASS → per-pixel UB в detailed-пикселе **маловероятен** (TDR-cost на 1 чанке маловероятен) → ищем на стороне aggregate/стриминга.
- DEVICE_LOST → UB **локализуется** в одном чанке/пикселе → дальше `VK_LAYER_LUNARG_crash_diagnostic` (см. GPU_DEVICE_LOST_ANALYSIS.md, П4) + `spirv-dis`.

**НЕ запущен** — GPU-рендеринг только с разрешения пользователя.
