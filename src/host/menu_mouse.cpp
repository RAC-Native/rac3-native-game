// orig: (none) The mouse in the extended menus: menu_mouse.h, docs/menu-mouse.md.
#include <host/menu_mouse.h>

#include <rac/ui/cursor.h>
#include <rac/ui/pointer.h>

#include <GLFW/glfw3.h>
#include <atomic>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>

namespace rac3::host::menu_mouse {

namespace {

// libpad's bits (the host's PadState, 1 = pressed)
constexpr uint16_t kL1 = 0x0004, kR1 = 0x0008, kTriangle = 0x0010, kCross = 0x0040;
constexpr uint16_t kUp = 0x1000, kDown = 0x4000;

// --- the drawing's side
std::mutex g_lock;
Screen g_screen;
uint64_t g_serial = 0;
// Only publish the selected page to the drawing thread. A different
// question, even above the same save slots, always starts on No.
std::atomic<uint32_t> g_yes{0};

// --- testing: RAC3_MOUSE_SCRIPT="<frame>:<x>,<y>[,<buttons>];..." the mouse from a host frame on, in thousandths of the
// window (0..1000 both ways), buttons any of l (left held), r (right held), u / d (one wheel notch); RAC3_MENU_MOUSE_LOG=1
// what it did
struct ScriptStep {
    uint64_t frame = 0;
    float x = 0.0f, y = 0.0f;
    bool left = false, right = false;
    int wheel = 0;
};
std::vector<ScriptStep> parse_script(const char* s) {
    std::vector<ScriptStep> out;
    while (s != nullptr && *s != 0) {
        ScriptStep st{};
        char buttons[8] = {};
        unsigned long long fr = 0;
        if (std::sscanf(s, "%llu:%f,%f,%7[lrud]", &fr, &st.x, &st.y, buttons) >= 3) {
            st.frame = fr;
            st.left = std::strchr(buttons, 'l') != nullptr;
            st.right = std::strchr(buttons, 'r') != nullptr;
            st.wheel = std::strchr(buttons, 'u') != nullptr ? -1 : std::strchr(buttons, 'd') != nullptr ? 1 : 0;
            out.push_back(st);
        }
        s = std::strchr(s, ';');
        if (s != nullptr) ++s;
    }
    return out;
}

// --- the host's side
struct State {
    rac::ui::Pointer pointer;
    rac::ui::Menu menu;
    std::vector<ScriptStep> script;
    size_t script_at = 0;
    bool scripted = false, log = false;
    ScriptStep now{};

    Screen screen;            // the boxes last drawn
    uint64_t seen = 0;        // their serial
    int age = 1000;           // host frames since a menu was drawn
    bool open = false;
    uint32_t page = 0;        // (the screen's identity: Item::owner)

    // the pad's answer: a row to bring the choice to (its group's), the presses on their way
    int target = -1, group = 0, last_dir = 0, pressed_from = -1, stuck = 0;
    uint64_t pressed_at = 0;  // (the serial when the last move was pressed: the next waits for its drawing)
    int waited = 0;
    uint32_t dead[2] = {};    // (the rows the game was seen to skip, on the page shown)
    bool confirm = false;
    uint16_t confirm_with = 0;  // (Cross, or a row's arrow's button)
    uint16_t press = 0;       // a button to press (back, a prompt, a wheel's step)
    uint16_t added = 0, held = 0, answered = 0;
    bool released = true;

    // the cursor
    GLFWcursor* cursors[2] = {};
    int size = 0, shown_as = -3;

    State() {
        if (const char* s = std::getenv("RAC3_MOUSE_SCRIPT"); s != nullptr && *s != 0) {
            script = parse_script(s);
            scripted = true;
        }
        log = std::getenv("RAC3_MENU_MOUSE_LOG") != nullptr || scripted;
    }

    void drop() { target = -1, confirm = false, last_dir = 0, pressed_from = -1, stuck = 0; }

    // -1 the system's, -2 hidden, 0 over nothing, 1 over an item
    void cursor(GLFWwindow* win, int which, bool captured) {
        if (which >= 0) {
            int ww = 0, wh = 0;
            glfwGetWindowSize(win, &ww, &wh);
            if (const int sz = rac::ui::cursor_size(wh); sz != size) {
                // (the menus' ivory and gold, their highlight's over an item)
                constexpr rac::ui::CursorStyle kStyles[2] = {{{0xff, 0xf1, 0xbc}, {0xe9, 0xaa, 0x50}, {0x80, 0x50, 0x23}, {16, 13, 11}},
                                                             {{0xff, 0xef, 0x9c}, {0xff, 0xc5, 0x49}, {0xb5, 0x74, 0x29}, {16, 13, 11}}};
                glfwSetCursor(win, nullptr);
                for (int i = 0; i < 2; ++i) {
                    if (cursors[i] != nullptr) glfwDestroyCursor(cursors[i]);
                    rac::ui::CursorImage img = rac::ui::cursor_image(sz, kStyles[i]);
                    const GLFWimage g{img.size, img.size, img.rgba.data()};
                    cursors[i] = glfwCreateCursor(&g, img.hot_x, img.hot_y);  // (null: the system's arrow)
                }
                size = sz;
                shown_as = -3;
            }
        }
        if (which == shown_as) return;
        shown_as = which;
        glfwSetCursor(win, which >= 0 ? cursors[which] : nullptr);
        if (!captured) glfwSetInputMode(win, GLFW_CURSOR, which == -2 ? GLFW_CURSOR_HIDDEN : GLFW_CURSOR_NORMAL);
    }
};

State& st() {
    static State s;
    return s;
}

}  // namespace

void publish(Screen s) {
    std::lock_guard<std::mutex> lk(g_lock);
    g_screen = std::move(s);
    ++g_serial;
}

bool question() { return st().open && st().screen.affirmative; }
bool yes_selected(uint32_t page) { return page != 0 && g_yes.load() == page; }
bool open() { return st().open && st().pointer.active(); }
bool used() { return st().pointer.used(); }
void wheel(double dy) { st().pointer.wheel(dy); }

bool poll(GLFWwindow* win, bool on, bool cursor_free, uint64_t frame) {
    State& m = st();
    uint64_t serial = 0;
    {
        std::lock_guard<std::mutex> lk(g_lock);
        serial = g_serial;
        if (serial != m.seen) m.screen = g_screen;
    }
    if (serial != m.seen) m.seen = serial, m.age = 0;
    else if (m.age < 1000) ++m.age;
    // (a menu drawn in the last few host frames: a frame's drawing can lag the game's or be skipped)
    const bool open = m.age < 8 && !cursor_free && m.screen.canvas_w > 0.0f;
    if (open && !m.screen.items.empty() && m.screen.items.front().owner != m.page) {
        if (m.log)
            std::fprintf(stderr, "[menu-mouse] frame %llu: page %08x -> %08x\n", static_cast<unsigned long long>(frame), m.page,
                         m.screen.items.front().owner);
        g_yes.store(0);
        m.page = m.screen.items.front().owner;
        m.menu.cancel();
        m.drop();
        m.dead[0] = m.dead[1] = 0;
    }
    if (open != m.open && m.log)
        std::fprintf(stderr, "[menu-mouse] frame %llu: %s\n", static_cast<unsigned long long>(frame), open ? "a menu" : "no menu");
    m.open = open;
    m.pointer.set_enabled(on);
    m.pointer.set_active(open);
    const bool takes = m.pointer.active();  // (a menu with Mouse in Menus off: the mouse is the game's)

    // the mouse: the window's, or the test's
    while (m.script_at < m.script.size() && m.script[m.script_at].frame <= frame) {
        const ScriptStep& s = m.script[m.script_at++];
        if (s.wheel != 0) m.pointer.wheel(s.wheel < 0 ? 1.0 : -1.0);
        m.now = s;
    }
    rac::ui::Mapping map;
    map.canvas_w = m.screen.canvas_w > 0.0f ? m.screen.canvas_w : 1.0f;
    map.canvas_h = m.screen.canvas_h > 0.0f ? m.screen.canvas_h : 1.0f;
    if (m.scripted) {
        map.view = {0.0f, 0.0f, 1000.0f, 1000.0f};
        m.pointer.set_mapping(map);
        if (open) m.pointer.sample(m.now.x, m.now.y, m.now.left, m.now.right, true);
    } else if (win != nullptr) {
        int ww = 0, wh = 0;
        glfwGetWindowSize(win, &ww, &wh);
        const bool focused = glfwGetWindowAttrib(win, GLFW_FOCUSED) != 0;
        const bool captured = glfwGetInputMode(win, GLFW_CURSOR) == GLFW_CURSOR_DISABLED;
        if (takes && ww > 0 && wh > 0) {
            // (the menu's canvas fills the window: menu_screen.h's width follows the window's shape)
            map.view = {0.0f, 0.0f, static_cast<float>(ww), static_cast<float>(wh)};
            m.pointer.set_mapping(map);
            double x = 0.0, y = 0.0;
            glfwGetCursorPos(win, &x, &y);
            m.pointer.sample(x, y, glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS,
                             glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS, focused && x >= 0.0 && y >= 0.0 && x < ww && y < wh);
            m.cursor(win, !focused ? -1 : !m.pointer.cursor_shown() ? -2 : m.menu.over_item() ? 1 : 0, captured);
        } else {
            m.cursor(win, -1, captured);
        }
    }

    // the menu's side: what the pointer did, the pad's answer
    const rac::ui::PointerFrame p = m.pointer.take();
    if (!open) {
        g_yes.store(0);
        m.menu.cancel();
        m.drop();
        m.press = 0;
        return false;
    }
    const Screen& s = m.screen;
    m.menu.clear();
    for (const rac::ui::Item& it : s.items) {
        const int g = it.index >> kGroupShift, i = it.index & ((1 << kGroupShift) - 1);
        if (it.kind == rac::ui::Item::Kind::kChoice && g < 2 && i < 32 && (m.dead[g] >> i & 1) != 0) continue;
        m.menu.add(it);
    }
    const int group = m.group, chosen = s.chosen[group];
    // (the target counts as chosen while the presses bring the choice there: the confirm waits for it, not for the game)
    const rac::ui::Step step = m.menu.step(p, {m.page, group << kGroupShift | (m.target >= 0 ? m.target : chosen)});
    if (s.affirmative) {
        // The footer's confirm/cancel buttons act on the current answer.
        // Only a click on one of the two answers changes that selection.
        if (step.item.kind == rac::ui::Item::Kind::kButton && step.confirm) {
            m.press = static_cast<uint16_t>(step.item.action);
            return true;
        }
        if (step.choose || step.confirm) g_yes.store(step.item.index == 0 ? m.page : 0);
        m.press = step.back ? kTriangle : step.confirm ? kCross : 0;
        return takes;
    }
    if (step.choose && step.item.kind == rac::ui::Item::Kind::kChoice) {
        const int g = step.item.index >> kGroupShift, i = step.item.index & ((1 << kGroupShift) - 1);
        if (g < 2 && i != s.chosen[g]) m.target = i, m.group = g, m.last_dir = 0, m.stuck = 0, m.pressed_from = -1;
        else if (g < 2) m.target = -1, m.group = g;
    }
    if (step.confirm) {
        if (step.item.kind == rac::ui::Item::Kind::kButton) m.press = static_cast<uint16_t>(step.item.action), m.drop();
        else if (step.item.action != kNoConfirm) m.confirm = true, m.confirm_with = step.item.action != 0 ? static_cast<uint16_t>(step.item.action) : kCross;
    }
    if (step.back) m.press = kTriangle, m.drop();
    if (step.scroll != 0 && m.press == 0) m.press = step.scroll < 0 ? kUp : kDown, m.drop(), m.group = 0;
    if (m.log && (p.left_pressed || p.left_released || step.choose || step.confirm || step.back || step.scroll != 0))
        std::fprintf(stderr, "[menu-mouse] frame %llu: page %08x, pointer %.0f,%.0f%s, chosen %d/%d, target %d/%d%s%s%s\n",
                     static_cast<unsigned long long>(frame), m.page, p.x, p.y, p.left_pressed ? " pressed" : "", s.chosen[0], s.chosen[1],
                     m.group, m.target, m.confirm ? ", confirm" : "", step.back ? ", back" : "",
                     m.press != 0 ? ", a button" : "");
    return takes;
}

uint16_t pad(uint16_t buttons) {
    State& m = st();
    // a pad's or a key's new press puts the pointer to rest and drops what it was doing
    const uint16_t fresh = static_cast<uint16_t>(buttons & ~m.held);
    m.held = buttons;
    if (m.open && m.screen.affirmative) m.answered = buttons;
    else m.answered &= buttons, buttons &= static_cast<uint16_t>(~m.answered);  // (the answer's button, still down: not the next menu's)
    if (!m.open) {
        m.added = 0, m.released = true;
        return buttons;
    }
    if (fresh != 0) {
        if (m.log) std::fprintf(stderr, "[menu-mouse] the pad's %04x: the pointer rests\n", fresh);
        m.pointer.other_input();
        m.drop();
        m.press = 0;
    }
    if (m.screen.affirmative) {
        const auto press = fresh | m.press;
        m.press = 0;
        if (press & kTriangle) return kTriangle;
        if (press & kCross) {
            const bool yes = yes_selected(m.page);
            g_yes.store(0);
            return yes ? m.screen.affirmative : kTriangle;
        }
        if (press & 0xf000) g_yes.store(yes_selected(m.page) ? 0 : m.page);
        return 0;
    }
    uint16_t out = 0;
    if (m.press != 0) {
        if (m.released) out = m.press, m.press = 0;
    } else if (m.released) {
        const int chosen = m.screen.chosen[m.group];
        const bool drawn = m.seen >= m.pressed_at + 3 || ++m.waited > 12;  // (the last press's result drawn, or given up on)
        if (!drawn) {
        } else {
            if (m.pressed_from >= 0 && chosen != m.pressed_from) {
                if ((chosen - m.pressed_from) * m.last_dir < 0 && m.target >= 0) {
                    // (it went round past the end: the rows from there to the target are rows it skips; back to where it was)
                    for (int i = m.pressed_from + m.last_dir; i >= 0 && i < 32 && (i - m.target) * m.last_dir <= 0; i += m.last_dir)
                        m.dead[m.group] |= 1u << i;
                    m.target = m.pressed_from, m.last_dir = 0;
                }
                m.stuck = 0, m.pressed_from = -1;
            }
            if (m.target >= 0 && m.target != chosen && chosen >= 0) {
                const int dir = m.target > chosen ? 1 : -1;
                if ((m.last_dir != 0 && dir != m.last_dir) || m.stuck >= 3) {
                    m.target = -1;  // (the game went past it, or does not move: a row it does not stop on; the choice stays)
                } else {
                    out = m.group == 1 ? (dir > 0 ? kR1 : kL1) : (dir > 0 ? kDown : kUp);
                    m.last_dir = dir;
                    m.pressed_from = chosen;
                    m.pressed_at = m.seen, m.waited = 0;
                    ++m.stuck;
                }
            } else if (m.confirm) {
                out = m.confirm_with != 0 ? m.confirm_with : kCross;
                m.confirm = false;
                m.target = -1;
                m.pressed_at = m.seen, m.waited = 0;
            } else {
                m.target = -1;
            }
        }
    }
    m.added = out;
    m.released = out == 0;  // (a press is let go for a frame before the next: the game reads its edges)
    return static_cast<uint16_t>(buttons | out);
}

}  // namespace rac3::host::menu_mouse
