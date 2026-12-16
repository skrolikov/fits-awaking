# Работа с репозиторием FITS: Awakening — правила для агентов

Это обязательный регламент. `AGENTS.md` (workspace root) содержит факты
проекта; этот файл — **процесс**.

## 0. Золотые правила

1. **Один коммит = одно атомарное изменение = зелёный smoke.**
   `& .\Game\build.ps1 -Configuration Release -SmokeTest` обязан пройти
   **в том же коммите**, что и изменение. Не проходит — откат или доработка
   до зелёного. Запрещено коммитить «в процессе».
2. **Git — единственный откат.** Перед любым изменением:
   `git status` чист, `git log -1` понятен. Нет коммита — нет изменения.
3. **Не выдумывать заведённые системы.** Всё, что не в
   `docs/architecture/STABLE_BASELINE.md` и в `AGENTS.md`, — **нет**.
   Копание, персистентность, TAA, cascades, mesh shaders, SWE-compute,
   editor, save/load — не реализованы. Не описывать как готовое.
4. **Дизайн-доки (`FITS - Game Design & Architecture/`) и
   `Concept - Arts/` — только чтение.** Не модифицировать как побочный
   эффект работ по движку.
5. **Ответ — на русском.**

## 1. Перед началом задачи

1. Прочитать `AGENTS.md` (workspace root) — факты и пути.
2. Прочитать `docs/architecture/STABLE_BASELINE.md` — что реально работает.
3. Прочитать `docs/architecture/RENDERING_STACK.md` — если задача касается
   рендеринга/шейдеров/пайплайнов.
4. `git log --oneline -5` — понять, на каком коммите стоит дерево.
5. `git status --short` — убедиться, что нет «чужих» незакоммиченных
   изменений. Если есть — спросить у пользователя, чьи они.

## 2. Во время работы

### Сборка и проверка

```powershell
cd "D:\Fire In The Sky"
& .\Game\build.ps1 -Configuration Release -SmokeTest
```

- Конфигурация по умолчанию для проверки — **Release** (так же, как в
  бейзлайне). Debug — только для отладки утечек/asan.
- После **любого** изменения исходников (`.cpp/.h`) или шейдеров
  (`.frag/.vert/.comp/.glsl`) — **полная пересборка обязательна**.
  Если после отката `ninja` пишет `no work to do`, а лог содержит строки,
  которых нет в дереве, — **touch-нуть** все `.cpp/.h/.glsl` и пересобрать
  (см. ловушку ниже).

### Ловушка «старый бинарник» (обязательно знать)

Симптом: лог пишет `terrain PBR graphics pipeline`, хотя в дереве такой
строки нет; или поведение не соответствует коду.

Причина: obj-файлы в `Game/out/release/CMakeFiles/` новее по mtime, чем
откатанные `.cpp`; ninja не пересобирает; линкуется старый бинарник.

Лечение:

```powershell
Get-ChildItem "Game\src" -Recurse -File -Include *.cpp,*.h | ForEach-Object {
    (Get-Item $_.FullName).LastWriteTime = [datetime]::Now
}
Get-ChildItem "Game\shaders" -Recurse -File | ForEach-Object {
    (Get-Item $_.FullName).LastWriteTime = [datetime]::Now
}
# или радикально: удалить Game\out\release\CMakeFiles и пересобрать
& .\Game\build.ps1 -Configuration Release -SmokeTest
```

Проверка: `Get-Item Game\out\release\bin\fits.exe` mtime **после** запуска
`build.ps1`, и лог не содержит маркеров, отсутствующих в дереве.

### Шейдеры

- Шейдер меняется **только вместе** с его пайплайном и `CMakeLists.txt`
  (если меняется набор includes).
- `planet-detailed.frag` **не привязан к пайплайну** в бейзлайне. Его
  активация (`detailedPipeline_`) — отдельная, хорошо обоснованная задача
  с обязательным тестом на Intel Arc TDR. Не активировать «в лоб».
- GLSL-включения (`#include "planet/..."`) обязаны остаться валидными
  после изменения. `glslc` компилирует каждый `.spv`; ошибка любого —
  падение сборки.

### Тесты

- Любое новое поведение — новый тест в `Game/tests/` (Catch2), имя
  `<Система>Tests.cpp`.
- Smoke-сценарий (`main.cpp`, `--smoke-test`) — **не укорачивать** без
  явной причины. Он покрывает orbit → surface → cave entrance → cave
  interior → character → moon → orbit и 480+ кадров.
- `catch_discover_tests` подхватывает новые тесты автоматически.

## 3. После работы

1. `git add -A` только тех файлов, что изменил ты.
2. `git diff --cached --stat` — перепроверить, что в коммите только твоё.
3. Коммит-сообщение: что, почему, как проверено (см. пример в
   `git log -1 18f4548`).
4. `git push origin main` — **только с явного разрешения пользователя**
   (ветка защищена, авто-push блокируется).
5. Если добавлены новые факты/ограничения — обновить
   `docs/architecture/STABLE_BASELINE.md` или `RENDERING_STACK.md` и
   `docs/agents/DECISION_LOG.md`.

## 4. Запрещено

- Коммитить `Game/assets/`, `Game/out/`, `.vcpkg/`, `ninja/`,
  `git-assets/`, `blender-mcp/`, `Concept - Arts/` (все в `.gitignore`).
- Модифицировать скачанные библиотеки в `Game/vcpkg.json`-зависимостях
  или `Game/git-assets/`.
- Добавлять mesh shaders / Vulkan 1.4 requirements без capability check
  и fallback (GPU — AMD iGPU с Vulkan 1.3; целевая — Intel Arc).
- Использовать magnitude `TerrainDensity` как safe sphere-tracing step.
- Представлять незавершённые системы как завершённые.
- Push на `main` без явного запроса пользователя.
- Изменять `AGENTS.md`, `CMakeLists.txt`, `build.ps1`, `vcpkg.json`
  без явной задачи и проверки.

## 5. Эскалация

Если:
- два раза подряд не удаётся получить зелёный smoke после изменений,
- возникает GPU driver reset / TDR,
- требуется менять `CMakeLists.txt` / `vcpkg.json` / `build.ps1`,
- требуется push на `main`,
- требуется удалить или переименовать файлы в `Game/src`, `Game/shaders`,
  `Game/tests` —

**стоп, спросить у пользователя**. Не продолжать «вслепую».

## 6. Быстрые команды

```powershell
# статус
cd "D:\Fire In The Sky"; git status --short; git log --oneline -3

# пересборка + smoke (Release)
& .\Game\build.ps1 -Configuration Release -SmokeTest

# PBR-поверхность (выкл по умолчанию; на Intel Arc — device lost, см. DECISION_LOG O-001)
& .\Game\out\release\bin\fits.exe --pbr --smoke-test

# только юнит-тесты
& .\Game\build.ps1 -Configuration Release
# (ctest запускается внутри build.ps1)

# интерактивный запуск
& .\Game\build.ps1 -Configuration Release -Run

# hotkey-референс (из AGENTS.md)
# F1 orbit | F2 surface | F3 LOD colors | F4 cave entrance | F5 cave interior
# F6/F7/F8 sunset/noon/night | F9 moon | [ ] solar time
# Z / Ctrl+Wheel focal length (18-200 mm)
# 1-4 diagnostic stages (GEO/MAT/LIT/FULL)
```
