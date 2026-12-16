# FITS: Awakening — целевая структура репозитория

Статус: **проект**. Рабочий бейзлайн (см. [`STABLE_BASELINE.md`](STABLE_BASELINE.md))
остаётся на старом дереве `Game/` до завершения миграции. Перенос выполняется
пошагово, каждый шаг — отдельным атомарным коммитом с зелёным
`Game\build.ps1 -Configuration Release -SmokeTest`.

## Принципы

1. **Движок не знает о игре.** `engine/` не включает ничего из `game/` и
   `content/`. Игра знает о движке, движок — нет.
2. **Шейдеры — часть модуля, который их рендерит.** Каждый подмодуль
   (`engine/terrain`, `engine/water`, ...) несёт свои `.vert/.frag/.comp` и
   glsl-инcludes в своей папке `shaders/`.
3. **Контент не компилируется.** `content/` — данные (текстуры, модели,
   биомы, звук), `assets/`-папки в Git не живут: тяжёлые `.pack`/FBX
   хранятся рядом с исполняемым файлом и настраиваются через
   `SDL_GetBasePath`.
4. **Одна точка сборки.** Корневой `CMakeLists.txt` + `presets.json`;
   `build.ps1` остаётся единственным входом для человека и CI.
5. **Тесты рядом с тем, что тестируют.** Unit-тесты — в
   `<модуль>/tests/`, интеграционные Vulkan-тесты — в `tests/vulkan/`,
   smoke-сценарии — в `tests/smoke/`.
6. **Только отслеживаемые артефакты.** В Git: исходники, тесты, шейдеры,
   документация, маленький сэмпл-контент. Не в Git: `out/`, `.vcpkg/`,
   тяжёлые текстуры/модели, `blender-mcp/`, `ninja/`, `git-assets/`.

## Дерево целевого состояния

```
Fire In The Sky/
├─ AGENTS.md                     # факты проекта для агентов (уже есть, обновить пути)
├─ README.md                     # краткий вход: build, smoke, структура
├─ CMakeLists.txt                # корневая точка сборки
├─ CMakePresets.json             # debug / release
├─ build.ps1                     # vswhere + vcpkg bootstrap + cmake + ctest + smoke
├─ .gitignore
│
├─ engine/                       # Платформа. Не зависит от game/.
│  ├─ CMakeLists.txt             # библиотека fits_engine
│  ├─ platform/                  # SDL3-окно, вкладки, input, файлы, лог
│  │  ├─ Window.{h,cpp}
│  │  ├─ Input.{h,cpp}
│  │  └─ Logging.{h,cpp}
│  ├─ vulkan/                    # устройство, swapchain, динамический рендеринг
│  │  ├─ Device.{h,cpp}
│  │  ├─ Swapchain.{h,cpp}
│  │  ├─ CommandPool.{h,cpp}
│  │  ├─ Buffer.{h,cpp}
│  │  ├─ Image.{h,cpp}
│  │  ├─ Pipeline.{h,cpp}
│  │  ├─ DescriptorSet.{h,cpp}
│  │  └─ Allocator.{h,cpp}       # VMA-обёртка
│  ├─ render/                    # проход-абстракции, общий для игры
│  │  ├─ Pass.{h,cpp}            # интерфейс графического прохода
│  │  ├─ FrameGraph.{h,cpp}      # упорядочивание проходов (в перспективе)
│  │  └─ PostProcess.{h,cpp}     # TAA/tonemap/Hi-Z как проходы
│  ├─ terrain/                   # куб-сфера quadtree, стриминг, меш
│  │  ├─ CubeSphereQuadtree.{h,cpp}
│  │  ├─ TerrainStreamer.{h,cpp}
│  │  ├─ TerrainMesher.{h,cpp}
│  │  ├─ VolumeMesher.{h,cpp}    # marching tetrahedra для пещер
│  │  ├─ TerrainRenderer.{h,cpp} # Vulkan: chunk-буферы, upload budget
│  │  └─ shaders/
│  ├─ water/                     # SWE-решатель + планарное отражение
│  │  ├─ ShallowWater.{h,cpp}
│  │  ├─ WaterSurfaceMesh.{h,cpp}
│  │  ├─ WaterRenderer.{h,cpp}
│  │  └─ shaders/
│  ├─ sky/                       # атмосфера, солнце, луна, компаньон
│  │  ├─ Atmosphere.{h,cpp}
│  │  ├─ Celestial.{h,cpp}
│  │  ├─ SkyRenderer.{h,cpp}
│  │  └─ shaders/
│  ├─ shadows/                   # каскады, local light, Hi-Z
│  │  ├─ ShadowAtlas.{h,cpp}
│  │  ├─ LocalShadow.{h,cpp}
│  │  ├─ HiZ.{h,cpp}
│  │  └─ shaders/
│  ├─ character/                 # ragdoll, анимации, FBX-загрузка
│  │  ├─ CharacterRig.{h,cpp}
│  │  ├─ CharacterAssets.{h,cpp}
│  │  ├─ CharacterRenderer.{h,cpp}
│  │  └─ shaders/
│  ├─ ui/                        # diegetic overlay, visor menu, debug-панели
│  │  ├─ Overlay.{h,cpp}
│  │  ├─ Menu.{h,cpp}
│  │  └─ shaders/
│  └─ audio/                     # задел (не реализовано)
│
├─ game/                         # Логика FITS. Зависит от engine/.
│  ├─ CMakeLists.txt             # библиотека fits_game
│  ├─ main.cpp                   # точка входа, --smoke-test, флаги
│  ├─ world/                     # планетарная модель
│  │  ├─ Planet.{h,cpp}
│  │  ├─ WorldSeed.{h,cpp}
│  │  ├─ WorldGeneration.{h,cpp}
│  │  ├─ Biome.{h,cpp}           # каталог, survey, модель
│  │  ├─ Climate.{h,cpp}         # поле, эрозия, watershed
│  │  ├─ Geology.{h,cpp}
│  │  ├─ SurfaceMorphology.{h,cpp}
│  │  ├─ Foliage.{h,cpp}         # деревья, трава, импосторы
│  │  ├─ Rocks.{h,cpp}
│  │  ├─ TerrainMaterial.{h,cpp}
│  │  └─ TerrainDensity.{h,cpp}  # плотность + демонстрационная пещера
│  ├─ systems/                   # игровые системы (в перспективе)
│  │  ├─ (Inventory, Crafting, BaseBuilding, ...)
│  └─ content/                   # лёгкие данные: каталоги биомов, сайты
│     ├─ biomes/default-sites.csv
│     └─ palettes/
│
├─ editor/                       # задел (в перспективе)
│  ├─ CMakeLists.txt
│  ├─ main.cpp
│  └─ (inspector, world-browser, biome-editor)
│
├─ tools/                        # утилиты разработки
│  ├─ bake-terrain/              # bake_terrain_pack.cpp (уже есть в Game/tools)
│  ├─ biome-review/              # Write-BiomeReview.ps1
│  ├─ terrain-shape-review/      # Write-TerrainShapeReview.ps1
│  └─ shader-audit/              # SPIR-V reflection-чек (приоритет 3)
│
├─ tests/
│  ├─ unit/                      # переезд из Game/tests, сгруппирован по модулям
│  │  ├─ engine/terrain/
│  │  ├─ engine/water/
│  │  ├─ engine/sky/
│  │  └─ game/world/
│  ├─ integration/
│  │  └─ vulkan/                 # smoke-сценарий как библиотека + main
│  └─ smoke/
│     └─ SmokeScenario.cpp       # орбита -> поверхность -> пещеры -> персонаж -> луна -> орбита
│
├─ benchmarks/                   # задел: GPU-профилирование проходов
│
├─ docs/
│  ├─ architecture/
│  │  ├─ TARGET_STRUCTURE.md     # этот файл
│  │  ├─ STABLE_BASELINE.md      # текущее рабочее состояние
│  │  └─ RENDERING_STACK.md      # описание пайплайнов и проходов
│  └─ agents/
│     ├─ AGENT_WORKFLOW.md       # как агенту работать в этом репозитории
│     └─ DECISION_LOG.md         # реестр архитектурных решений
│
└─ content/                      # лёгкий отслеживаемый контент
   ├─ models/characters/         # Mannequin.fbx и т.п. (малый размер)
   └─ animations/                # FBX-клипы (малый размер)
```

Тяжёлые артефакты (`.pack`-текстуры, FBX-модели деревьев/травы, >100 МБ)
остаются **вне Git** и раздаются рядом с `fits.exe`:
`out/<cfg>/bin/assets/**`. `CMakeLists` продолжает копировать их
POST_BUILD (как сейчас), но источник — `content-large/` (git-ignored) или
внешний каталог, указанный переменной `FITS_CONTENT_ROOT`.

## Соответствие текущего дерева целевому

| Сейчас (`Game/`)                                    | Целевое                     | Примечание                                          |
| --------------------------------------------------- | --------------------------- | --------------------------------------------------- |
| `Game/src/main.cpp`                                  | `game/main.cpp`             | + smoke-флаги                                        |
| `Game/src/world/*`                                   | `game/world/*`              | 1:1                                                  |
| `Game/src/ui/*`                                      | `engine/ui/*`               | visor menu, overlay                                  |
| `Game/src/render/Vulkan{Device,Renderer,Resources,Support,Allocator}.cpp` | `engine/vulkan/*`, `engine/platform/*` | декомпозиция  |
| `Game/src/render/VulkanTerrain.cpp`                  | `engine/terrain/TerrainRenderer.cpp` | + `CubeSphereQuadtree` из `game/world/TerrainStreaming` |
| `Game/src/render/VulkanWater.cpp`                    | `engine/water/WaterRenderer.cpp` | + `game/world/WaterSurface`                         |
| `Game/src/render/VulkanShadows.cpp` + `VulkanHiZ.cpp` | `engine/shadows/*`         |                                                      |
| `Game/src/render/VulkanAtmosphere.cpp`               | `engine/sky/SkyRenderer.cpp` | + `game/world/Atmosphere, Celestial`                 |
| `Game/src/render/VulkanCharacter/Campfire/Foliage/Rocks` | `engine/character/*`, `engine/terrain/foliage` | смешанные заботы, развести |
| `Game/src/render/VisorOverlay.{h,cpp}`               | `engine/ui/Overlay.*`       |                                                      |
| `Game/src/render/VulkanPostProcess.cpp`              | `engine/render/PostProcess.cpp` | TAA, Hi-Z, tonemap                                  |
| `Game/shaders/*`                                     | `engine/<модуль>/shaders/*` | шейдеры уходят в модуль-владельца                    |
| `Game/tests/*`                                       | `tests/unit/{engine,game}/*`| 1:1 + перегруппировка                                |
| `Game/tools/bake-terrain/`                           | `tools/bake-terrain/`       |                                                      |
| `Game/tools/planet-detailed.frag.backup`             | удалить после подтверждения | агентский артефакт                                   |
| `Game/assets/*` (8.7 GB)                             | `content-large/` (git-ignored) | или внешний `FITS_CONTENT_ROOT`                    |
| `Game/git-assets/`, `ninja/`, `blender-mcp/`         | уже вне Git                 |                                                    |

## Правила миграции (порядок, который нельзя нарушать)

1. **Никакого big-bang.** Каждый коммит переносит один модуль и обновляет
   `CMakeLists` так, что smoke тест проходит **в том же коммите**.
2. **`engine/` не знает о `game/`.** Проверять через
   `#include "game/..."` — grep-гвард в CI (см. `docs/agents/AGENT_WORKFLOW.md`).
3. **Имена функций не меняются при переезде.** Перенос — это move, не
   rename. Rename только в отдельном коммите после.
4. **Шейдеры переезжают вместе с модулем.** `planet.frag` →
   `engine/terrain/shaders/planet.frag`; путь в CMake меняется атомарно.
5. **`build.ps1` не меняется до конца миграции**, после — упрощается
   (убрать вложенность `Game/`).
6. **`AGENTS.md` обновляется в конце каждого шага** с новыми путями.
7. **`docs/agents/DECISION_LOG.md`** получает запись о каждом шаге
   (дата, коммит, почему).

## Что вне этой реорганизации

- `docs/architecture/RENDERING_STACK.md` — отдельно, описывает
  **пайплайны и проходы**, не папки.
- Реализация GPU Profiler (приоритет 3) — отдельная задача, после
  завершения миграции.
- SPIR-V Reflection-чек (приоритет 3) — `tools/shader-audit/`, отдельная задача.
- `editor/` — только папка-заглушка с CMakeLists, содержимое позже.
