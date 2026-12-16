# FITS: Awakening — стабильный бейзлайн (16.12.2026)

Коммит: [`18f4548`](https://github.com/skrolikov/fits-awaking/commit/18f4548)
на `main` в `skrolikov/fits-awaking`.

## Что это за состояние

- **Всё исходное дерево `Game/`** (C++, шейдеры, тесты, CMake) совпадает с
  аудит-бейзлайном `Game/out/render-audit-1216/original/` — по MD5.
- Агентские изменения (15 файлов: 3 glsl, 2 frag, 7 cpp/h, 2 теста, 1 .h)
  откатаны; бэкапы их версии — в
  `Game/out/render-recovery/agent-pre-revert*/`.
- Компактный однослойный `planet.frag` (1.7 KB) остаётся активным шейдером
  поверхности F2. `planet-detailed.frag` существует в дереве, но в
  текущем baseline не используется пайплайном (второй «terrain PBR»
  pipeline, который его компилировал, — в агентской версии и удалён откатом).
- `planet-orbit.frag` — F1 орбита (неправильная белая картинка — отдельная
  задача, см. [`RENDERING_STACK.md`](RENDERING_STACK.md), раздел «Известные проблемы»).

## Проверенные факты

- **141/141** юнит-тест Catch2 — зелёные.
- **Vulkan smoke test** (`fits.exe --smoke-test`, Release, Intel Arc,
  Vulkan 1.3):
  - 1624 кадра, **0 ошибок validation**, 10 предупреждений.
  - Траектория: orbit → surface → LOD debug → cave entrance → cave interior
    → active character ragdoll (1889 Jolt-шагов, err = 0.013 м) → moon → orbit.
  - Surface: 84 draw calls, GPU **10.76 ms** (shadow 0.50, sky 3.56,
    terrain 5.90, foliage 0.38).
  - Cave interior: GPU **12.81 ms**.
  - Все 7 кадров `smoke-*.bmp` не чёрные (96–99 % непустых пикселей на
    surface-кадрах; орбита и луна — тёмные, как и должно быть).

## Как воспроизвести

```powershell
cd "D:\Fire In The Sky"
& .\Game\build.ps1 -Configuration Release -SmokeTest
# для обычного запуска после проверки:
& .\Game\build.ps1 -Configuration Release -Run
```

## Корень F2-вылета (Intel Arc TDR) и урок

**Симптом:** F1 орбита — 480–500 FPS; F2 поверхность — 0 FPS, GPU reset
(exit `0xC0000409`), лог обрывается на
`Water reflection: active | eye above plane 326.196 m`.

**Причина (установлена экспериментально):** агентская версия добавляла
**второй тяжёлый** pipeline (`terrain PBR`, компилирующий
`planet-detailed.frag` + `ForestModel.inc` + `TerrainSurfaceModel.inc` +
`RockStructure.inc` + 10 glsl-инклюдов, ~51.6 KB, 180–200 мс на сборку).
При пересоздании swapchain новый pipeline строился, пока старый ещё держал
контекст; кумулятивная стоимость уходила за TDR и драйвер сбрасывал GPU.

**Ловушка, которая задержала диагностику:** после отката исходников
`ninja: no work to do` — **obj-файлы** (21:52:22) были **новее**
откатанных `.cpp` (14:13:34), линковщик продолжал собирать **агентский**
бинарник, а лог продолжал писать `terrain PBR graphics pipeline`, хотя в
рабочем дереве этой строки не было. Лечится touch-ом всех
`.cpp/.h/.glsl` (или удалением `out/release/CMakeFiles`).

**Практический вывод для будущих агентов:**

1. Любой откат исходников **обязан** сопровождаться touch-ом или
   принудительной пересборкой. Проверять по `fits.exe`'s mtime **после**
   `build.ps1`, не до.
2. Лог-строки вида `Creating X graphics pipeline` — **уникальные** маркеры
   конкретного пайплайна. Появление строки, которой нет в рабочем дереве,
   = старый бинарник.
3. `planet-detailed.frag` в дереве **не значит**, что он компилируется.
   Проверять только по `CMakeLists.txt` и `VulkanRenderer.cpp` (кто что
   загружает в `vkCreateGraphicsPipelines`).
4. Тяжёлые fragment-шейдеры на Intel Arc **опасны** при множественной
   пересборке в одном процессе. Если нужно вернуть PBR-поверхность —
   делать это **одним** pipeline, лениво (lazy build на первом кадре F2),
   с фоллбэком на компактный `planet.frag`.

## Известные проблемы в бейзлайне

1. **Орбитальная картинка** — `smoke-orbit.bmp` почти чёрная
   (avg = 16, 25 % непустых пикселей). `planet-orbit.frag` требует
   отдельной работы; не мешать F2-стабильности.
2. **Пауза при входе на поверхность** — CPU-генерация 384 чанков занимает
   6.3–7.0 с. Не блокирует smoke, но ощущается в интерактиве. Оптимизация
   `TerrainStreamer` — отдельная задача (см. `docs/agents/DECISION_LOG.md`).
3. **`Water reflection`** при eye < 6 km рисуется полноценным pass-ом
   (terrain + foliage + rocks + character + sky). На Intel Arc стабильно,
   но в GPU-бюджете занимает ~3 ms. При масштабировании — кандидат на
   mip-кач или skip по углу.

## Что НЕ сделано в бейзлайне (не выдумывать)

- Копаем, персистентность, игровые системы — **нет** (см. `AGENTS.md`).
- Jolt-буиантность, пещерный воксельный fluid, планетарный compute-SWE —
  **нет**.
- TAA, shadow cascades (кроме одного 2048²-мапа), mesh shaders — **нет**.
- Редактор, мультиплеер, save/load — **нет**.

Эти пункты — из `AGENTS.md` (workspace rule). Не представлять как
завершённые.
