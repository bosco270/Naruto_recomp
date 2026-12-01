// Native Win32 launcher window (NarutoLauncher.exe). Same flow as the AppKit
// window in Sources/main.swift: pick ISO -> verify -> play -> report exit.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "cli.hpp"
#include "core.hpp"

using namespace nnl;

namespace nnl {
std::wstring widen(const std::string& text);
std::string narrow(const std::wstring& text);
}  // namespace nnl

namespace {

enum : UINT { WM_APP_VALIDATED = WM_APP + 1, WM_APP_PLANNED, WM_APP_EXITED };
enum : int { ID_CHOOSE = 100, ID_PLAY, ID_SAVES, ID_SCALE, ID_MUTE };

struct Validation {
    std::wstring file;
    std::optional<GameInspection> game;
    std::optional<EngineProfile> profile;
    std::string error;
};
struct Planned {
    std::optional<LaunchPlan> plan;
    std::string error;
};
struct Exited {
    int code;
    bool normal;
};

struct App {
    HWND window = nullptr;
    HWND title, subtitle, description, fileLabel, choose, play, saves, scale, cadence, mute, progress, status, controls;
    HFONT titleFont = nullptr, bodyFont = nullptr, smallFont = nullptr;
    fs::path resources;
    std::optional<GameInspection> selected;
    std::optional<EngineProfile> profile;
    std::unique_ptr<InstanceLock> lock;
    std::unique_ptr<ChildProcess> child;
    std::thread monitor;
    bool busy = false;
} app;

const wchar_t* kRegistryKey = L"Software\\NarutoNativeLauncher";

void setText(HWND control, const std::string& utf8) { SetWindowTextW(control, widen(utf8).c_str()); }

void saveSelection(const std::wstring& path) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == 0) {
        RegSetValueExW(key, L"SelectedISO", 0, REG_SZ, reinterpret_cast<const BYTE*>(path.c_str()),
                       DWORD((path.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }
}
std::wstring loadSelection() {
    wchar_t buffer[32768];
    DWORD size = sizeof buffer;
    if (RegGetValueW(HKEY_CURRENT_USER, kRegistryKey, L"SelectedISO", RRF_RT_REG_SZ, nullptr, buffer, &size) == 0)
        return buffer;
    return {};
}

void setBusy(bool value) {
    app.busy = value;
    bool idle = !value && !app.child;
    EnableWindow(app.choose, idle);
    EnableWindow(app.scale, idle);
    EnableWindow(app.mute, idle);
    EnableWindow(app.play, idle && app.profile.has_value());
    ShowWindow(app.progress, value ? SW_SHOW : SW_HIDE);
    SendMessageW(app.progress, PBM_SETMARQUEE, value, 0);
}

void validate(const std::wstring& path) {
    app.selected.reset();
    app.profile.reset();
    setBusy(true);
    SetWindowTextW(app.fileLabel, fs::path(path).filename().c_str());
    setText(app.status, "Conferindo a estrutura e a integridade da ISO…");
    HWND window = app.window;
    fs::path resources = app.resources;
    std::thread([window, resources, path] {
        auto result = std::make_unique<Validation>();
        result->file = path;
        try {
            result->game = inspectIso(fs::path(path));
            EngineCatalog catalog = readCatalog(resources);
            try { result->profile = supportedGame(*result->game, catalog); } catch (const LauncherError&) {}
        } catch (const std::exception& error) {
            result->error = error.what();
        }
        PostMessageW(window, WM_APP_VALIDATED, 0, reinterpret_cast<LPARAM>(result.release()));
    }).detach();
}

void onValidated(std::unique_ptr<Validation> result) {
    if (!result->game) {
        setText(app.status, result->error);
    } else {
        app.selected = result->game;
        app.profile = result->profile;
        saveSelection(result->file);
        if (app.profile) setText(app.status, "ISO validada. Pronto para jogar.");
        else if (app.selected->serial == "SLES_556.05")
            setText(app.status, "Edição europeia identificada. Esta ISO ainda precisa de validação do motor nativo; "
                                "a execução permanece indisponível nesta build.");
        else
            setText(app.status, "Jogo ou região incompatível: " + app.selected->serial +
                                    ". Selecione Ultimate Ninja 5 europeu (SLES-55605).");
    }
    setBusy(false);
}

void pickIso() {
    wchar_t file[32768] = L"";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof dialog;
    dialog.hwndOwner = app.window;
    dialog.lpstrFilter = L"Imagem de disco ISO (*.iso)\0*.iso\0Todos os arquivos\0*.*\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrTitle = L"Selecione a ISO europeia do seu Ultimate Ninja 5";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (GetOpenFileNameW(&dialog)) validate(file);
}

void startGame() {
    if (!app.selected || !app.profile || app.child || app.busy) return;
    setBusy(true);
    setText(app.status, "Preparando o jogo…");
    static const int kScales[] = {1, 2, 3, 6};
    const LRESULT choice = SendMessageW(app.scale, CB_GETCURSEL, 0, 0);
    int scale = kScales[choice >= 0 && choice < 4 ? choice : 2];
    bool muted = SendMessageW(app.mute, BM_GETCHECK, 0, 0) == BST_CHECKED;
    HWND window = app.window;
    GameInspection selected = *app.selected;
    EngineProfile profile = *app.profile;
    fs::path resources = app.resources;
    std::thread([=] {
        auto result = std::make_unique<Planned>();
        try {
            GameInspection game = inspectIso(pathFromUtf8(selected.path));
            require(game.isoSHA256 == selected.isoSHA256, "A ISO foi alterada. Selecione o arquivo novamente.");
            result->plan = makePlan(game, profile, resources, supportRoot() / "Games" / pathFromUtf8(profile.id),
                                    scale, muted);
        } catch (const std::exception& error) {
            result->error = error.what();
        }
        PostMessageW(window, WM_APP_PLANNED, 0, reinterpret_cast<LPARAM>(result.release()));
    }).detach();
}

void onPlanned(std::unique_ptr<Planned> result) {
    if (!result->plan) {
        setText(app.status, result->error);
        setBusy(false);
        return;
    }
    const LaunchPlan& plan = *result->plan;
    try {
        app.lock = std::make_unique<InstanceLock>(supportRoot() / "game.lock");
        app.child = std::make_unique<ChildProcess>(plan.executable, plan.arguments, plan.environment,
                                                   plan.workingDirectory, plan.log);
    } catch (const std::exception& error) {
        app.child.reset();
        app.lock.reset();
        setText(app.status, error.what());
        setBusy(false);
        return;
    }
    HWND window = app.window;
    ChildProcess* child = app.child.get();
    fs::path log = plan.log;
    if (app.monitor.joinable()) app.monitor.join();
    app.monitor = std::thread([window, child, log] {
        child->wait(-1);
        bool normal = false;
        try {
            normal = child->exitCode() == 0 &&
                     readWholeFile(log, 256ull * 1024 * 1024).find("window closed") != std::string::npos;
        } catch (...) {}
        PostMessageW(window, WM_APP_EXITED, 0, reinterpret_cast<LPARAM>(new Exited{child->exitCode(), normal}));
    });
    setBusy(false);
    setText(app.status, "Jogo em execução. Feche a janela do jogo para retornar.");
}

void onExited(std::unique_ptr<Exited> result) {
    if (app.monitor.joinable()) app.monitor.join();
    app.child.reset();
    app.lock.reset();
    setText(app.status, result->normal ? "Jogo encerrado. Seus saves foram mantidos."
                                       : "O jogo encerrou inesperadamente. Consulte o log na pasta de saves.");
    setBusy(false);
}

void openSaves() {
    try {
        fs::path directory = app.profile ? supportRoot() / "Games" / pathFromUtf8(app.profile->id) : supportRoot();
        fs::create_directories(directory);
        ShellExecuteW(app.window, L"open", directory.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } catch (const std::exception& error) {
        setText(app.status, error.what());
    }
}

HFONT makeFont(int points, int weight, UINT dpi) {
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof metrics;
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof metrics, &metrics, 0);
    LOGFONTW font = metrics.lfMessageFont;
    font.lfHeight = -MulDiv(points, int(dpi), 72);
    font.lfWeight = weight;
    return CreateFontIndirectW(&font);
}

void layout(UINT dpi) {
    auto px = [dpi](int v) { return MulDiv(v, int(dpi), 96); };
    for (HFONT f : {app.titleFont, app.bodyFont, app.smallFont}) if (f) DeleteObject(f);
    app.titleFont = makeFont(20, FW_BOLD, dpi);
    app.bodyFont = makeFont(10, FW_NORMAL, dpi);
    app.smallFont = makeFont(9, FW_NORMAL, dpi);
    int x = px(28), w = px(600), y = px(24);
    auto place = [&](HWND h, int height, HFONT font, int gap = 12) {
        SetWindowPos(h, nullptr, x, y, w, px(height), SWP_NOZORDER);
        SendMessageW(h, WM_SETFONT, WPARAM(font), TRUE);
        y += px(height + gap);
    };
    place(app.title, 38, app.titleFont, 2);
    place(app.subtitle, 20, app.bodyFont);
    place(app.description, 36, app.bodyFont);
    place(app.fileLabel, 22, app.bodyFont);
    int bx = x;
    for (auto [h, width] : {std::pair{app.choose, 150}, std::pair{app.play, 110}, std::pair{app.saves, 170}}) {
        SetWindowPos(h, nullptr, bx, y, px(width), px(30), SWP_NOZORDER);
        SendMessageW(h, WM_SETFONT, WPARAM(app.bodyFont), TRUE);
        bx += px(width + 10);
    }
    y += px(44);
    SetWindowPos(app.scale, nullptr, x, y, px(240), px(200), SWP_NOZORDER);
    SendMessageW(app.scale, WM_SETFONT, WPARAM(app.bodyFont), TRUE);
    y += px(36);
    place(app.cadence, 20, app.smallFont, 6);
    place(app.mute, 22, app.bodyFont);
    place(app.progress, 8, app.bodyFont);
    place(app.status, 54, app.bodyFont);
    place(app.controls, 20, app.smallFont);
    RECT r{0, 0, px(656), y + px(10)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0, dpi);
    SetWindowPos(app.window, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
}

HWND label(HWND parent, const char* text, DWORD extra = 0) {
    return CreateWindowExW(0, L"STATIC", widen(text).c_str(), WS_CHILD | WS_VISIBLE | SS_NOPREFIX | extra, 0, 0, 0, 0,
                           parent, nullptr, nullptr, nullptr);
}
HWND button(HWND parent, const wchar_t* text, int id, DWORD style = BS_PUSHBUTTON) {
    return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(INT_PTR(id)), nullptr, nullptr);
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            app.window = hwnd;
            app.title = label(hwnd, "Naruto Native Launcher");
            app.subtitle = label(hwnd, "Ultimate Ninja 5 · Windows");
            app.description = label(hwnd, "Use sua cópia europeia do jogo (SLES-55605). A edição será conferida antes de iniciar.");
            app.fileLabel = label(hwnd, "Selecione sua ISO para começar.", SS_PATHELLIPSIS);
            app.choose = button(hwnd, L"Selecionar ISO…", ID_CHOOSE);
            app.play = button(hwnd, L"Jogar", ID_PLAY, BS_DEFPUSHBUTTON);
            app.saves = button(hwnd, L"Abrir pasta de saves", ID_SAVES);
            app.scale = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                        0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(INT_PTR(ID_SCALE)), nullptr, nullptr);
            SendMessageW(app.scale, CB_ADDSTRING, 0, LPARAM(L"1× — original"));
            SendMessageW(app.scale, CB_ADDSTRING, 0, LPARAM(L"2× — maior resolução"));
            SendMessageW(app.scale, CB_ADDSTRING, 0, LPARAM(L"3× — Full HD (padrão)"));
            SendMessageW(app.scale, CB_ADDSTRING, 0, LPARAM(L"6× — 4K (pesado)"));
            SendMessageW(app.scale, CB_SETCURSEL, 2, 0);
            app.cadence = label(hwnd, "PAL: ritmo original da ISO europeia, aproximadamente 25 FPS na luta.");
            app.mute = button(hwnd, L"Silenciar o jogo", ID_MUTE, BS_AUTOCHECKBOX);
            SendMessageW(app.mute, BM_SETCHECK, BST_CHECKED, 0);
            app.progress = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | PBS_MARQUEE, 0, 0, 0, 0, hwnd, nullptr,
                                           nullptr, nullptr);
            app.status = label(hwnd, "A ISO permanece no seu computador. Nenhum arquivo é enviado pela internet.");
            app.controls = label(hwnd, "Teclado: Z = X do PS2 · X = círculo · Enter = START · setas = mover");
            layout(GetDpiForWindow(hwnd));
            setBusy(false);
            std::wstring last = loadSelection();
            if (!last.empty() && GetFileAttributesW(last.c_str()) != INVALID_FILE_ATTRIBUTES) validate(last);
            return 0;
        }
        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                         suggested->bottom - suggested->top, SWP_NOZORDER);
            layout(HIWORD(wParam));
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            HWND control = reinterpret_cast<HWND>(lParam);
            bool secondary = control == app.subtitle || control == app.status || control == app.cadence ||
                             control == app.controls;
            SetTextColor(dc, GetSysColor(secondary ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
            SetBkColor(dc, GetSysColor(COLOR_WINDOW));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        }
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case ID_CHOOSE: pickIso(); return 0;
                case ID_PLAY: startGame(); return 0;
                case ID_SAVES: openSaves(); return 0;
            }
            break;
        case WM_APP_VALIDATED: onValidated(std::unique_ptr<Validation>(reinterpret_cast<Validation*>(lParam))); return 0;
        case WM_APP_PLANNED: onPlanned(std::unique_ptr<Planned>(reinterpret_cast<Planned*>(lParam))); return 0;
        case WM_APP_EXITED: onExited(std::unique_ptr<Exited>(reinterpret_cast<Exited*>(lParam))); return 0;
        case WM_CLOSE:
            if (app.child) { setText(app.status, "Feche primeiro a janela do jogo para encerrar o inicializador."); return 0; }
            if (app.busy) { setText(app.status, "Aguarde a operação atual e feche o jogo antes de encerrar."); return 0; }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> args;
    for (int i = 1; i < count; ++i) args.push_back(narrow(wide[i]));
    LocalFree(wide);
    app.resources = resourceRoot(args);

    // One window per user session; the game itself is also guarded by a lock.
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\NarutoNativeLauncher.Window");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(L"NarutoNativeLauncher", nullptr)) SetForegroundWindow(existing);
        return 0;
    }

    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof controls;
    controls.dwICC = ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS;
    InitCommonControlsEx(&controls);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"NarutoNativeLauncher";
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Naruto Native Launcher",
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT,
                                700, 600, nullptr, nullptr, instance, nullptr);
    ShowWindow(hwnd, show);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (app.monitor.joinable()) app.monitor.detach();
    CloseHandle(single);
    return 0;
}
#endif
