// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// Settings > Achievements > Show Achievements: the list on a panel of its
// own over the menu, as the console showed it apart from its settings
// (PR #5: the list beside the options didn't look right). At the top the
// count and the gamerscore, with a bar; then one row per achievement, its
// icon and name, its gamerscore in the accent once unlocked, dimmed before;
// at the bottom what the row under the cursor is for and when it unlocked.
// B or Esc goes back to the page. Drawn inside the settings window, as the
// update dialog is (a popup there: the menu's B is the panel's meanwhile).
#include <stdafx.h>
#include "ui.h"

#include <game/achievements.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>

namespace ui
{
    namespace
    {
        constexpr const char* kPopup = "achievements";
        bool s_openRequested = false;
        int s_focusIndex = -1;  // a pending focus target; navigation wraps at either end
        uint32_t s_cursor = 0;  // the achievement under the cursor (its id); 0: none

        std::string When(int64_t time)
        {
            if (time <= 0)
                return {};
            const std::time_t t = std::time_t(time);
            char date[48] = "";
            if (const std::tm* local = std::localtime(&t))
                std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M", local);
            return date;
        }
    }

    void OpenAchievementsPanel()
    {
        fprintf(stderr, "[settings] menu: Show Achievements\n");
        s_openRequested = true;
    }

    bool AchievementsPanelOpen()
    {
        return ImGui::IsPopupOpen(kPopup);
    }

    void ForgetAchievementsPanel()
    {
        s_openRequested = false;
        s_cursor = 0;
        s_focusIndex = -1;
    }

    bool DrawAchievementsPanel()
    {
        if (s_openRequested)
        {
            s_openRequested = false;
            s_focusIndex = 0;
            s_cursor = 0;
            ImGui::OpenPopup(kPopup);
        }
        if (!ImGui::IsPopupOpen(kPopup))
            return false;

        const float s = Scale();
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float width = std::min(viewport->WorkSize.x - 2 * kSpaceL * s, 820.0f * s);
        const float height = std::min(viewport->WorkSize.y - 2 * kSpaceL * s, 620.0f * s);
        ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        // Opaque: the page's rows mustn't show through.
        ImVec4 background = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
        background.w = 1.0f;
        ImGui::PushStyleColor(ImGuiCol_PopupBg, background);
        const bool open = ImGui::BeginPopupModal(kPopup, nullptr, flags);
        ImGui::PopStyleColor();
        if (!open)
            return false;

        const auto& all = achievements::Data().achievements;
        int total = 0;
        for (const achievements::Achievement& a : all)
            total += a.gamerscore;
        const int unlocked = achievements::UnlockedCount(), score = achievements::UnlockedScore();
        const std::string hint = std::to_string(unlocked) + " of " + std::to_string(all.size()) + " unlocked   " +
            std::to_string(score) + " / " + std::to_string(total) + "G";
        TitleText("Achievements", hint.c_str());
        // The bar: the share of the gamerscore earned.
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f * s);
        ImGui::ProgressBar(total > 0 ? float(score) / float(total) : 0.0f, ImVec2(-FLT_MIN, 6.0f * s), "");
        ImGui::PopStyleVar();
        ImGui::Dummy(ImVec2(0, kSpaceXS * s));

        // The list, scrolling; the footer (up to three lines of text and the legend) below it.
        const float line = ImGui::GetTextLineHeightWithSpacing();
        const float footer = line * 4.0f + kSpaceS * s + ImGui::GetStyle().ItemSpacing.y * 2;
        const float rowHeight = 44.0f * s;
        const float icon = 34.0f * s;
        if (ImGui::BeginChild("list", ImVec2(0, -footer), ImGuiChildFlags_NavFlattened))
        {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const float valueWidth = ImGui::CalcTextSize("350G").x;
            for (int index = 0; index < int(all.size()); ++index)
            {
                const achievements::Achievement& a = all[size_t(index)];
                const bool got = achievements::IsUnlocked(a.id);
                ImGui::PushID(int(a.id));
                const bool focusThis = s_focusIndex == index;
                if (focusThis)
                    ImGui::SetKeyboardFocusHere();
                const ImVec2 pos = ImGui::GetCursorScreenPos();
                ImGui::Selectable("##row", false, ImGuiSelectableFlags_None, ImVec2(0, rowHeight));
                if (focusThis)
                {
                    ImGui::SetItemDefaultFocus();
                    ImGui::SetScrollHereY(0.5f);  // keep the wrapped-to row in view
                    s_focusIndex = -1;
                }
                const bool focused = ImGui::IsItemFocused();
                if (focused || ImGui::IsItemHovered())
                    s_cursor = a.id;
                // ImGui stops at the ends of a child list. Make the achievement
                // list cyclic: at either boundary, carry focus (and scroll) to
                // the opposite row rather than leaving the cursor stranded.
                const bool down = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false)
                    || ImGui::IsKeyPressed(ImGuiKey_DownArrow, false);
                const bool up = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, false)
                    || ImGui::IsKeyPressed(ImGuiKey_UpArrow, false);
                if (focused && down && index == int(all.size()) - 1 && !all.empty())
                    s_focusIndex = 0;
                else if (focused && up && index == 0 && !all.empty())
                    s_focusIndex = int(all.size()) - 1;
                const float mid = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
                const ImVec2 i0(pos.x + kSpaceS * s, mid - icon * 0.5f), i1(i0.x + icon, i0.y + icon);
                if (ImTextureData* tex = AchievementIcon(a.imageId))
                    draw->AddImageRounded(tex->GetTexRef(), i0, i1, ImVec2(0, 0), ImVec2(1, 1),
                        got ? IM_COL32_WHITE : IM_COL32(110, 110, 110, 170), icon * 0.5f);
                else
                    draw->AddCircleFilled(ImVec2(i0.x + icon * 0.5f, mid), icon * 0.5f, ImGui::GetColorU32(ImGuiCol_FrameBg));
                const float textX = i1.x + kSpaceM * s;
                const float right = ImGui::GetItemRectMax().x - kSpaceL * s;
                draw->PushClipRect(ImVec2(textX, i0.y), ImVec2(right - valueWidth - kSpaceM * s, i1.y), true);
                draw->AddText(ImVec2(textX, CentredTextTop(mid)), ImGui::GetColorU32(got ? ImGuiCol_Text : ImGuiCol_TextDisabled),
                    a.name.c_str());
                draw->PopClipRect();
                const std::string value = std::to_string(a.gamerscore) + "G";
                draw->AddText(ImVec2(right - ImGui::CalcTextSize(value.c_str()).x, CentredTextTop(mid)),
                    got ? ImGui::GetColorU32(ImGuiCol_PlotLines) : ImGui::GetColorU32(ImGuiCol_TextDisabled), value.c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndChild();

        // What the row under the cursor is for.
        ImGui::Separator();
        const achievements::Achievement* a = s_cursor ? achievements::Data().Find(s_cursor) : nullptr;
        if (a)
        {
            int64_t time = 0;
            const bool got = achievements::IsUnlocked(a->id, &time);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted((got ? a->unlocked : a->locked).c_str());
            ImGui::PopTextWrapPos();
            if (got)
            {
                const std::string when = When(time);
                PushAccentText();
                ImGui::Text("Unlocked%s%s", when.empty() ? "" : " ", when.c_str());
                PopAccentText();
            }
            else
                ImGui::TextDisabled("Locked");
        }
        else
        {
            ImGui::TextDisabled(" ");
            ImGui::TextDisabled(" ");
        }
        const char* legend = "D-pad: choose   B: back";
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(legend).x));
        ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - line));
        ImGui::TextDisabled("%s", legend);

        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            ImGui::CloseCurrentPopup();
            ForgetAchievementsPanel();
        }
        ImGui::EndPopup();
        return true;
    }
}
