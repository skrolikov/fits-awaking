# FITS: Awakening

Планетарная игра: C++23 / Vulkan 1.3, собственный движок.
Рабочее состояние: **стабильный бейзлайн** (см. ниже).

## Быстрый старт

```powershell
cd "D:\Fire In The Sky"
& .\Game\build.ps1 -Configuration Release -SmokeTest   # сборка + 141 юнит-тест + Vulkan smoke
& .\Game\build.ps1 -Configuration Release -Run          # интерактивный запуск
```

Требования: Visual Studio 2022 (C++ workload), Vulkan SDK (glslc +
validation layers), Windows x64. vcpkg-бейзлайн пиннен в `build.ps1`.

## Документация

- [`docs/architecture/STABLE_BASELINE.md`](docs/architecture/STABLE_BASELINE.md) —
  **что реально работает** (1624 кадров smoke, 0 validation errors, F2-
  стабильность на Intel Arc).
- [`docs/architecture/RENDERING_STACK.md`](docs/architecture/RENDERING_STACK.md) —
  проходы, пайплайны, шейдеры, descriptor set, push constants.
- [`docs/architecture/TARGET_STRUCTURE.md`](docs/architecture/TARGET_STRUCTURE.md) —
  **целевое** дерево `engine/` + `game/` + `tools/` + `tests/` (проект).
- [`docs/agents/AGENT_WORKFLOW.md`](docs/agents/AGENT_WORKFLOW.md) — правила
  работы с репозиторием (обязательно для агентов).
- [`docs/agents/DECISION_LOG.md`](docs/agents/DECISION_LOG.md) — журнал
  архитектурных решений и открытых задач (O-001…O-005).
- `AGENTS.md` (workspace root) — факты проекта, hotkeys, ограничения.

Дизайн-доки и концепт-арты: `FITS - Game Design & Architecture/`,
`Concept - Arts/` — **только чтение**.

## Управление (hotkeys)

- `F1` орбита · `F2` поверхность (300 м над рельефом) · `F3` LOD-цвета
- `F4` вход в пещеру · `F5` подземная камера (ноклип, near 0.1 м)
- `F6`/`F7`/`F8` sunset/noon/night · `[`/`]` время суток
- `F9` лунная поверхность (174 км, 1.62 м/с²)
- `Z` / `Ctrl+Wheel` фокусное (18–200 мм)
- `1`–`4` диагностические стейджи (`GEO`/`MAT`/`LIT`/`FULL`)
- `WASD` + `Q/E` + `Shift` — полёт · RMB+мышь — обзор · Esc — visor

## Известные ограничения (не выдумывать)

- Копаем, персистентность, игровые системы — **нет**.
- Jolt-буиантность, cave-voxel fluid, planet-wide compute-SWE, erosion —
  **нет**.
- TAA, shadow cascades (кроме одного 2048²-мапа), mesh shaders — **нет**.
- `planet-detailed.frag` в дереве, но **не привязан к пайплайну** —
  активация «в лоб» = Intel Arc TDR. См. `DECISION_LOG.md` A-008, O-001.

## Git

- Репозиторий: `skrolikov/fits-awaking`, ветка `main` (защищена).
- Один коммит = одно атомарное изменение = зелёный smoke.
- Push — только с явного разрешения.
- `.gitignore` исключает `Game/assets/` (8.7 GB), `Game/out/`, `.vcpkg/`,
  `ninja/`, `git-assets/`, `blender-mcp/`, `Concept - Arts/`.
