// Materia's window in the ReShade overlay: ReShade's header-only add-on API and its Dear ImGui (src/reshade).
#include <windows.h>
#include "imgui.h"
#include "reshade.hpp"
#include "rows.h"

typedef void (*DrawFn)();
typedef void (*OpenFn)(int open);
static DrawFn g_draw;
static OpenFn g_open;

static bool on_open(reshade::api::effect_runtime*, bool open, reshade::api::input_source) {
    g_open(open);
    return false;
}
// Its window can go without a close event (a new swap chain).
static void on_gone(reshade::api::effect_runtime*) { g_open(0); }

extern "C" {

// 0: ReShade refused (the add-on is off there, or it has another version of its API or of Dear ImGui).
int materia_reshade_join(HMODULE self, HMODULE reshade_dll) {
    if (reshade::register_addon(self, reshade_dll)) return 1;
    reshade::unregister_addon(self, reshade_dll);
    return 0;
}
void materia_reshade_leave(HMODULE self, HMODULE reshade_dll) { reshade::unregister_addon(self, reshade_dll); }

// `open` hears when ReShade's window opens and closes. Not with the reshade_overlay event: once an add-on listens to
// that one, ReShade sends it on every frame, open or not.
void materia_reshade_watch(OpenFn open) {
    g_open = open;
    reshade::register_event<reshade::addon_event::reshade_open_overlay>(on_open);
    reshade::register_event<reshade::addon_event::destroy_effect_runtime>(on_gone);
}

// `draw` runs on ReShade's render thread while its window shows Materia's.
void materia_reshade_add_window(DrawFn draw) {
    g_draw = draw;
    reshade::register_overlay("Materia", [](reshade::api::effect_runtime*) { g_draw(); });
}

// The whole window, from inside `draw`.
void materia_reshade_draw(const View* v, Changes* out) {
    draw_header(*v);
    for (int p = 0; p < v->page_count; ++p)
        if (ImGui::CollapsingHeader(v->pages[p].name, p == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0))
            draw_page(v->pages[p], *out);
    ImGui::Spacing();
    draw_footer(*v);
}

}
