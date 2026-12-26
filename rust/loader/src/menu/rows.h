// The window's contents: plain data from Rust, drawn here, and what the user changed as plain data back. No Rust code
// runs between two Dear ImGui calls, so a frame is never left half drawn. gui.cpp draws it with Materia's own Dear ImGui,
// reshade.cpp with ReShade's: `ImGui` is a different one in each. The structs are also in gui.rs.
#pragma once
#include "imgui.h"

struct Row {
    int id;
    const char* label;
    const char* help;
    const char* const* choices;  // null: a switch (on: chosen = 1) with the slider beside it
    int choice_count, chosen;
    int has_slider, value, min, max;
};
struct Page {
    const char* name;
    const Row* rows;  // the ones that work at once, then the ones for the next start
    int live_count, count;
};
struct View {
    const char* status;  // or null
    const char* note;    // or null
    const Page* pages;
    int page_count;
};

enum ChangeKind { PICKED, SWITCHED, MOVED, RELEASED };  // MOVED: while the slider is dragged; RELEASED: its last value
struct Change {
    int row, kind, value;
};
struct Changes {
    int count;
    Change list[8];
};

static void add_change(Changes& out, const Row& r, ChangeKind kind, int value) {
    if (out.count < 8) out.list[out.count++] = { r.id, kind, value };
}

static const float LABEL_EM = 15.0f;  // label column width, in font sizes

static void slider(const Row& r, const char* format, Changes& out) {
    int value = r.value;
    if (ImGui::SliderInt("##value", &value, r.min, r.max, format, ImGuiSliderFlags_AlwaysClamp) && value != r.value)
        add_change(out, r, MOVED, value);
    if (ImGui::IsItemDeactivatedAfterEdit()) add_change(out, r, RELEASED, value);
}

static void draw_row(const Row& r, Changes& out) {
    ImGui::PushID(r.id);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(r.label);
    if (ImGui::IsItemHovered(0)) ImGui::SetTooltip("%s", r.help);
    ImGui::SameLine(ImGui::GetFontSize() * LABEL_EM);
    ImGui::SetNextItemWidth(-1.0f);
    if (!r.choices) {
        bool on = r.chosen != 0;
        if (ImGui::Checkbox("##on", &on)) add_change(out, r, SWITCHED, on);
        if (ImGui::IsItemHovered(0)) ImGui::SetTooltip("Off: the game's FOV");
        ImGui::SameLine(0.0f, -1.0f);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::BeginDisabled(!on);
        slider(r, "%d", out);
        ImGui::EndDisabled();
    } else {
        if (ImGui::BeginCombo("##choice", r.choices[r.chosen], 0)) {
            for (int c = 0; c < r.choice_count; ++c) {
                if (ImGui::Selectable(r.choices[c], c == r.chosen, 0, ImVec2(0, 0)) && c != r.chosen)
                    add_change(out, r, PICKED, c);
                if (c == r.chosen) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (r.has_slider) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("  Custom scale");
            ImGui::SameLine(ImGui::GetFontSize() * LABEL_EM);
            ImGui::SetNextItemWidth(-1.0f);
            slider(r, "%d%%", out);
        }
    }
    ImGui::PopID();
}

static void draw_header(const View& v) {
    ImGui::TextDisabled("Changes apply now and are saved for Materia.");
    if (v.status) ImGui::TextUnformatted(v.status);
}
static void draw_page(const Page& p, Changes& out) {
    for (int i = 0; i < p.count; ++i) {
        if (i == p.live_count) ImGui::TextDisabled("After restart:");
        draw_row(p.rows[i], out);
    }
}
static void draw_footer(const View& v) {
    if (v.note) ImGui::TextWrapped("%s", v.note);
    ImGui::TextDisabled("DLSS model, mods and startup options: in Materia.");
}
