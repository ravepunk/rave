// Standalone desktop launcher. Elevation remains declared in the manifest;
// the product starts without a console after an explicit button click.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <algorithm>
#include <string>
#include <vector>
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include "../roblox-ext/source/overlay/assets/font_inter_medium.h"
#include "launcher_ui.hpp"
#include "hwid.hpp"
#include "license_http.hpp"
#include "process.hpp"
#include "saved_license.hpp"
#include "license_service.hpp"
#include "../roblox-ext/source/framework/build_tag.hpp"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace
{
    constexpr wchar_t window_class[] = L"RaveLauncherDesktop";

    // Whether the program opens without a valid licence.
    //
    // False: the launcher now requires a key the service has authorized. The
    // provider, the fingerprint and the policy are wired and were verified
    // against the live service before this was turned on.
    //
    // There is deliberately no bypass. RAVE_TEST_KEYS is no longer consulted at
    // runtime -- the class still exists in license.hpp because the policy
    // regression uses it, but nothing in this program reads it. That means a
    // service outage locks everyone out, including the operator, and the remedy
    // is the database, not an environment variable.
    constexpr bool development_access = false;

    // The license service. Empty disables the network path entirely and falls
    // back to "not configured", which denies every key -- the right failure for a
    // build that was assembled without an endpoint, rather than a network error
    // that reads as a service outage.
    constexpr const char* license_endpoint = "https://rave-licenses.example.workers.dev/v1/licenses/validate";
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swap_chain = nullptr;
    ID3D11RenderTargetView* render_target = nullptr;
    bool resize_pending = false;
    bool minimized = false;
    UINT next_width = 0, next_height = 0;

    bool create_render_target()
    {
        ID3D11Texture2D* buffer = nullptr;
        if (FAILED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&buffer)))) return false;
        const HRESULT result = device->CreateRenderTargetView(buffer, nullptr, &render_target);
        buffer->Release();
        return SUCCEEDED(result);
    }

    void release_graphics()
    {
        if (context) context->OMSetRenderTargets(0, nullptr, nullptr);
        if (render_target) { render_target->Release(); render_target = nullptr; }
        if (swap_chain) { swap_chain->Release(); swap_chain = nullptr; }
        if (context) { context->Release(); context = nullptr; }
        if (device) { device->Release(); device = nullptr; }
    }

    bool create_graphics(HWND window)
    {
        DXGI_SWAP_CHAIN_DESC descriptor{};
        descriptor.BufferCount = 2;
        descriptor.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        descriptor.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        descriptor.OutputWindow = window;
        descriptor.SampleDesc.Count = 1;
        descriptor.Windowed = TRUE;
        descriptor.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        const auto create = [&](D3D_DRIVER_TYPE type)
        {
            return D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, nullptr, 0,
                D3D11_SDK_VERSION, &descriptor, &swap_chain, &device, nullptr, &context);
        };
        if (FAILED(create(D3D_DRIVER_TYPE_HARDWARE)))
        {
            release_graphics();
            if (FAILED(create(D3D_DRIVER_TYPE_WARP))) return false;
        }
        return create_render_target();
    }

    LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam))
            return TRUE;
        switch (message)
        {
        case WM_NCHITTEST:
        {
            POINT mouse{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            ScreenToClient(window, &mouse);
            RECT client{}; GetClientRect(window, &client);
            const float scale = std::min(float(client.right) / launcher_ui::design_width, float(client.bottom) / launcher_ui::design_height);
            if (mouse.y >= 0 && mouse.y < 67 * scale && mouse.x < 380 * scale)
                return HTCAPTION;
            return HTCLIENT;
        }
        case WM_NCLBUTTONDBLCLK:
            if (wparam == HTCAPTION) return 0;
            break;
        case WM_SIZE:
            minimized = wparam == SIZE_MINIMIZED;
            if (!minimized)
            {
                next_width = LOWORD(lparam); next_height = HIWORD(lparam);
                resize_pending = next_width > 0 && next_height > 0;
            }
            return 0;
        case WM_DPICHANGED:
        {
            RECT rect = *reinterpret_cast<const RECT*>(lparam);
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), &monitor))
            {
                const auto& work = monitor.rcWork;
                const float scale = std::min(float(rect.right - rect.left) / launcher_ui::design_width,
                    std::min(float(work.right - work.left) * .94f / launcher_ui::design_width,
                             float(work.bottom - work.top) * .94f / launcher_ui::design_height));
                const LONG width = LONG(launcher_ui::design_width * scale), height = LONG(launcher_ui::design_height * scale);
                rect.left = std::clamp(rect.left, work.left, work.right - width);
                rect.top = std::clamp(rect.top, work.top, work.bottom - height);
                rect.right = rect.left + width; rect.bottom = rect.top + height;
            }
            SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left,
                         rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wparam & 0xfff0) == SC_KEYMENU) return 0;
            break;
        case WM_CLOSE:
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    std::string error_message(DWORD code)
    {
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
            return "rave.exe não foi encontrado. Mantenha os dois executáveis juntos.";
        if (code == ERROR_ACCESS_DENIED || code == ERROR_ELEVATION_REQUIRED)
            return "O Windows negou a inicialização. Abra o launcher como administrador.";
        if (code == ERROR_BAD_EXE_FORMAT)
            return "O executável não é válido para esta versão do Windows.";
        return "Não foi possível iniciar o aplicativo. Código do Windows: " + std::to_string(code) + ".";
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\rave.launcher.desktop");
    const DWORD mutex_error = GetLastError();
    if (mutex && mutex_error == ERROR_ALREADY_EXISTS)
    {
        if (const HWND existing = FindWindowW(window_class, nullptr))
        {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        CloseHandle(mutex);
        return 0;
    }
    const std::wstring directory = launch_support::module_directory();
    if (directory.empty())
    {
        MessageBoxW(nullptr, L"Não foi possível localizar a pasta do launcher.", L"rave", MB_OK | MB_ICONERROR);
        if (mutex) CloseHandle(mutex);
        return 2;
    }
    const std::wstring executable = directory + L"rave.exe";
    std::vector<std::wstring> arguments;
    int argc = 0;
    if (auto** argv = CommandLineToArgvW(GetCommandLineW(), &argc))
    {
        for (int i = 1; i < argc; ++i) arguments.emplace_back(argv[i]);
        LocalFree(argv);
    }

    WNDCLASSEXW klass{sizeof(WNDCLASSEXW)};
    klass.style = CS_CLASSDC;
    klass.lpfnWndProc = window_proc;
    klass.hInstance = instance;
    klass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    klass.lpszClassName = window_class;
    if (!RegisterClassExW(&klass))
    {
        if (mutex) CloseHandle(mutex);
        return 3;
    }
    RECT work{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    float scale = float(GetDpiForSystem()) / 96.f;
    scale = std::min(scale, std::min(float(work.right - work.left) * .94f / launcher_ui::design_width,
                                    float(work.bottom - work.top) * .94f / launcher_ui::design_height));
    const int width = int(launcher_ui::design_width * scale), height = int(launcher_ui::design_height * scale);
    HWND window = CreateWindowExW(WS_EX_APPWINDOW, window_class, L"rave — launcher",
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
        work.left + (work.right - work.left - width) / 2,
        work.top + (work.bottom - work.top - height) / 2, width, height,
        nullptr, nullptr, instance, nullptr);
    int code = 0;
    bool platform_ready = false, renderer_ready = false;
    if (!window || !create_graphics(window))
    {
        MessageBoxW(nullptr, L"Não foi possível abrir a interface DirectX 11 do launcher.", L"rave", MB_OK | MB_ICONERROR);
        code = 4;
    }
    else
    {
        const BOOL dark = TRUE;
        const DWORD rounded = 2;
        DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
        DwmSetWindowAttribute(window, 33, &rounded, sizeof(rounded));
        MARGINS margins{1, 1, 1, 1}; DwmExtendFrameIntoClientArea(window, &margins);
        IMGUI_CHECKVERSION(); ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        ImFontConfig font{}; font.FontDataOwnedByAtlas = false;
        io.Fonts->AddFontFromMemoryTTF(font_inter_medium, sizeof(font_inter_medium), 16.f, &font);
        launcher_ui::apply_style();
        platform_ready = ImGui_ImplWin32_Init(window);
        renderer_ready = platform_ready && ImGui_ImplDX11_Init(device, context);
        if (!renderer_ready)
        {
            MessageBoxW(window, L"Falha ao preparar a interface do launcher.", L"rave", MB_OK | MB_ICONERROR);
            code = 5;
        }
        else
        {
            licensing::unconfigured_provider pending_provider;

            licensing::http_config service_config;
            service_config.endpoint = licensing::production_config().endpoint;
            service_config.product = "rave";
            service_config.client_version = build_tag::line( );
            licensing::http_provider service_provider(service_config);

            // Provider selection.
            //
            // The service is the only provider. There is no environment override:
            // a build that could be opened by setting a variable would be a build
            // whose licence check is a formality, and the whole point of turning
            // development access off is that the check decides.
            //
            // The unconfigured provider is kept for the one case it describes: an
            // endpoint that was never filled in. That is a build-time mistake and
            // should read as "not configured" rather than as a network failure,
            // because the two need different fixes.
            licensing::provider* selected = &service_provider;

            if (license_endpoint[0] == '\0')
                selected = &pending_provider;

            licensing::access_model access(*selected, development_access);

            // Read once at startup. The value is stable for the life of the
            // process and re-reading it per attempt would only add a registry hit
            // to the frame that handles a click.
            access.set_hwid(hwid::machine_guid());

            launcher_ui::state model{access};
            auto remembered_key = saved_license::load();
            bool auto_validate = !remembered_key.empty();
            if (auto_validate)
                std::copy(remembered_key.begin(), remembered_key.end(), model.key.begin());
            if (!remembered_key.empty()) SecureZeroMemory(remembered_key.data(), remembered_key.size());
            remembered_key.clear();
            launch_support::child_process product;
            ShowWindow(window, show); UpdateWindow(window);
            bool done = false;
            while (!done)
            {
                MSG message{};
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                {
                    if (message.message == WM_QUIT) done = true;
                    TranslateMessage(&message); DispatchMessageW(&message);
                }
                if (done) break;
                if (product.poll())
                {
                    model.launch_message = product.exit_code() == 0 ? "Aplicativo encerrado. Você pode iniciar novamente." :
                        "O aplicativo encerrou com código " + std::to_string(product.exit_code()) + ".";
                }
                model.running = product.running();
                const DWORD attributes = GetFileAttributesW(executable.c_str());
                model.product_available = attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
                if (minimized)
                {
                    MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT);
                    continue;
                }
                if (resize_pending)
                {
                    context->OMSetRenderTargets(0, nullptr, nullptr);
                    if (render_target) { render_target->Release(); render_target = nullptr; }
                    if (FAILED(swap_chain->ResizeBuffers(0, next_width, next_height, DXGI_FORMAT_UNKNOWN, 0)) || !create_render_target())
                    { code = 6; break; }
                    resize_pending = false;
                }
                ImGui_ImplDX11_NewFrame(); ImGui_ImplWin32_NewFrame(); ImGui::NewFrame();
                auto intent = launcher_ui::render(model);
                if (auto_validate && intent == launcher_ui::action::none)
                {
                    auto_validate = false;
                    intent = launcher_ui::action::validate;
                }
                bool launch_requested = false;
                if (intent == launcher_ui::action::validate)
                {
                    model.launch_message.clear();
                    model.attempted = true;
                    launch_requested = access.validate(model.key.data());
                    if (access.current().state == licensing::status::invalid_key ||
                        access.current().state == licensing::status::expired)
                        saved_license::clear();
                }
                else if (intent == launcher_ui::action::launch)
                    launch_requested = access.can_launch();
                else if (intent == launcher_ui::action::minimize) ShowWindow(window, SW_MINIMIZE);
                else if (intent == launcher_ui::action::close) PostMessageW(window, WM_CLOSE, 0, 0);
                if (launch_requested && access.can_launch())
                {
                    if (!saved_license::save(model.key.data()))
                        model.launch_message = "Não foi possível salvar a licença no Windows. Valide novamente.";
                    else if (product.start(executable, directory, arguments))
                    {
                        SecureZeroMemory(model.key.data(), model.key.size());
                        // End the UI loop and release launcher resources. The
                        // child owns its lifetime; closing our handle does not stop it.
                        done = true;
                    }
                    else model.launch_message = error_message(product.last_error());
                }
                ImGui::Render();
                const float clear[]{.043f, .059f, .09f, 1.f};
                context->OMSetRenderTargets(1, &render_target, nullptr);
                context->ClearRenderTargetView(render_target, clear);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
                const HRESULT presented = swap_chain->Present(1, 0);
                if (presented == DXGI_ERROR_DEVICE_REMOVED || presented == DXGI_ERROR_DEVICE_RESET)
                { code = 7; break; }
            }
            SecureZeroMemory(model.key.data(), model.key.size());
        }
    }
    if (renderer_ready) ImGui_ImplDX11_Shutdown();
    if (platform_ready) ImGui_ImplWin32_Shutdown();
    if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
    release_graphics();
    if (window && IsWindow(window)) DestroyWindow(window);
    UnregisterClassW(window_class, instance);
    if (mutex) CloseHandle(mutex);
    return code;
}
