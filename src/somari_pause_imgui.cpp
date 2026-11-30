/*
 * somari_pause_imgui.cpp - the title-screen menu, drawn with ImGui.
 *
 * The host calls this inside its own ImGui frame, after the picture, and only
 * in a windowed build linked with recomp-ui. While the overlay reports itself
 * open (somari_pause.c) the host pauses the machine and enables ImGui's
 * keyboard and gamepad navigation, so the buttons answer to arrows/D-pad and
 * Enter/A without any input plumbing of their own.
 */
#include "somari_pause.h"

#include "imgui.h"

namespace {

bool s_was_open;
int s_focus_requests;

}  // namespace

extern "C" void somari_pause_render(void)
{
    if (!somari_pause_is_open()) {
        s_was_open = false;
        return;
    }
    if (!s_was_open) {
        s_was_open = true;
        s_focus_requests = 2;
    }

    const ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    if (s_focus_requests > 0) {
        ImGui::SetNextWindowFocus();
        --s_focus_requests;
    }
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoCollapse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 16.0f));
    ImGui::Begin("##somari-title-menu", nullptr, flags);
    ImGui::PopStyleVar();

    ImGui::TextUnformatted("SOMARI");
    ImGui::Separator();
    ImGui::Spacing();

    const ImVec2 button_size(240.0f, 42.0f);
    if (s_focus_requests == 1) ImGui::SetKeyboardFocusHere();
    if (ImGui::Button("START GAME", button_size)) somari_pause_start_game();
    if (ImGui::Button("LEVEL SELECT", button_size)) somari_pause_level_select();

    ImGui::Spacing();
    ImGui::TextDisabled("Enter / A  choose      Esc / B  back");
    ImGui::End();

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
        somari_pause_close();
}
