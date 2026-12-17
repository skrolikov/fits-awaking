# Отчёт: диагностика активации чанка без отрисовки

Дата: 17.12.2026 | Разрешённый запуск: один, `--diagnose-activation`
Валидация: VK_LAYER_KHRONOS_validation | Tier: 0 (Low) | Swapchain: 256×256
Результат: **EXIT 0, 0 ошибок валидации, 0 draw, 0 vkQueueSubmit**

## Цель
Установить точную причину отсутствия активного чанка (`activeChunks=0`) в
предыдущих GPU-запусках `--isolated-chunk`, не изменяя визуальные алгоритмы.

## Изменения перед запуском
1. Вынесение CPU-политики принятия снапшота в `TerrainSnapshotPolicy.h`
   (общий для `VulkanRenderer::terrainAcceptance` и CPU-тестов).
2. Добавлены 3 CPU-теста `tests/TerrainAcceptanceTests.cpp` на правила
   `incoming > max(stats, pending, queued)`.
3. Добавлен режим `--diagnose-activation` в `main.cpp`: инициализация
   Vulkan, построение 1 cave volume chunk, предсказание принятия,
   `queueTerrain`, **явная остановка до `draw()`** — ни одного кадра.
4. Добавлен метод `terrainDiagnosticState()` для дамп-снимка состояния.
5. В `queueTerrain` и `uploadTerrain` — подробный лог причин
   (statsRevision, pending, queued, upload budget, resident/active).

Итого: 139/139 CPU-тестов (включая 3 новых), 0 ошибок валидации.

## Ключевые строки лога (docs/rendering/logs/diagnose-activation.log)
```
[18:05:45.820] uploadTerrain: promoted queued rev=0 chunks=27 -> pending (budget=∞)
[18:05:45.821] uploadTerrain BREAK: 2MiB byte budget at chunk 12/27
[18:05:47.702] === DIAGNOSE-ACTIVATION (no draw, stop before GPU) ===
[18:05:47.702] STATE[PRE-QUEUE]: statsRevision=0 activeChunks=0 residentChunks=12
                   pending=yes pendingRev=0 pendingChunks=27
                   queued=no queuedRev=0 queuedChunks=0
                   uploadBudget=16 pbrOn=yes detailedPipeline=null
[18:05:48.720] ISOLATED CHUNK built: face=4 level=12 x=2867 y=409
                   verts=19807 indices=117300
[18:05:48.721] ACCEPTANCE PREDICTION: accepted=yes reason=accepted
[18:05:48.721] queueTerrain ACCEPTED: snapshot rev=1 chunks=1 (stats rev=0 active=0 resident=12)
[18:05:48.721] STATE[POST-QUEUE]: statsRevision=0 activeChunks=0 residentChunks=12
                   pending=yes pendingRev=0 pendingChunks=27
                   queued=yes queuedRev=1 queuedChunks=1
[18:05:48.721] STOP BEFORE GPU SUBMIT (no draw, no vkQueueSubmit). Diagnostic complete.
```

## Точная причина `activeChunks=0`
Механизм `uploadTerrain` в конструкторе `VulkanRenderer`:

1. `TerrainCache::build(camera, 0)` строит **initial snapshot** (orbit-вид)
   с 27 чанками и `revision=0`.
2. Конструктор вызывает `uploadTerrain(∞)`:
   - Продвигает queued→pending (rev=0, 27 чанков)
   - Залетает в `while (uploadCursor_ < chunks.size())`
   - Создаёт GPU-буферы для 12 чанков
   - **Срабатывает 2MiB byte budget** (лимит на кадр) на 12/27
   - `uploadCursor_ = 12 != 27`, условие активации ложно
   - `pendingTerrain_` **не сбрасывается**
   - `terrainStats_.activeChunks` **не обновляется** (остался 0)
   - `terrainStats_.residentChunks = 12`
   - `terrainStats_.revision` остаётся 0 (поколение активации)
3. `runDiagnoseActivation`:
   - Строит 1 cave chunk (19807 verts, 117300 indices, ≈0.85 MiB)
   - `terrainAcceptance` → **accepted** (rev=1 > stats=0)
   - `queueTerrain` кладёт его в `queuedTerrain_` (rev=1)
   - `pendingTerrain_` по-прежнему rev=0, 27 чанков, cursor=12

## Критическое последствие для `--isolated-chunk`
При реальном `draw()` цикл `uploadTerrain(16)`:
- Видит `pendingTerrain_ != null` (rev=0, 27 chunks, cursor=12)
- **НЕ продвигает queued→pending**, потому что pending уже существует
- Продолжает upload initial snapshot с cursor=12
- Изолированный снапшот (cave, rev=1) **застревает в очереди**
- Пока не завершится upload всех 27 чанков (≈76 KiB/чанк средний размер),
  isolated chunk **не активируется**

## Вывод
`activeChunks=0` в предыдущих `--isolated-chunk` GPU-запусках **не ошибка
revision-check** (она верна: `incoming > stats` → accepted). Причина —
**архитектурная**: `pendingTerrain_` из initial snapshot блокирует
продвижение любого нового снапшота, пока не завершится upload 27
чанков через 2MiB per-frame бюджет.

Это согласуется с наблюдениями:
- `detailedDraws=0` — изолированный чанк не активируется
- `activeChunks=0` до 27 кадра — 2MiB budget исчерпан каждый кадр
- `residentChunks` растёт от 0 до 27 постепенно

## Что НЕ проверялось в этом запуске
- PBR-корректность (целью была активация, не рендеринг)
- `vkQueueSubmit` (запрещено)
- TDR / driver behavior (нет GPU-работы)
- Валидация descriptor sets / UBO (нет draw)

## Следующие шаги (требуют отдельного решения)
1. **Архитектурный**: `queueTerrain` должен иметь приоритет для
   изолированных снапшотов — вытеснять pending из initial snapshot
   (или отменять его) при принятии isolated snapshot.
2. **Диагностический**: отдельный запуск с принудительным `uploadTerrain(∞)`
   для изолированного снапшота — проверка, что сам chunk (0.85 MiB)
   активировался бы за 1 кадр, если бы не блокировался initial snapshot.
3. **CPU-тест**: добавить тест, что `queueTerrain` при существующем
   `pendingTerrain_` **не** продвигает новый queued (текущее поведение
   задокументировано как ограничение).

## Артефакты
- `docs/rendering/logs/diagnose-activation.log` (полный лог запуска)
- `Game/src/render/TerrainSnapshotPolicy.h` (CPU-политика)
- `Game/src/render/VulkanRenderer.h` (terrainDiagnosticState, terrainAcceptance)
- `Game/src/render/VulkanTerrain.cpp` (подробный лог queue/upload)
- `Game/tests/TerrainAcceptanceTests.cpp` (3 CPU-теста)
- `Game/src/main.cpp` (режим `--diagnose-activation`)
- `Game/CMakeLists.txt` (подключение нового теста)
