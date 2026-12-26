// For the tests only: what an add-on needs of ReShade's Dear ImGui, answered by Materia's own, and a frame with a window
// around Materia's, as ReShade makes it.
#include <windows.h>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#undef ImGui
#include "reshade_overlay.hpp"

extern "C" {

const imgui_function_table* materia_test_table() {
    static imgui_function_table t;
    t.GetVersion = &MGui::GetVersion;
    t.GetFontSize = &MGui::GetFontSize;
    t.SetNextItemWidth = &MGui::SetNextItemWidth;
    t.AlignTextToFramePadding = &MGui::AlignTextToFramePadding;
    t.TextUnformatted = &MGui::TextUnformatted;
    t.TextV = &MGui::TextV;
    t.TextDisabledV = &MGui::TextDisabledV;
    t.TextWrappedV = &MGui::TextWrappedV;
    t.SetTooltipV = &MGui::SetTooltipV;
    t.SameLine = &MGui::SameLine;
    t.Spacing = &MGui::Spacing;
    t.PushID4 = static_cast<void (*)(int)>(&MGui::PushID);
    t.PopID = &MGui::PopID;
    t.BeginCombo = &MGui::BeginCombo;
    t.EndCombo = &MGui::EndCombo;
    t.Selectable = static_cast<bool (*)(const char*, bool, ImGuiSelectableFlags, const ImVec2&)>(&MGui::Selectable);
    t.SetItemDefaultFocus = &MGui::SetItemDefaultFocus;
    t.SliderInt = &MGui::SliderInt;
    t.Checkbox = &MGui::Checkbox;
    t.CollapsingHeader = static_cast<bool (*)(const char*, ImGuiTreeNodeFlags)>(&MGui::CollapsingHeader);
    t.IsItemHovered = &MGui::IsItemHovered;
    t.IsItemDeactivatedAfterEdit = &MGui::IsItemDeactivatedAfterEdit;
    t.BeginDisabled = &MGui::BeginDisabled;
    t.EndDisabled = &MGui::EndDisabled;
    return &t;
}

void materia_test_frame(int width, int height, void (*window)(void* runtime)) {
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    MGui::GetIO().DisplaySize = ImVec2((float)width, (float)height);
    MGui::NewFrame();
    MGui::SetNextWindowPos(ImVec2(0, 0));
    MGui::SetNextWindowSize(ImVec2((float)width, (float)height));
    MGui::Begin("ReShade", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize);
    window(nullptr);
    MGui::End();
    MGui::Render();
}

}
