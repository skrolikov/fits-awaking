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
