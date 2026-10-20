// The debug menu: openly invented (decision 3), never part of the port. See dev_menu.h.
#include "dev_menu.h"

#include <game/port_stubs.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rac3::devtools {

namespace {

DevSettings g_settings;
bool g_menu = false;  // the menu and the debug tools: only with --debug-tools / RAC3_DEBUG_TOOLS=1
bool g_prev_toggle = false;
float g_speed_acc = 0.0f;

void tab_game() {
    ImGui::Checkbox("Pause", &g_settings.paused);
    ImGui::SameLine();
    if (ImGui::Button("Step one frame")) g_settings.step_once = true;
    ImGui::Checkbox("Pause while the menu is open", &g_settings.pause_when_open);
    ImGui::SliderFloat("Speed (game frames per 1/60 s)", &g_settings.speed, 0.1f, 4.0f, "%.2f");
    ImGui::Checkbox("The pad goes to the menu while it is open", &g_settings.block_game_input);
    ImGui::Checkbox("Show stats", &g_settings.show_stats);
    ImGui::Separator();
    ImGui::Text("Disc: %s (%s)%s", disc_path().c_str(), disc_boot_elf().c_str(), disc_other_region() ? ", another region" : "");
    const auto& data = disc_data_discs();
    ImGui::Text("Data discs: %zu", data.size());
    for (const auto& d : data) ImGui::BulletText("%s (%s)", d.path.c_str(), d.boot_elf.c_str());
}

void tab_engine() {
    ImGui::Text("Unported calls reached (%zu):", g_logged_port_stubs.size());
    if (ImGui::BeginChild("unported", ImVec2(0, 200), true)) {
        std::vector<std::pair<uint32_t, std::string>> v(g_logged_port_stubs.begin(), g_logged_port_stubs.end());
        std::sort(v.begin(), v.end());
        for (const auto& [a, c] : v) ImGui::Text("0x%08x  from %s", a, c.c_str());
    }
    ImGui::EndChild();
    ImGui::Separator();
    // an EE memory viewer: 16 rows of 4 words from an address
    static char addr_text[16] = "00800000";
    ImGui::SetNextItemWidth(120);
    ImGui::InputText("EE address (hex)", addr_text, sizeof addr_text, ImGuiInputTextFlags_CharsHexadecimal);
    const uint32_t base = static_cast<uint32_t>(std::strtoul(addr_text, nullptr, 16)) & ~0xfu;
    if (ImGui::BeginChild("memory", ImVec2(0, 0), true)) {
        for (uint32_t row = 0; row < 32; ++row) {
            const uint32_t a = base + row * 16;
            if (!ee_is_valid_addr(a, 16)) break;
            uint32_t w[4];
            for (int k = 0; k < 4; ++k) w[k] = ee_read<uint32_t>(a + 4u * static_cast<uint32_t>(k));
            char ascii[17];
            for (int k = 0; k < 16; ++k) {
                const auto c = static_cast<unsigned char>(w[k / 4] >> (8 * (k % 4)));
                ascii[k] = c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '.';
            }
            ascii[16] = 0;
            ImGui::Text("%08x  %08x %08x %08x %08x  %s", a, w[0], w[1], w[2], w[3], ascii);
        }
    }
    ImGui::EndChild();
}

}  // namespace

DevSettings& dev_settings() { return g_settings; }

void dev_menu_init(GLFWwindow* window, bool with_menu) {
    g_menu = with_menu;
    if (!g_menu) return;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(1.2f);
    io.FontGlobalScale = 1.2f;
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
}

void dev_menu_shutdown() {
    if (!g_menu) return;
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    g_menu = false;
}

void dev_menu_poll(GLFWwindow* window) {
    if (!g_menu) return;
    bool toggle = glfwGetKey(window, GLFW_KEY_F1) == GLFW_PRESS;
    GLFWgamepadstate pad;
    if (glfwGetGamepadState(GLFW_JOYSTICK_1, &pad) == GLFW_TRUE) toggle = toggle || pad.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB] == GLFW_PRESS;
    if (toggle && !g_prev_toggle) g_settings.open = !g_settings.open;
    g_prev_toggle = toggle;
}

bool dev_menu_owns_input() { return g_menu && g_settings.open && g_settings.block_game_input; }

int dev_menu_game_frames() {
    if (!g_menu) return 1;
    if (g_settings.step_once) {
        g_settings.step_once = false;
        return 1;
    }
    if (g_settings.paused || (g_settings.open && g_settings.pause_when_open)) return 0;
    g_speed_acc += g_settings.speed;
    const int n = static_cast<int>(g_speed_acc);
    g_speed_acc -= static_cast<float>(n);
    return n;
}

void dev_menu_draw(double update_ms, double frame_ms) {
    if (!g_menu || (!g_settings.open && !g_settings.show_stats)) return;
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    if (g_settings.show_stats) {
        ImGui::SetNextWindowPos(ImVec2(8, 8));
        ImGui::SetNextWindowBgAlpha(0.5f);
        ImGui::Begin("stats", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::Text("%.1f fps  frame %.2f ms  update %.2f ms", frame_ms > 0 ? 1000.0 / frame_ms : 0.0, frame_ms, update_ms);
        ImGui::End();
    }
    if (g_settings.open) {
        ImGui::SetNextWindowSize(ImVec2(720, 600), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(40, 110), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.85f);
        if (ImGui::Begin("Debug menu (R3 / F1)", &g_settings.open)) {
            static const char* force = std::getenv("RAC3_DEVMENU_SHOT");  // testing: a tab shown
            auto tab = [](const char* name) {
                const bool sel = force != nullptr && std::strcmp(force, name) == 0;
                return ImGui::BeginTabItem(name, nullptr, sel ? ImGuiTabItemFlags_SetSelected : 0);
            };
            if (ImGui::BeginTabBar("tabs")) {
                if (tab("Game")) { tab_game(); ImGui::EndTabItem(); }
                if (tab("Engine")) { tab_engine(); ImGui::EndTabItem(); }
                ImGui::EndTabBar();
            }
        }
        ImGui::End();
    }
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

}  // namespace rac3::devtools
