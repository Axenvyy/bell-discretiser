#include "surface_viewer.cpp"

#include <cstdlib>
#include <iostream>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void wait_for_calculation() {
    require(g.calculation.valid(), "Calculation did not start.");
    require(g.calculation.wait_for(std::chrono::seconds(30)) == std::future_status::ready,
            "Calculation did not finish in time.");
    finish_calculation();
}

void test_controls() {
    g.panel = true;
    g.options.iterations = 3;
    g.rule_x.select_preset(3);
    g.rule_y.select_preset(0);
    require(create_controls(), "Could not create viewer controls.");
    start_calculation();
    require(g.calculation.valid() && !IsWindowEnabled(g.timeline) &&
                !IsWindowEnabled(g.recalculate),
            "Controls should be disabled while the history is calculated.");
    wait_for_calculation();
    require(GetParent(g.timeline) == g.window &&
                g.history.iterations.size() == 4 && IsWindowEnabled(g.timeline) &&
                IsWindowEnabled(g.recalculate),
            "Completed calculation should enable the timeline.");
    require(g.history.iterations.back().fit.sigma_x > g.history.iterations.front().fit.sigma_x &&
                std::abs(g.history.iterations.back().fit.sigma_y -
                         g.history.iterations.front().fit.sigma_y) < 1e-8,
            "The selected x and y rules must be applied independently.");
    build_mesh();
    const auto initial_surface = g.mesh.position;
    SendMessageW(g.timeline, TBM_SETPOS, TRUE, 2);
    SendMessageW(g.window, WM_HSCROLL, TB_THUMBTRACK, reinterpret_cast<LPARAM>(g.timeline));
    require(g.current == 2 && !g.playing, "Timeline should select and pause at the requested iteration.");
    build_mesh();
    require(!initial_surface.empty() && initial_surface != g.mesh.position,
            "The selected iteration should change the surface geometry.");

    SetWindowTextW(g.fields[8], L"2");
    require(!IsWindowEnabled(g.timeline), "Editing inputs must disable the stale timeline.");
    start_calculation();
    wait_for_calculation();
    require(g.history.iterations.size() == 3 && IsWindowEnabled(g.timeline),
            "Recalculation should use the edited iteration count.");

    SendMessageW(g.selectors[0], CB_SETCURSEL, 0, 0);
    SendMessageW(g.window, WM_COMMAND, MAKEWPARAM(kRuleX, CBN_SELCHANGE), 0);
    SendMessageW(g.selectors[1], CB_SETCURSEL, 3, 0);
    SendMessageW(g.window, WM_COMMAND, MAKEWPARAM(kRuleY, CBN_SELCHANGE), 0);
    require(!IsWindowEnabled(g.timeline), "Changing a rule must invalidate the timeline.");
    start_calculation();
    wait_for_calculation();
    require(std::abs(g.history.iterations.back().fit.sigma_x -
                     g.history.iterations.front().fit.sigma_x) < 1e-8 &&
                g.history.iterations.back().fit.sigma_y > g.history.iterations.front().fit.sigma_y,
            "Recalculation must use the newly selected rules.");

    SetWindowTextW(g.fields[2], L"-1");
    start_calculation();
    require(!g.calculation.valid() && !IsWindowEnabled(g.timeline) &&
                IsWindowEnabled(g.recalculate),
            "Invalid settings must not start a calculation or enable stale results.");

    SetWindowTextW(g.fields[2], L"0.5");
    SetWindowTextW(g.fields[5], L"0.00001");
    start_calculation();
    wait_for_calculation();
    require(!g.error.empty() && g.history.iterations.empty() &&
                !IsWindowEnabled(g.timeline) && IsWindowEnabled(g.recalculate),
            "Calculation errors should be reported without enabling stale history.");

    SetWindowTextW(g.fields[5], L"0.05");
    SetWindowTextW(g.fields[8], L"1000");
    start_calculation();
    require(g.calculation.valid(), "Cancellable calculation did not start.");
    *g.cancelled = true;
    require(g.calculation.wait_for(std::chrono::seconds(30)) == std::future_status::ready &&
                g.calculation.get().iterations.empty(),
            "Closing the viewer should stop calculation at an iteration boundary.");
}

}  // namespace

int main() {
    try {
        WNDCLASSW cls = {};
        cls.lpfnWndProc = window_proc;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = L"SurfaceViewerControlTest";
        require(RegisterClassW(&cls) != 0, "Could not register test window.");
        g.window = CreateWindowExW(0, cls.lpszClassName, L"Surface test",
                                   WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, 0, 1280, 800,
                                   nullptr, nullptr, cls.hInstance, nullptr);
        require(g.window != nullptr, "Could not create test window.");
        test_controls();
        DestroyWindow(g.window);
        std::cout << "Surface viewer control tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        if (g.cancelled) *g.cancelled = true;
        if (g.calculation.valid()) g.calculation.wait();
        if (g.window) DestroyWindow(g.window);
        std::cerr << "Surface viewer control test failure: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
