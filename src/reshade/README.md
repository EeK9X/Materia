Headers for the in-game Materia window (loader, `materia_window.inc`). Not built on their own.

- `reshade*.hpp`: ReShade add-on API, tag v6.8.0 (github.com/crosire/reshade, BSD-3-Clause, LICENSE-reshade.md).
  One local change: `#include <Windows.h>` -> `<windows.h>` for MinGW on case-sensitive file systems.
- `imgui.h`, `imconfig.h`: Dear ImGui 1.92.5 docking (commit 3912b3d, the one ReShade 6.8.0 uses; MIT, LICENSE-imgui.txt).
  ReShade hands out its ImGui through a function table for this exact version (`IMGUI_VERSION_NUM` 19250).
