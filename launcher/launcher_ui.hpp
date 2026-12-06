#pragma once

#include <algorithm>
#include <array>
#include <string>
#include <imgui.h>
#include "license.hpp"

namespace launcher_ui
{
    inline constexpr float design_width = 480.f;
    inline constexpr float design_height = 610.f;
    enum class action { none, validate, launch, minimize, close };

    struct state
    {
        licensing::access_model& access;
        std::array<char, 257> key{};
        bool show_key = false;
        bool attempted = false;
        bool running = false;
        bool product_available = true;
        std::string launch_message;
    };

    inline ImU32 rgb(unsigned colour, unsigned alpha = 255)
    {
        return IM_COL32((colour >> 16) & 255, (colour >> 8) & 255, colour & 255, alpha);
    }

    inline void apply_style()
    {
        auto& style = ImGui::GetStyle();
        style.WindowPadding = {0, 0};
        style.WindowBorderSize = 0;
        style.FramePadding = {14, 13};
        style.FrameRounding = 10;
        style.FrameBorderSize = 1;
        style.Colors[ImGuiCol_Text] = {0.93f, 0.95f, 1.f, 1.f};
        style.Colors[ImGuiCol_TextDisabled] = {0.47f, 0.52f, 0.62f, 1.f};
        style.Colors[ImGuiCol_FrameBg] = {0.05f, 0.07f, 0.105f, 1.f};
        style.Colors[ImGuiCol_FrameBgHovered] = {0.07f, 0.1f, 0.16f, 1.f};
        style.Colors[ImGuiCol_FrameBgActive] = {0.07f, 0.1f, 0.16f, 1.f};
        style.Colors[ImGuiCol_Border] = {0.15f, 0.19f, 0.27f, 1.f};
        style.Colors[ImGuiCol_CheckMark] = {0.39f, 0.58f, 1.f, 1.f};
        style.Colors[ImGuiCol_TextSelectedBg] = {0.2f, 0.36f, 0.7f, 0.7f};
    }

    // Rendering returns an intent; process launch and license handling stay outside
    // the view, which also lets the capture test exercise the real interface.
    inline action render(state& model)
    {
        auto& io = ImGui::GetIO();
        const float scale = (std::min)(io.DisplaySize.x / design_width, io.DisplaySize.y / design_height);
        const ImVec2 origin{(io.DisplaySize.x - design_width * scale) * .5f,
                            (io.DisplaySize.y - design_height * scale) * .5f};
        const auto point = [&](float x, float y) { return ImVec2{origin.x + x * scale, origin.y + y * scale}; };
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("rave launcher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar);
        ImGui::SetWindowFontScale(scale);
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled({0, 0}, io.DisplaySize, rgb(0x0b0f17));
        const auto text = [&](float x, float y, float size, unsigned colour, const char* label, float wrap = 0.f)
        {
            draw->AddText(ImGui::GetFont(), size * scale, point(x, y), rgb(colour), label, nullptr, wrap * scale);
        };
        const auto panel = [&](float x, float y, float w, float h, unsigned colour, float radius = 18.f)
        {
            draw->AddRectFilled(point(x, y), point(x + w, y + h), rgb(colour), radius * scale);
        };
        const auto button = [&](const char* id, const char* label, float x, float y, float w, float h,
                                bool primary = false, bool enabled = true)
        {
            ImGui::SetCursorScreenPos(point(x, y));
            ImGui::BeginDisabled(!enabled);
            const bool clicked = ImGui::InvisibleButton(id, {w * scale, h * scale}, ImGuiButtonFlags_EnableNav);
            const bool hovered = ImGui::IsItemHovered();
            const bool focused = ImGui::IsItemFocused();
            const unsigned colour = !enabled ? 0x192232 : primary ? (hovered ? 0x598bff : 0x4479ef) :
                (hovered ? 0x24324a : 0x192334);
            panel(x, y, w, h, colour, 10);
            if (focused)
                draw->AddRect(point(x + 1, y + 1), point(x + w - 1, y + h - 1), rgb(0x9bbcff), 10 * scale, 0, 1.5f * scale);
            const auto label_size = ImGui::CalcTextSize(label);
            draw->AddText(point(x + (w - label_size.x / scale) * .5f,
                                y + (h - label_size.y / scale) * .5f),
                          rgb(enabled ? 0xf1f5ff : 0x637087), label);
            ImGui::EndDisabled();
            return clicked;
        };
        action intent = action::none;

        // Window chrome. Only the empty strip is draggable in the native host.
        panel(28, 22, 30, 30, 0x4479ef, 9);
        text(37, 26, 21, 0xffffff, "r");
        text(70, 27, 19, 0xf0f4ff, "rave");
        text(122, 30, 12, 0x65738b, "/ launcher");
        if (button("minimize", "-", 395, 23, 28, 28)) intent = action::minimize;
        if (button("close", "x", 431, 23, 28, 28)) intent = action::close;

        text(36, 91, 11, 0x7da6ff, "ACESSO AO RAVE");
        text(36, 117, 28, 0xf3f6ff, "Bem-vindo de volta.");
        text(36, 158, 14, 0x8694ab, "Seu próximo acesso começa aqui.");

        const bool development = model.access.development_mode();
        panel(36, 196, 407, 66, 0x131f32, 12);
        draw->AddCircleFilled(point(53, 214), 3 * scale, rgb(0x78a7ff));
        text(66, 205, 13, 0xc1d5f8, development ? "Versão de desenvolvimento" : "Acesso por licença");
        text(51, 230, 12, 0x899bb6, development ? "O sistema de keys será conectado em breve." : "Sua key será validada antes de iniciar.");

        text(36, 284, 13, 0xd3dbea, "Sua key de acesso");
        ImGui::SetCursorScreenPos(point(36, 307));
        ImGui::SetNextItemWidth(407 * scale);
        const auto flags = ImGuiInputTextFlags_EnterReturnsTrue |
            (model.show_key ? ImGuiInputTextFlags_None : ImGuiInputTextFlags_Password);
        if (ImGui::InputTextWithHint("##license", "Cole sua key aqui", model.key.data(), model.key.size(), flags) && !model.running)
            intent = action::validate;

        // One control per action.
        //
        // There used to be a "Validar key" button here as well as the large one
        // below, and both did exactly the same thing: the pair was redundant, and
        // worse, ambiguous -- with two buttons that both validate, neither reads
        // as the main one. The large button already changes its own label to
        // "Validar e iniciar" when there is nothing authorized yet, so it covers
        // both cases and this one is removed.
        //
        // Enter in the field still validates. That is not a second control, it is
        // the same one reached by keyboard, and the field advertises it by
        // returning true on Enter.
        ImGui::SetCursorScreenPos(point(36, 365));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {3 * scale, 3 * scale});
        ImGui::Checkbox("Mostrar key", &model.show_key);
        ImGui::PopStyleVar();

        std::string detail;
        if (!model.launch_message.empty()) detail = model.launch_message;
        else if (model.attempted) detail = model.access.current().message;
        else detail = "Nenhuma key é necessária durante o desenvolvimento.";
        if (!development && !model.attempted && model.launch_message.empty()) detail = "Aguardando validação da licença.";
        text(36, 407, 12, model.attempted && model.access.current().state != licensing::status::authorized ? 0xf2b99c : 0x8798b1,
             detail.c_str(), 407);
        const bool authorized = model.access.can_launch();
        const bool has_key = std::string_view(model.key.data()).find_first_not_of(" \t\r\n\f\v") != std::string_view::npos;
        const bool enabled = model.product_available && (authorized || has_key) && !model.running;
        const char* launch_label = model.running ? "Rave em execução" : development && model.access.current().state != licensing::status::authorized ?
            "Iniciar em desenvolvimento  >" : authorized ? "Iniciar rave  >" : "Validar e iniciar  >";
        if (button("launch", launch_label, 36, 468, 407, 48, true, enabled))
            intent = authorized ? action::launch : action::validate;
        text(36, 531, 11, 0x60718c, "Abra o Roblox e entre em um jogo antes de iniciar.");

        draw->AddLine(point(28, 570), point(452, 570), rgb(0x202a3b));
        draw->AddCircleFilled(point(35, 589), 3 * scale, rgb(model.product_available ? 0x73c7a4 : 0xefaa83));
        text(47, 582, 11, 0x7f91a9, model.product_available ? "Aplicativo encontrado" : "rave.exe não encontrado nesta pasta");
        ImGui::End();
        return intent;
    }
}
