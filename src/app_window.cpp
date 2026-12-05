#include "app_window.h"
#include "html_reader.h"
#include "jxl_decoder.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <fstream>
#include <shlwapi.h>
#include <commdlg.h>
#include <propsys.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shobjidl.h>
#include <timeapi.h>

namespace WinPreview {

enum ButtonId {
    BTN_NONE = 0,
    BTN_SIDEBAR = 1,
    BTN_PREV_PAGE = 2,
    BTN_NEXT_PAGE = 3,
    BTN_ZOOM_OUT = 4,
    BTN_ZOOM_IN = 5,
    BTN_ZOOM_FIT = 6,
    BTN_ZOOM_RESET = 7,
    BTN_ROTATE_L = 8,
    BTN_ROTATE_R = 9,
    BTN_PLAY_PAUSE = 10,
    BTN_MUTE = 11,
    BTN_FULLSCREEN = 12,
    BTN_LOOP = 13,
    BTN_TOOLBAR_FS = 14,
    BTN_SKIP_BACK = 15,
    BTN_SKIP_FORWARD = 16,
    BTN_TOOLBAR_MUTE = 17,
    BTN_HUD_LOOP = 18,
    BTN_SEARCH = 19,
    BTN_CROP = 21,
    BTN_INFO = 22,
    BTN_SIDEBAR_TAB_THUMBS = 23,
    BTN_SIDEBAR_TAB_OUTLINE = 24,
    BTN_SEARCH_PREV = 25,
    BTN_SEARCH_NEXT = 26,
    BTN_SEARCH_CLOSE = 27,
    BTN_COPY_TEXT = 28,
    BTN_WRAP_TEXT = 29,
    BTN_TABLE_VIEW = 30,
    BTN_SAVE_FILE = 31,
    BTN_UNDO = 32,
    BTN_REDO = 33,
    BTN_CUT = 34,
    BTN_PASTE = 35,
    BTN_SETTINGS = 36,
    BTN_SETTINGS_CLOSE = 37,
    BTN_SETTINGS_RECORD = 38,
    BTN_SETTINGS_RESET = 39,
    BTN_SETTINGS_DONE = 40,
    BTN_SETTINGS_PRESET_1 = 41,
    BTN_SETTINGS_PRESET_2 = 42,
    BTN_SETTINGS_PRESET_3 = 43,
    BTN_SETTINGS_PRESET_4 = 44,
    BTN_SETTINGS_PRESET_5 = 45,
    BTN_SETTINGS_AUTOSTART = 46,
    BTN_UNSUPPORTED_OPEN = 47,
    BTN_UNSUPPORTED_REVEAL = 48,
    BTN_UNSUPPORTED_COPY = 51,
    BTN_SYSTEM_PRIMARY = 49,
    BTN_SYSTEM_SECONDARY = 50,
    BTN_OPEN_WITH = 52,
    BTN_OVERFLOW_MENU = 53,
    BTN_INSPECTOR_CLOSE = 54,
    BTN_INSPECTOR_COPY = 55,
    BTN_LOG_LUT = 56,
    BTN_HUD_MORE = 57,
    BTN_SETTINGS_TOGGLE_AUTO_DOWNLOAD = 87,
    BTN_SETTINGS_TOGGLE_INSTALL_ON_CLOSE = 88,
    BTN_UPDATE_PRIMARY = 90,
    BTN_UPDATE_SECONDARY = 91,
    BTN_UPDATE_TERTIARY = 92,
    BTN_UPDATE_CLOSE = 93,
    BTN_SETTINGS_TAB_0 = 70,
    BTN_SETTINGS_TAB_1 = 71,
    BTN_SETTINGS_TAB_2 = 72,
    BTN_SETTINGS_TAB_3 = 73,
    BTN_SETTINGS_TOGGLE_FOCUS_LOSS = 74,
    BTN_SETTINGS_TOGGLE_KEEP_MEMORY = 75,
    BTN_SETTINGS_TOGGLE_UPDATE_CHECK = 76,
    BTN_SETTINGS_TOGGLE_ARROW_NAV = 77,
    BTN_SETTINGS_TOGGLE_LOOP_FOLDER = 78,
    BTN_SETTINGS_TOGGLE_AUTOPLAY = 79,
    BTN_SETTINGS_TOGGLE_LOOP_MEDIA = 80,
    BTN_SETTINGS_TOGGLE_LOG_DETECT = 81,
    BTN_SETTINGS_TOGGLE_FORMAT_BADGE = 82,
    BTN_SETTINGS_TOGGLE_REMEMBER_SIZE = 83,
    BTN_SETTINGS_TOGGLE_CLEAN_SHOWCASE = 84,
    BTN_SETTINGS_ABOUT_UPDATE_NOW = 85,
    BTN_SETTINGS_ABOUT_GITHUB = 86,

    // 3D model controls (overflow menu + keyboard shortcuts)
    BTN_MODEL_RESET = 90,
    BTN_MODEL_WIREFRAME = 91,
    BTN_MODEL_SMOOTH = 92,
    BTN_MODEL_GRID = 93,
    BTN_MODEL_STUDIO = 94,
    BTN_MODEL_AUTOROTATE = 95
};

static void CopyTextToClipboard(HWND hwnd, const std::wstring& text) {
    if (text.empty()) return;
    if (OpenClipboard(hwnd)) {
        EmptyClipboard();
        size_t bytes = (text.length() + 1) * sizeof(WCHAR);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            memcpy(GlobalLock(hMem), text.c_str(), bytes);
            GlobalUnlock(hMem);
            SetClipboardData(CF_UNICODETEXT, hMem);
        }
        CloseClipboard();
    }
}

LRESULT CALLBACK AppWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* app = nullptr;
    if (msg == WM_NCCREATE) {
        CREATESTRUCT* cs = (CREATESTRUCT*)lParam;
        app = (AppWindow*)cs->lpCreateParams;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)app);
        app->m_hwnd = hwnd;
        app->m_a11y.Attach(hwnd);
    } else {
        app = (AppWindow*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    }

    if (app) {
        return app->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

AppWindow::AppWindow() {
    m_pdfRasterCtx = std::make_shared<PdfRasterContext>();
    m_pdfRasterCtx->engine = &m_pdf;
}

static UINT g_wmTaskbarCreated = 0;
static HMODULE g_hWtsApi32 = NULL;

AppWindow::~AppWindow() {
    m_a11y.Detach();
    // Stop and serialize with any in-flight PDF raster before members are freed.
    if (m_pdfRasterCtx) {
        std::lock_guard<std::mutex> lock(m_pdfRasterCtx->mutex);
        m_pdfRasterCtx->alive = false;
        m_pdfRasterCtx->hwnd = nullptr;
        m_pdfRasterCtx->engine = nullptr;
    }
    if (g_hWtsApi32 && m_hwnd) {
        typedef BOOL (WINAPI *PFN_WTSUnRegisterSessionNotification)(HWND);
        auto fnWtsUnreg = (PFN_WTSUnRegisterSessionNotification)GetProcAddress(g_hWtsApi32, "WTSUnRegisterSessionNotification");
        if (fnWtsUnreg) fnWtsUnreg(m_hwnd);
    }
    RemoveTrayIcon();
    ExplorerHook::UninstallHook();
    SetCursorVisibility(true);
    DestroyHudWindow();
    ReleaseImageBitmap();
    SafeRelease(m_pdfPageBitmap);
    SafeRelease(m_audioAlbumArt);
    SafeRelease(m_audioAlbumBrush);
    SafeRelease(m_officeBitmap);
    m_svg.Close();
    m_font.Close();
    CloseModel();
    m_rtf.Close();
    m_html.Close();
    m_htmlBounds = {};
    DestroyTooltipOverlay();
    if (m_videoInputHwnd) { DestroyWindow(m_videoInputHwnd); m_videoInputHwnd = nullptr; }
    m_keyboardFocusId = 0;
    m_folder.Close();
    m_md.Close();
    m_office.Close();
    m_comic.Close();
    m_text.Close();
    m_system.Close();
    SafeRelease(m_unsupportedIconBitmap);
    SafeRelease(m_appLogoBitmap);
    SafeRelease(m_dockLayer);
    SafeRelease(m_inspectorLayer);
    SafeRelease(m_searchLayer);
    SafeRelease(m_overflowMenuLayer);
    SafeRelease(m_settingsLayer);
    if (m_hIconBig) { DestroyIcon(m_hIconBig); m_hIconBig = NULL; }
    if (m_hIconSmall) { DestroyIcon(m_hIconSmall); m_hIconSmall = NULL; }
}

void LogTime(const char* label);

bool AppWindow::Create(HINSTANCE hInstance, int nCmdShow, bool showTrayNotification) {
    LogTime("AppWindow::Create entered");
    m_hInstance = hInstance;

    // Register Window Class with Official App Icon
    m_hIconBig = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    m_hIconSmall = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);

    WNDCLASSEXW wc{};

    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL; // D2D paints everything
    wc.lpszClassName = L"WinPreviewMainWindow";
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.hIcon = m_hIconBig;
    wc.hIconSm = m_hIconSmall;
    RegisterClassExW(&wc);
    LogTime("RegisterClassExW done");

    // Initial welcome window size (compact, minimal, centered)
    int width = 960;
    int height = 640;
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int x = (screenW - width) / 2;
    int y = (screenH - height) / 2;

    m_hwnd = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        L"WinPreviewMainWindow",
        L"WinPreview",
        WS_OVERLAPPEDWINDOW,
        x, y, width, height,
        NULL, NULL, hInstance, this
    );

    if (!m_hwnd) {
        LogTime("CreateWindowExW FAILED");
        return false;
    }
    LogTime("CreateWindowExW done");

    // Explicitly set window icons (ensures taskbar, titlebar, Alt+Tab show high-res logo)
    if (m_hIconBig) SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, (LPARAM)m_hIconBig);
    if (m_hIconSmall) SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)m_hIconSmall);

    // Set explicit AppUserModelID on the window so Windows 11 taskbar links and groups it properly
    HMODULE hShell32 = GetModuleHandleW(L"shell32.dll");
    if (hShell32) {
        typedef HRESULT (WINAPI *PFN_SHGetPropertyStoreForWindow)(HWND, REFIID, void**);
        auto pfn = (PFN_SHGetPropertyStoreForWindow)GetProcAddress(hShell32, "SHGetPropertyStoreForWindow");
        if (pfn) {
            IPropertyStore* pps = nullptr;
            if (SUCCEEDED(pfn(m_hwnd, IID_PPV_ARGS(&pps))) && pps) {
                static const PROPERTYKEY kPKEY_AppUserModel_ID = {
                    { 0x9f4c2855, 0x9f79, 0x4b39, { 0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3 } },
                    5
                };
                PROPVARIANT pv;
                PropVariantInit(&pv);
                pv.vt = VT_LPWSTR;
                pv.pwszVal = (PWSTR)L"WinPreview.App";
                pps->SetValue(kPKEY_AppUserModel_ID, pv);
                pps->Commit();
                pps->Release();
            }
        }
    }

    // Enable Windows 11 / 10 Dark Mode & Seamless Deep Zinc Caption
    BOOL dark = TRUE;
    DwmSetWindowAttribute(m_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));

    // Enable Windows Dark Mode theme for popups and context menus
    HMODULE hUxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (hUxtheme) {
        typedef enum PreferredAppMode { Default, AllowDark, ForceDark, ForceLight, Max } PreferredAppMode;
        typedef PreferredAppMode (WINAPI *pfnSetPreferredAppMode)(PreferredAppMode);
        auto fnSetPreferredAppMode = (pfnSetPreferredAppMode)GetProcAddress(hUxtheme, MAKEINTRESOURCEA(135));
        if (fnSetPreferredAppMode) {
            fnSetPreferredAppMode(ForceDark);
        }
        FreeLibrary(hUxtheme);
    }

    COLORREF captionColor = RGB(16, 16, 18); // #101012 seamless deep zinc
    DwmSetWindowAttribute(m_hwnd, 35 /* DWMWA_CAPTION_COLOR */, &captionColor, sizeof(captionColor));

    COLORREF captionTextColor = RGB(246, 246, 248);
    DwmSetWindowAttribute(m_hwnd, 36 /* DWMWA_TEXT_COLOR */, &captionTextColor, sizeof(captionTextColor));

    DWORD cornerPref = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(m_hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));

    DWORD backdropType = 2; /* DWMSBT_MAINWINDOW (Mica) */
    DwmSetWindowAttribute(m_hwnd, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdropType, sizeof(backdropType));

    // Count this start. A build that never reaches a healthy state three times in
    // a row is treated as a bad update and offered the previous version. Portable
    // copies only read the counter (their recovery path is the portable download).
    {
        HKEY hBoot = NULL;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\WinPreview\\Settings", 0, NULL, 0,
                            KEY_READ | KEY_WRITE, NULL, &hBoot, NULL) == ERROR_SUCCESS) {
            DWORD attempts = 0, size = sizeof(attempts), type = 0;
            RegQueryValueExW(hBoot, L"BootAttempts", NULL, &type, (LPBYTE)&attempts, &size);
            m_bootAttempts = (int)attempts + (WinPreview::IsPortableInstall() ? 0 : 1);
            DWORD value = (DWORD)m_bootAttempts;
            RegSetValueExW(hBoot, L"BootAttempts", 0, REG_DWORD, (const BYTE*)&value, sizeof(value));
            RegCloseKey(hBoot);
        }
    }

    // Detect system / monitor DPI scale
    typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        GetDpiForWindowFn fnGetDpi = (GetDpiForWindowFn)GetProcAddress(hUser32, "GetDpiForWindow");
        if (fnGetDpi) {
            UINT dpi = fnGetDpi(m_hwnd);
            if (dpi > 0) {
                m_dpiScale = (float)dpi / 96.0f;
                m_d2d.UpdateDpi(dpi);
            }
        }
    }

    timeBeginPeriod(1);

    // Initialize D2D Engine factory
    if (!m_d2d.Initialize()) {
        LogTime("m_d2d.Initialize FAILED");
        return false;
    }
    LogTime("m_d2d.Initialize done");
    // Defer hardware device resources & animation timer until the window is actually shown (zero GPU & 0% CPU in background)
    if (nCmdShow != SW_HIDE) {
        m_d2d.CreateDeviceResources(m_hwnd);
        SetTimer(m_hwnd, 1, 16, NULL);
        m_animTimerRunning = true;
    }

    // Restore per-user UI preferences before the first paint
    LoadPersistedUiState();

    // Show Window if requested (otherwise start resident in tray)
    ShowWindow(m_hwnd, nCmdShow);
    if (nCmdShow != SW_HIDE) {
        UpdateWindow(m_hwnd);
    }
    LogTime("ShowWindow done");

    // Register TaskbarCreated message to restore tray icon if Explorer restarts
    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    // Register for Windows session change notifications (unlock, logon, wake)
    if (!g_hWtsApi32) g_hWtsApi32 = LoadLibraryW(L"wtsapi32.dll");
    if (g_hWtsApi32) {
        typedef BOOL (WINAPI *PFN_WTSRegisterSessionNotification)(HWND, DWORD);
        auto fnWts = (PFN_WTSRegisterSessionNotification)GetProcAddress(g_hWtsApi32, "WTSRegisterSessionNotification");
        if (fnWts) fnWts(m_hwnd, 0 /* NOTIFY_FOR_THIS_SESSION */);
    }

    // Install Global Spacebar Explorer QuickLook Hook on isolated dedicated thread
    ExplorerHook::InstallHook(m_hwnd);
    LogTime("ExplorerHook::InstallHook done");

    // Initialize System Tray Icon
    InitTrayIcon(showTrayNotification);
    LogTime("InitTrayIcon done");

    // Update popup window is created lazily on first ShowUpdatePopup() — saves an
    // HWND + D2D render target + brush set at every startup for an update that may never come.
    LogTime("Update popup deferred (lazy)");

    // Initial auto-check on startup (non-blocking background worker thread) —
    // gated by the same persisted 2h throttle as every later check.
    SetTimer(m_hwnd, TIMER_PERIODIC_UPDATE, UPDATE_CHECK_INTERVAL_MS, NULL);

    // Housekeeping: remove stale helper copies / installers, and learn whether
    // this copy was installed or merely unpacked.
    WinPreview::CleanupUpdateTempFiles();
    m_isPortable = WinPreview::IsPortableInstall() && !m_forceInstalled;

    WinPreview::LogUpdateDiagnostic(L"boot: attempts=" + std::to_wstring(m_bootAttempts) +
                                    L" portable=" + (m_isPortable ? L"1" : L"0"));
    if (!m_isPortable && m_bootAttempts > 0) {
        // One-shot: five seconds of a running window that still responds is
        // "healthy". A dedicated timer keeps this independent of the parked
        // animation pump, which can idle for minutes on a static document.
        SetTimer(m_hwnd, TIMER_BOOT_HEALTHY, 5000, NULL);
    }
    if (!m_isPortable && m_bootAttempts > 2) {
        std::wstring backupDir, backupVersion;
        if (WinPreview::GetUpdateBackup(backupDir, backupVersion)) {
            WinPreview::LogUpdateDiagnostic(L"boot: recovery prompt shown (backup " + backupVersion + L")");
            std::wstring text = L"WinPreview didn't start correctly after the last update.";
            text += backupVersion.empty()
                ? L"\n\nRestore the previous build?"
                : L"\n\nRestore version " + backupVersion + L" (the previous build)?";
            int answer = MessageBoxW(NULL, text.c_str(), L"WinPreview",
                                     MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND);
            if (answer == IDYES) {
                // Never offer the build that failed to start again; a newer
                // release re-arms the update automatically.
                {
                    HKEY hSkip = NULL;
                    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\WinPreview\\Settings", 0, NULL, 0,
                                        KEY_WRITE, NULL, &hSkip, NULL) == ERROR_SUCCESS) {
                        const std::wstring skip = WINPREVIEW_VERSION_WSTR;
                        RegSetValueExW(hSkip, REG_VAL_DISMISSED_UPDATE, 0, REG_SZ, (const BYTE*)skip.c_str(),
                                       (DWORD)((skip.size() + 1) * sizeof(wchar_t)));
                        RegCloseKey(hSkip);
                    }
                }
                WinPreview::LogUpdateDiagnostic(L"boot: restoring previous build, skipping " WINPREVIEW_VERSION_WSTR);

                WCHAR selfExe[MAX_PATH] = {};
                GetModuleFileNameW(NULL, selfExe, MAX_PATH);
                if (WinPreview::SpawnRestoreHelper(selfExe, backupDir, GetCurrentProcessId(), L"visible")) {
                    ExitProcess(0);
                }
            }
            // Declined, or the helper could not start: let this build run and
            // clear the counter so the prompt does not repeat forever.
            HKEY hReset = NULL;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\WinPreview\\Settings", 0, KEY_WRITE, &hReset) == ERROR_SUCCESS) {
                DWORD zero = 0;
                RegSetValueExW(hReset, L"BootAttempts", 0, REG_DWORD, (const BYTE*)&zero, sizeof(zero));
                RegCloseKey(hReset);
            }
            m_bootAttempts = 0;
        }
    }

    if (ShouldAutoCheckForUpdates()) {
        // Synchronous throttle write inside CheckForUpdates prevents a second
        // request from WM_SHOWWINDOW; the network work is queued on the updater's
        // own worker, so there is no detached thread touching `this`.
        CheckForUpdates(false);
    }
    LogTime("AutoCheck queued");

    return true;
}

void AppWindow::RunMessageLoop() {
    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
}

void AppWindow::UpdateImageBadge() {
    std::wstring ext = m_currentFilePath.substr(m_currentFilePath.find_last_of(L'.') + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), ::towupper);
    WCHAR badge[96];
    if (m_imagePageCount > 1) {
        swprintf_s(badge, L"%s • PAGE %u / %u • %u × %u", ext.c_str(),
                   m_imagePage + 1, m_imagePageCount, m_imageWidth, m_imageHeight);
    } else {
        swprintf_s(badge, L"%s • %u × %u", ext.c_str(), m_imageWidth, m_imageHeight);
    }
    m_formatBadgeText = badge;
}

bool AppWindow::LoadImagePage(UINT index) {
    if (index >= m_imagePageCount) return false;
    D2D1_RECT_F bounds = {};
    ID2D1Bitmap* bitmap = nullptr;
    UINT width = 0, height = 0;
    if (!WicDecoder::LoadImageFromFile(m_d2d.GetWICFactory(), m_d2d.GetRenderTarget(),
                                       m_currentFilePath, &bitmap, &width, &height, &bounds, index)) {
        return false;
    }
    ReleaseImageBitmap();
    m_imageBitmap = bitmap;
    m_imageWidth = width;
    m_imageHeight = height;
    m_contentBounds = bounds;
    float cw = bounds.right - bounds.left;
    float ch = bounds.bottom - bounds.top;
    m_hasDetectedContentBounds = (cw < (float)m_imageWidth - 14.0f) || (ch < (float)m_imageHeight - 14.0f);
    m_imagePage = index;
    UpdateImageBadge();
    return true;
}

void AppWindow::ReleaseImageBitmap() {
    if (!m_animFrames.empty()) {
        m_imageBitmap = nullptr;  // aliases m_animFrames[0]
        for (ID2D1Bitmap* frame : m_animFrames) {
            if (frame) frame->Release();
        }
        m_animFrames.clear();
        m_animDelays.clear();
        m_animFrame = 0;
        m_animElapsed = 0.0f;
        return;
    }
    SafeRelease(m_imageBitmap);
}

bool AppWindow::LoadAnimation(const std::wstring& filePath) {
    UINT frames = WicDecoder::GetFrameCount(filePath);
    if (frames < 2 || frames > 240) return false;

    std::vector<ID2D1Bitmap*> bitmaps;
    std::vector<float> delays;
    UINT64 totalPixels = 0;
    const UINT64 kMaxTotalPixels = 48ull * 1024ull * 1024ull;

    for (UINT i = 0; i < frames; ++i) {
        D2D1_RECT_F bounds = {};
        ID2D1Bitmap* bitmap = nullptr;
        UINT width = 0, height = 0;
        if (!WicDecoder::LoadImageFromFile(m_d2d.GetWICFactory(), m_d2d.GetRenderTarget(),
                                           filePath, &bitmap, &width, &height, &bounds, i) || !bitmap) {
            for (ID2D1Bitmap* loaded : bitmaps) loaded->Release();
            return false;
        }
        totalPixels += (UINT64)width * (UINT64)height;
        if (totalPixels > kMaxTotalPixels) {
            bitmap->Release();
            for (ID2D1Bitmap* loaded : bitmaps) loaded->Release();
            return false;
        }
        bitmaps.push_back(bitmap);

        UINT delayMs = WicDecoder::GetFrameDelayMs(filePath, i);
        float seconds = (delayMs == 0) ? 0.1f : (float)delayMs / 1000.0f;
        if (seconds < 0.02f) seconds = 0.02f;
        delays.push_back(seconds);
    }

    ReleaseImageBitmap();  // drops the still frame
    m_animFrames = std::move(bitmaps);
    m_animDelays = std::move(delays);
    m_animFrame = 0;
    m_animElapsed = 0.0f;
    m_imageBitmap = m_animFrames[0];
    m_imageWidth = (UINT)m_imageBitmap->GetSize().width;
    m_imageHeight = (UINT)m_imageBitmap->GetSize().height;
    EnsureAnimTimer();
    return true;
}

bool AppWindow::OpenFile(const std::wstring& filePath) {
    if (filePath.empty()) return false;

    static bool s_inOpenFile = false;
    if (s_inOpenFile) return false;
    struct OpenFileGuard {
        bool& flag;
        OpenFileGuard(bool& f) : flag(f) { flag = true; }
        ~OpenFileGuard() { flag = false; }
    } guard(s_inOpenFile);

    if (!m_d2d.GetRenderTarget()) {
        m_d2d.CreateDeviceResources(m_hwnd);
    }

    // Persist unsaved editor changes before the current document is torn down.
    if ((m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) && m_text.IsModified()) {
        m_text.SaveFile();
    }

    // Close previous
    ++m_pdfRasterGen; // a queued raster from the old PDF must never land on the new one
    if (m_pdfRasterCtx) m_pdfRasterCtx->requestedGen.store(m_pdfRasterGen, std::memory_order_release);
    m_media.CloseMedia();
    m_pdf.CloseDocument();
    ReleaseImageBitmap();
    SafeRelease(m_pdfPageBitmap);
    SafeRelease(m_audioAlbumArt);
    SafeRelease(m_audioAlbumBrush);
    SafeRelease(m_officeBitmap);
    m_svg.Close();
    m_font.Close();
    m_rtf.Close();
    m_html.Close();
    m_htmlBounds = {};
    DestroyTooltipOverlay();
    if (m_videoInputHwnd) { DestroyWindow(m_videoInputHwnd); m_videoInputHwnd = nullptr; }
    m_keyboardFocusId = 0;
    m_folder.Close();
    m_md.Close();
    m_office.Close();
    m_comic.Close();
    m_text.Close();
    m_system.Close();
    ClearThumbnails();
    SafeRelease(m_unsupportedIconBitmap);
    m_unsupportedTypeName.clear();
    m_unsupportedSizeStr.clear();
    m_unsupportedDateStr.clear();
    m_unsupportedOpenBtnRect = {};
    m_unsupportedRevealBtnRect = {};
    m_unsupportedCopyBtnRect = {};
    m_unsupportedHexDump.clear();
    m_docType = DocumentType::None;
    ExplorerHook::SetSuppressSpaceClose(false);
    m_isAudioOnly = false;
    m_hasAdaptedVideoWindow = false;
    m_videoWidth = 0;
    m_videoHeight = 0;
    m_hudOpacity = 0.0f;
    m_hudTargetOpacity = 0.0f;
    if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
    m_audioArtist.clear();
    m_audioAlbum.clear();
    m_audioDiscAngle = 0.0f;
    m_audioVinylSlide = 0.0f;
    m_audioAnimTime = 0.0f;
    m_audioHoverFrac = -1.0f;
    for (int i = 0; i < 64; ++i) {
        m_audioVisualizerBars[i] = 0.0f;
        m_audioVisualizerBottom[i] = 0.0f;
    }
    m_audioWaveformRect = {};
    m_isWaveformSeeking = false;
    if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);

    // Reset feature states
    m_sidebarAutoCollapsed = false; // a transient narrow-window collapse is not a user preference
    m_showSettings = false;
    m_settingsAnim = 0.0f;
    m_settingsModalRect = {};
    m_showSearch = false;
    m_searchAnim = 0.0f;
    m_showOverflowMenu = false;
    m_overflowMenuAnim = 0.0f;
    m_overflowScrollY = 0.0f;
    m_targetOverflowScrollY = 0.0f;
    m_searchQuery.clear();
    m_searchMatches.clear();
    m_currentMatchIndex = -1;
    m_isCropActive = false;
    m_cropDragHandle = 0;
    m_selStartIndex = -1;
    m_selEndIndex = -1;
    m_isSelectingText = false;
    m_showInspector = false;
    m_inspectorAnim = 0.0f;
    m_sidebarTab = 0;
    m_sidebarScrollY = 0.0f;
    m_targetSidebarScrollY = 0.0f;
    m_outlineScrollY = 0.0f;
    m_targetOutlineScrollY = 0.0f;
    m_dragVelX = 0.0f;
    m_dragVelY = 0.0f;
    m_isMomentumActive = false;
    m_rotation = 0;
    m_flipH = false;
    m_flipV = false;
    m_imageMeta = {};

    m_currentFilePath = filePath;
    size_t lastSlash = filePath.find_last_of(L"\\/");
    m_fileName = (lastSlash != std::wstring::npos) ? filePath.substr(lastSlash + 1) : filePath;

    // Detect file type by extension
    std::wstring ext;
    size_t dot = filePath.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        ext = filePath.substr(dot);
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
    }

    // Query Default App friendly name for "Open with <App>" quick action
    m_openWithAppName.clear();
    if (!ext.empty()) {
        WCHAR szFriendlyName[256] = {0};
        DWORD cchName = 256;
        HRESULT hr = AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_FRIENDLYAPPNAME, ext.c_str(), L"open", szFriendlyName, &cchName);
        if (SUCCEEDED(hr) && cchName > 0 && szFriendlyName[0] != L'\0') {
            std::wstring name = szFriendlyName;
            size_t exePos = name.rfind(L".exe");
            if (exePos != std::wstring::npos) {
                name = name.substr(0, exePos);
            }
            if (_wcsicmp(name.c_str(), L"WinPreview") != 0 && !name.empty()) {
                m_openWithAppName = name;
            }
        }
    }
    if (m_openWithAppName.empty()) {
        m_openWithAppName = L"default app";
    }

    bool success = false;

    // Helper lambdas for extension matching
    auto isTextExt = [](const std::wstring& e) {
        return (e == L".txt" || e == L".log" || e == L".rtf" ||
                e == L".ini" || e == L".cfg" || e == L".conf" || e == L".config" || e == L".env" || e == L".toml" ||
                e == L".json" || e == L".jsonc" || e == L".json5" || e == L".jsonl" || e == L".ndjson" || e == L".xml" || e == L".xaml" ||
                e == L".html" || e == L".htm" || e == L".xhtml" || e == L".css" || e == L".scss" || e == L".sass" || e == L".less" ||
                e == L".yaml" || e == L".yml" || e == L".properties" || e == L".gradle" || e == L".cmake" ||
                e == L".reg" || e == L".inf" || e == L".vbs" || e == L".wsf" || e == L".vba" || e == L".bas" ||
                e == L".js" || e == L".mjs" || e == L".cjs" || e == L".jsx" || e == L".ts" || e == L".mts" || e == L".tsx" ||
                e == L".py" || e == L".pyw" || e == L".cpp" || e == L".cxx" || e == L".cc" || e == L".c" || e == L".h" || e == L".hpp" || e == L".hxx" ||
                e == L".cs" || e == L".rs" || e == L".go" || e == L".java" || e == L".kt" || e == L".kts" ||
                e == L".swift" || e == L".dart" || e == L".zig" || e == L".lua" || e == L".r" || e == L".proto" ||
                e == L".scala" || e == L".sc" || e == L".clj" || e == L".cljs" || e == L".edn" ||
                e == L".ex" || e == L".exs" || e == L".erl" || e == L".hrl" || e == L".fs" || e == L".fsi" || e == L".fsx" ||
                e == L".hs" || e == L".lhs" || e == L".jl" || e == L".nim" || e == L".v" || e == L".sol" ||
                e == L".graphql" || e == L".gql" || e == L".svelte" || e == L".vue" || e == L".astro" ||
                e == L".php" || e == L".rb" || e == L".sh" || e == L".bash" || e == L".zsh" || e == L".fish" || e == L".bat" || e == L".cmd" ||
                e == L".ps1" || e == L".psm1" || e == L".psd1" || e == L".ps1xml" || e == L".sql" || e == L".diff" || e == L".patch" ||
                e == L".editorconfig" || e == L".gitconfig" || e == L".gitignore" || e == L".gitattributes" || e == L".gitmodules" ||
                e == L".dockerfile" || e == L".lock" || e == L".sum" || e == L".nfo" || e == L".mb" ||
                e == L".tf" || e == L".tfvars" || e == L".prisma" || e == L".tex" || e == L".latex" || e == L".bib" ||
                e == L".rst" || e == L".adoc" || e == L".asciidoc" ||
                e == L".srt" || e == L".vtt" || e == L".sub" || e == L".ass" || e == L".ssa" ||
                e == L".cue" || e == L".m3u" || e == L".m3u8" || e == L".pls" ||
                e == L".webmanifest" || e == L".manifest" || e == L".plist" ||
                e == L".csproj" || e == L".vcxproj" || e == L".fsproj" || e == L".vbproj" || e == L".props" || e == L".targets" || e == L".nuspec");
    };

    auto isKnownTextFilename = [](const std::wstring& fn) {
        std::wstring lower = fn;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
        return (lower == L"makefile" || lower == L"dockerfile" || lower == L"gemfile" || lower == L"rakefile" ||
                lower == L"procfile" || lower == L"vagrantfile" || lower == L"jenkinsfile" || lower == L"brewfile" ||
                lower == L"cmakelists.txt" || lower == L"license" || lower == L"licence" || lower == L"copying" ||
                lower == L"authors" || lower == L"changelog" || lower == L"changes" || lower == L"readme" ||
                lower == L"todo" || lower == L"version" || lower == L".gitignore" || lower == L".gitattributes" ||
                lower == L".gitmodules" || lower == L".gitconfig" || lower == L".editorconfig" || lower == L".npmrc" ||
                lower == L".yarnrc" || lower == L".bowerrc" || lower == L".babelrc" || lower == L".eslintrc" ||
                lower == L".prettierrc" || lower == L".env" || lower.rfind(L".env.", 0) == 0);
    };

    auto isSpreadsheetExt = [](const std::wstring& e) {
        return (e == L".csv" || e == L".tsv" || e == L".tab" || e == L".psv");
    };

    auto isArchiveExt = [](const std::wstring& e) {
        return (e == L".zip" || e == L".jar" || e == L".apk" || e == L".nupkg" ||
                e == L".war" || e == L".aar" || e == L".whl" || e == L".msix" || e == L".appx" ||
                e == L".vsix" || e == L".cbz" || e == L".xpi" || e == L".crx" || e == L".egg" ||
                e == L".7z" || e == L".rar" || e == L".tar" || e == L".gz" || e == L".tgz" ||
                e == L".bz2" || e == L".tbz2" || e == L".xz" || e == L".txz" || e == L".z" ||
                e == L".lzma" || e == L".zst" || e == L".iso" || e == L".img" || e == L".cab" ||
                e == L".lzh" || e == L".lha" || e == L".cbr");
    };

    auto isBinaryExt = [](const std::wstring& e) {
        return (e == L".exe" || e == L".dll" || e == L".sys" || e == L".ocx" ||
                e == L".cpl" || e == L".scr" || e == L".msi");
    };

    auto isShortcutExt = [](const std::wstring& e) {
        return (e == L".lnk" || e == L".url");
    };

    auto isCertificateExt = [](const std::wstring& e) {
        return (e == L".cer" || e == L".crt" || e == L".der" || e == L".pem" ||
                e == L".pfx" || e == L".p12" || e == L".p7b");
    };

    auto isOfficeExt = [](const std::wstring& e) {
        return (e == L".pptx" || e == L".ppt" || e == L".xlsx" || e == L".xls" ||
                e == L".docx" || e == L".doc" || e == L".key" || e == L".numbers" || e == L".pages" ||
                e == L".odp" || e == L".ods" || e == L".odt" || e == L".epub");
    };

    auto isImageExt = [](const std::wstring& e) {
        return (e == L".png" || e == L".jpg" || e == L".jpeg" || e == L".jpe" || e == L".jfif" ||
                e == L".bmp" || e == L".dib" || e == L".gif" || e == L".tiff" || e == L".tif" ||
                e == L".ico" || e == L".webp" || e == L".heic" || e == L".heif" || e == L".avif" ||
                e == L".raw" || e == L".cr2" || e == L".cr3" || e == L".nef" || e == L".arw" || e == L".dng" ||
                e == L".orf" || e == L".rw2" || e == L".pef" || e == L".raf" || e == L".srw" ||
                e == L".psd" || e == L".cur" || e == L".dds" || e == L".tga" || e == L".icns" ||
                e == L".jxl");
    };

    auto isMediaExt = [](const std::wstring& e) {
        return (e == L".mp4" || e == L".mkv" || e == L".avi" || e == L".mov" ||
                e == L".webm" || e == L".flv" || e == L".wmv" || e == L".m4v" || e == L".ts" ||
                e == L".3gp" || e == L".ogv" || e == L".vob" || e == L".m2ts" || e == L".mts" || e == L".f4v" ||
                e == L".mxf" || e == L".braw" || e == L".r3d" || e == L".crm" || e == L".cine" ||
                e == L".qt" || e == L".m2v" || e == L".mpg" || e == L".mpeg" ||
                e == L".mp3" || e == L".wav" || e == L".flac" || e == L".aac" || e == L".m4a" ||
                e == L".ogg" || e == L".wma" || e == L".opus" || e == L".weba" || e == L".aiff" ||
                e == L".aif" || e == L".ac3" || e == L".mka" || e == L".ape" || e == L".mid" || e == L".midi" || e == L".m4b");
    };

    auto isAudioExt = [](const std::wstring& e) {
        return (e == L".mp3" || e == L".wav" || e == L".flac" || e == L".aac" || e == L".m4a" ||
                e == L".ogg" || e == L".wma" || e == L".opus" || e == L".weba" || e == L".aiff" ||
                e == L".aif" || e == L".ac3" || e == L".mka" || e == L".ape" || e == L".mid" || e == L".midi" ||
                e == L".m4b");
    };

    // .ts / .mts are both MPEG transport streams and TypeScript sources. Sniff the
    // bytes: real transport streams carry 0x47 sync bytes and binary padding, while
    // TypeScript is plain text. Without this, every .ts file opened as a video.
    auto looksLikeTextFile = [](const std::wstring& path) -> bool {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) return false;
        BYTE buf[2048] = {};
        DWORD read = 0;
        bool ok = ReadFile(h, buf, sizeof(buf), &read, NULL) && read > 0;
        CloseHandle(h);
        if (!ok) return false;
        int control = 0;
        for (DWORD i = 0; i < read; ++i) {
            BYTE b = buf[i];
            if (b == 0) return false; // binary padding / UTF-16 nulls
            if (b < 0x09 || (b > 0x0D && b < 0x20)) ++control;
        }
        return (control * 50) < (int)read; // < 2% control characters
    };
    const bool ambiguousMediaText = (ext == L".ts" || ext == L".mts");
    const bool forceTextForAmbiguous = ambiguousMediaText && looksLikeTextFile(filePath);

    // Formats the app lists as recognised but cannot decode today. Saying which
    // kind of gap it is beats a blank canvas (or a VLC window with a black frame).
    auto DeclaredUnsupportedKind = [](const std::wstring& e, std::wstring& detail) -> UnsupportedKind {
        if (e == L".dds") {
            detail = L"DirectDraw Surface holds GPU texture data, which WinPreview doesn't decode yet.";
            return UnsupportedKind::NotSupportedYet;
        }
        if (e == L".icns") {
            detail = L"macOS icon containers aren't decoded yet; export a PNG to preview the artwork.";
            return UnsupportedKind::NotSupportedYet;
        }
        if (e == L".braw" || e == L".r3d" || e == L".crm" || e == L".cine") {
            detail = L"Camera RAW video needs the manufacturer's codec pack (Blackmagic, RED, Canon or ARRI).";
            return UnsupportedKind::NeedsCodec;
        }
        if (e == L".cr3" || e == L".raf" || e == L".srw") {
            detail = L"Camera RAW needs the Microsoft RAW Image Extension (or the maker's own codec) to decode.";
            return UnsupportedKind::NeedsCodec;
        }
        if (e == L".mid" || e == L".midi") {
            detail = L"MIDI stores notes, not audio. Playing it needs a MIDI synthesizer, which Windows no longer ships.";
            return UnsupportedKind::NeedsCodec;
        }
        return UnsupportedKind::None;
    };

    auto isMarkdownExt = [](const std::wstring& e) {
        return (e == L".md" || e == L".markdown" || e == L".mb" || e == L".mdown" || e == L".mkd" || e == L".mdx");
    };

    DWORD fileAttrs = GetFileAttributesW(filePath.c_str());

    // 0. Folders & Directories
    if (fileAttrs != INVALID_FILE_ATTRIBUTES && (fileAttrs & FILE_ATTRIBUTE_DIRECTORY)) {
        if (m_folder.LoadFromDirectory(filePath)) {
            m_docType = DocumentType::Folder;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_folder.GetFormatBadge();
            AdaptWindowToMedia(920, 680);
            success = true;
        }
    }
    // 0.5 Recognised formats with no decoder: explain the gap precisely.
    else if (UnsupportedKind unsupportedKind = DeclaredUnsupportedKind(ext, m_unsupportedDetail);
             unsupportedKind != UnsupportedKind::None) {
        m_unsupportedKind = unsupportedKind;
        m_docType = DocumentType::Unsupported;
        LoadUnsupportedFileInfo(filePath);
        m_showSidebar = false;
        if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
        m_formatBadgeText = m_unsupportedTypeName;
        AdaptWindowToMedia(940, 640);
        success = true;
    }
    // 1. PDF
    else if (ext == L".pdf") {
        if (!m_pdf.IsAvailable()) {
            m_pdf.Initialize();
        }
        if (m_pdf.OpenDocument(filePath)) {
            m_docType = DocumentType::Pdf;
            m_totalPages = m_pdf.GetPageCount();
            m_currentPage = 0;
            SetPage(0);
            LoadThumbnails();
            LoadOutline();

            WCHAR badge[64];
            swprintf_s(badge, L"PDF • %d PAGES", m_totalPages);
            m_formatBadgeText = badge;
            m_showSidebar = m_hasPdfSidebarPref ? m_pdfSidebarPref : (m_totalPages > 1);
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            success = true;
        }
    }
    // 2. Video / Audio
    else if (isMediaExt(ext) && !forceTextForAmbiguous) {
        m_isAudioOnly = isAudioExt(ext);
        if (!m_hudHwnd) {
            CreateHudWindow();
        }
        if (!m_media.IsAvailable()) {
            m_media.Initialize(m_hwnd);
        }
        if (m_media.OpenMedia(filePath)) {
            m_docType = DocumentType::Media;
            m_showSidebar = false;
            m_wasEnded = false;
            if (!m_autoPlayMedia) {
                m_media.Pause();
            }
            if (!m_autoDetectLog) {
                m_media.SetLogTransform(LogTransformProfile::None);
            }

            std::wstring upperExt = ext.substr(1);
            std::transform(upperExt.begin(), upperExt.end(), upperExt.begin(), ::towupper);
            m_formatBadgeText = upperExt + (m_isAudioOnly ? L" • AUDIO" : L" • VIDEO");

            if (m_isAudioOnly) {
                m_media.ShowVideoWindow(false);
                // Extract Album Art Thumbnail
                WicDecoder::LoadShellThumbnail(m_d2d.GetWICFactory(), m_d2d.GetRenderTarget(), filePath, 512, &m_audioAlbumArt);
                if (!m_audioAlbumArt && lastSlash != std::wstring::npos) {
                    std::wstring dir = filePath.substr(0, lastSlash + 1);
                    const wchar_t* covers[] = { L"cover.jpg", L"folder.jpg", L"album.jpg", L"Cover.jpg", L"Folder.jpg", L"cover.png", L"folder.png" };
                    for (const wchar_t* cov : covers) {
                        std::wstring covPath = dir + cov;
                        if (GetFileAttributesW(covPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                            WicDecoder::LoadImageFromFile(m_d2d.GetWICFactory(), m_d2d.GetRenderTarget(), covPath, &m_audioAlbumArt, nullptr, nullptr, nullptr);
                            if (m_audioAlbumArt) break;
                        }
                    }
                }

                // Extract Audio Metadata (Artist & Album)
                auto SafeGetPropertyStore = [](const std::wstring& path, IPropertyStore** ppStore) -> HRESULT {
                    if (!ppStore) return E_POINTER;
                    *ppStore = nullptr;
                    typedef HRESULT (WINAPI *PFN_SHGetPropertyStoreFromParsingName)(PCWSTR, IBindCtx*, DWORD, REFIID, void**);
                    static PFN_SHGetPropertyStoreFromParsingName s_fn = []() -> PFN_SHGetPropertyStoreFromParsingName {
                        HMODULE h = GetModuleHandleW(L"propsys.dll");
                        if (!h) h = LoadLibraryW(L"propsys.dll");
                        return h ? (PFN_SHGetPropertyStoreFromParsingName)GetProcAddress(h, "SHGetPropertyStoreFromParsingName") : nullptr;
                    }();
                    if (!s_fn) return E_FAIL;
                    return s_fn(path.c_str(), NULL, 0, IID_PPV_ARGS(ppStore));
                };

                IPropertyStore* pStore = nullptr;
                if (SUCCEEDED(SafeGetPropertyStore(filePath, &pStore)) && pStore) {
                    PROPVARIANT prop = {};
                    PropVariantInit(&prop);
                    static const PROPERTYKEY kPKey_Artist = { { 0x56a3372e, 0xce9c, 0x11d2, { 0x9f, 0x0e, 0x00, 0x60, 0x97, 0xc6, 0x86, 0xf6 } }, 2 };
                    static const PROPERTYKEY kPKey_Album = { { 0x56a3372e, 0xce9c, 0x11d2, { 0x9f, 0x0e, 0x00, 0x60, 0x97, 0xc6, 0x86, 0xf6 } }, 4 };
                    if (SUCCEEDED(pStore->GetValue(kPKey_Artist, &prop)) && prop.vt == VT_LPWSTR && prop.pwszVal) {
                        m_audioArtist = prop.pwszVal;
                    }
                    PropVariantClear(&prop);
                    if (SUCCEEDED(pStore->GetValue(kPKey_Album, &prop)) && prop.vt == VT_LPWSTR && prop.pwszVal) {
                        m_audioAlbum = prop.pwszVal;
                    }
                    PropVariantClear(&prop);
                    pStore->Release();
                }

                AdaptWindowToMedia(620, 560);
            } else {
                unsigned int vw = 0, vh = 0;
                if (m_media.GetVideoDimensions(&vw, &vh) && vw > 0 && vh > 0) {
                    m_videoWidth = (int)vw;
                    m_videoHeight = (int)vh;
                    m_hasAdaptedVideoWindow = true;
                    AdaptWindowToMedia(m_videoWidth, m_videoHeight);
                } else {
                    auto SafeGetPropertyStore = [](const std::wstring& path, IPropertyStore** ppStore) -> HRESULT {
                        if (!ppStore) return E_POINTER;
                        *ppStore = nullptr;
                        typedef HRESULT (WINAPI *PFN_SHGetPropertyStoreFromParsingName)(PCWSTR, IBindCtx*, DWORD, REFIID, void**);
                        static PFN_SHGetPropertyStoreFromParsingName s_fn = []() -> PFN_SHGetPropertyStoreFromParsingName {
                            HMODULE h = GetModuleHandleW(L"propsys.dll");
                            if (!h) h = LoadLibraryW(L"propsys.dll");
                            return h ? (PFN_SHGetPropertyStoreFromParsingName)GetProcAddress(h, "SHGetPropertyStoreFromParsingName") : nullptr;
                        }();
                        if (!s_fn) return E_FAIL;
                        return s_fn(path.c_str(), NULL, 0, IID_PPV_ARGS(ppStore));
                    };

                    IPropertyStore* pStore = nullptr;
                    if (SUCCEEDED(SafeGetPropertyStore(filePath, &pStore)) && pStore) {
                        PROPVARIANT propW = {}, propH = {};
                        PropVariantInit(&propW);
                        PropVariantInit(&propH);
                        static const PROPERTYKEY kPKey_FrameWidth = { { 0x64440490, 0x4C87, 0x11D1, { 0xA2, 0x6C, 0x00, 0xC0, 0x4F, 0x8E, 0xDB, 0x8A } }, 3 };
                        static const PROPERTYKEY kPKey_FrameHeight = { { 0x64440490, 0x4C87, 0x11D1, { 0xA2, 0x6C, 0x00, 0xC0, 0x4F, 0x8E, 0xDB, 0x8A } }, 4 };
                        pStore->GetValue(kPKey_FrameWidth, &propW);
                        pStore->GetValue(kPKey_FrameHeight, &propH);
                        if (propW.vt == VT_UI4 && propH.vt == VT_UI4 && propW.ulVal > 0 && propH.ulVal > 0) {
                            m_videoWidth = (int)propW.ulVal;
                            m_videoHeight = (int)propH.ulVal;
                            m_hasAdaptedVideoWindow = true;
                            AdaptWindowToMedia(m_videoWidth, m_videoHeight);
                        }
                        PropVariantClear(&propW);
                        PropVariantClear(&propH);
                        pStore->Release();
                    }
                }
            }

            m_lastTimerTick = GetTickCount64();
            GetCursorPos(&m_lastGlobalMousePos);
            WakeHudAndCursor();
            if (m_isAudioOnly) {
                m_hudOpacity = 255.0f;
                m_hudTargetOpacity = 255.0f;
                if (m_hudHwnd && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
                    SetLayeredWindowAttributes(m_hudHwnd, 0, 255, LWA_ALPHA);
                    ShowWindow(m_hudHwnd, SW_SHOWNOACTIVATE);
                    InvalidateRect(m_hudHwnd, NULL, FALSE);
                }
            }
            UpdateHudPosition();
            success = true;
        }
    }
    // 3. Tabular Spreadsheets (CSV, TSV)
    else if (isSpreadsheetExt(ext)) {
        if (m_text.LoadFile(filePath, m_d2d.GetDWriteFactory())) {
            m_docType = DocumentType::Spreadsheet;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);

            WCHAR badge[128];
            swprintf_s(badge, L"%s • %d COLS • %d ROWS",
                m_text.GetLanguageName().c_str(), m_text.GetColumnCount(), m_text.GetRowCount());
            m_formatBadgeText = badge;

            AdaptWindowToMedia(1080, 720);
            success = true;
        }
    }
    // 3.5 Rich Text Format (.rtf) — formatted through RichEdit, never raw markup.
    // Tried before the text branch (which still handles it if RichEdit fails).
    else if (ext == L".rtf") {
        if (m_rtf.Load(m_hwnd, filePath)) {
            m_docType = DocumentType::Rtf;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_rtf.GetFormatBadge();
            AdaptWindowToMedia(920, 780);
            success = true;
        } else if (m_text.LoadFile(filePath, m_d2d.GetDWriteFactory())) {
            m_docType = DocumentType::Text;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            WCHAR badge[128];
            swprintf_s(badge, L"%s • %d LINES • %0.1f KB",
                m_text.GetLanguageName().c_str(), m_text.GetLineCount(),
                (float)m_text.GetFileSize() / 1024.0f);
            m_formatBadgeText = badge;
            AdaptWindowToMedia(960, 720);
            success = true;
        }
    }
    // 3.6 HTML — browser-grade rendering when the WebView2 runtime is present
    // (page script disabled), otherwise the dependency-free reader view.
    else if (ext == L".html" || ext == L".htm" || ext == L".xhtml") {
        if (m_html.Create(m_hwnd, filePath, m_dpiScale)) {
            m_docType = DocumentType::Markdown;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = L"HTML • BROWSER VIEW • SCRIPTS OFF";
            AdaptWindowToMedia(1020, 820);
            LayoutHtmlView();
            success = true;
        }
        std::string readerText;
        std::wstring pageTitle;
        int links = 0;
        if (!success &&
            WinPreview::ConvertHtmlFile(filePath, readerText, pageTitle, links) &&
            m_md.LoadMarkdownText(readerText)) {
            std::wstring badge = L"HTML • READER VIEW";
            if (!pageTitle.empty()) {
                std::wstring shortTitle = pageTitle;
                if (shortTitle.size() > 58) shortTitle = shortTitle.substr(0, 57) + L"…";
                badge += L" • " + shortTitle;
            }
            if (links > 0) badge += L" • " + std::to_wstring(links) + L" LINKS";
            m_md.SetBadgeOverride(badge);
            m_docType = DocumentType::Markdown;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = badge;
            AdaptWindowToMedia(940, 760);
            success = true;
        }
    }
    // 4. Source Code & Text Documents
    else if (isTextExt(ext) || isKnownTextFilename(m_fileName)) {
        if (m_text.LoadFile(filePath, m_d2d.GetDWriteFactory())) {
            m_docType = DocumentType::Text;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);

            WCHAR badge[128];
            swprintf_s(badge, L"%s • %d LINES • %0.1f KB",
                m_text.GetLanguageName().c_str(), m_text.GetLineCount(), (float)m_text.GetFileSize() / 1024.0f);
            m_formatBadgeText = badge;

            AdaptWindowToMedia(960, 720);
            success = true;
        }
    }
    // 5. SVG Vector Graphics (.svgz is the same document, gzipped)
    else if (ext == L".svg" || ext == L".svgz") {
        std::wstring svgPath = filePath;
        std::wstring svgTempDir;
        if (ext == L".svgz") {
            WCHAR temp[MAX_PATH] = {};
            if (GetTempPathW(MAX_PATH, temp)) {
                std::wstring root = std::wstring(temp) + L"WinPreview-svgz";
                CreateDirectoryW(root.c_str(), NULL);
                svgTempDir = root + L"\\" + std::to_wstring(GetTickCount64());
                ArchiveEngine archive;
                std::wstring error;
                if (archive.ExtractAll(filePath, svgTempDir, error)) {
                    WIN32_FIND_DATAW found = {};
                    std::wstring pattern = svgTempDir + L"\\*";
                    HANDLE hFind = FindFirstFileW(pattern.c_str(), &found);
                    if (hFind != INVALID_HANDLE_VALUE) {
                        do {
                            if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                            svgPath = svgTempDir + L"\\" + found.cFileName;
                            break;
                        } while (FindNextFileW(hFind, &found));
                        FindClose(hFind);
                    }
                }
            }
        }

        bool svgLoaded = m_svg.LoadFromFile(m_d2d.GetRenderTarget(), svgPath);

        if (!svgTempDir.empty()) {
            // The document is parsed into memory by now; drop the extracted copy.
            WIN32_FIND_DATAW found = {};
            std::wstring pattern = svgTempDir + L"\\*";
            HANDLE hFind = FindFirstFileW(pattern.c_str(), &found);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                        DeleteFileW((svgTempDir + L"\\" + found.cFileName).c_str());
                    }
                } while (FindNextFileW(hFind, &found));
                FindClose(hFind);
            }
            RemoveDirectoryW(svgTempDir.c_str());
            if (svgPath != filePath) {
                WCHAR temp[MAX_PATH] = {};
                if (GetTempPathW(MAX_PATH, temp)) {
                    RemoveDirectoryW((std::wstring(temp) + L"WinPreview-svgz").c_str());
                }
            }
        }

        if (svgLoaded) {
            m_docType = DocumentType::Svg;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_svg.GetMetadataString();
            D2D1_SIZE_F sz = m_svg.GetOriginalSize();
            int targetW = (int)sz.width;
            int targetH = (int)sz.height;
            if (targetW > 1200) { targetH = (int)((float)targetH * 1200.0f / (float)targetW); targetW = 1200; }
            if (targetW < 520) { targetH = (int)((float)targetH * 520.0f / (float)(std::max)(targetW, 1)); targetW = 520; }
            AdaptWindowToMedia(targetW, targetH);
            success = true;
        }
    }
    // 5.5 3D models (OBJ / STL / PLY / OFF / AMF / 3DS / 3MF / GLB / glTF)
    else if (IsModelExtension(ext)) {
        if (LoadModel(filePath)) {
            success = true;
        }
    }
    // 6. Typographic Fonts (.ttf, .otf, .woff, .woff2)
    else if (ext == L".ttf" || ext == L".otf" || ext == L".woff" || ext == L".woff2" || ext == L".ttc") {
        if (m_font.LoadFromFile(m_d2d.GetDWriteFactory(), filePath)) {
            m_docType = DocumentType::Font;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_font.GetFormatBadge();
            AdaptWindowToMedia(920, 720);
            success = true;
        }
    }
    // 7. Jupyter Notebooks (.ipynb)
    else if (ext == L".ipynb") {
        if (m_md.LoadNotebookFile(filePath)) {
            m_docType = DocumentType::Notebook;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_md.GetFormatBadge();
            AdaptWindowToMedia(940, 760);
            success = true;
        }
    }
    // 8. Markdown Documents (.md, .markdown, .mb, .mdown, .mkd, .mdx)
    else if (isMarkdownExt(ext)) {
        if (m_text.LoadFile(filePath, m_d2d.GetDWriteFactory())) {
            m_docType = DocumentType::Text;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            WCHAR badge[128];
            swprintf_s(badge, L"%s • %d LINES • %0.1f KB",
                m_text.GetLanguageName().c_str(), m_text.GetLineCount(), (float)m_text.GetFileSize() / 1024.0f);
            m_formatBadgeText = badge;
            AdaptWindowToMedia(960, 720);
            success = true;
        } else if (m_md.LoadMarkdownFile(filePath)) {
            m_docType = DocumentType::Markdown;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_md.GetFormatBadge();
            AdaptWindowToMedia(920, 720);
            success = true;
        }
    }
    // 9. Presentation Slides & Office Documents (PPTX, XLSX, DOCX, ODT, ODS, ODP, KEY, NUMBERS, PAGES)
    else if (isOfficeExt(ext)) {
        // Word/OpenDocument text is parsed into blocks; anything the parser
        // cannot open yet keeps the shell thumbnail it had before.
        if (m_office.LoadDocument(filePath)) {
            if (m_office.GetKind() == OfficeKind::Book) {
                RestoreBookProgress(filePath);
                RestoreBookFontSize();
            }
            m_docType = DocumentType::OfficeDoc;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_office.GetFormatBadge();
            AdaptWindowToMedia(900, 720);
            UpdateWindow(m_hwnd);
            // A restored chapter can only be scrolled to after the first layout.
            InvalidateRect(m_hwnd, NULL, FALSE);
            success = true;
        } else if (WicDecoder::LoadShellThumbnail(m_d2d.GetWICFactory(), m_d2d.GetRenderTarget(), filePath, 1280, &m_officeBitmap)) {
            m_docType = DocumentType::Office;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);

            D2D1_SIZE_F sz = m_officeBitmap->GetSize();
            m_officeWidth = (UINT)sz.width;
            m_officeHeight = (UINT)sz.height;

            if (ext == L".pptx" || ext == L".ppt" || ext == L".key" || ext == L".odp") {
                m_formatBadgeText = L"PRESENTATION SLIDES • 16:9";
            } else if (ext == L".xlsx" || ext == L".xls" || ext == L".numbers" || ext == L".ods") {
                m_formatBadgeText = L"SPREADSHEET WORKBOOK";
            } else if (ext == L".docx" || ext == L".doc" || ext == L".pages" || ext == L".odt") {
                m_formatBadgeText = L"WORD DOCUMENT";
            } else {
                m_formatBadgeText = L"OFFICE DOCUMENT";
            }

            // Legacy binary formats (.doc/.xls/.ppt) and formats without a
            // parser yet show the Windows thumbnail, so say that out loud.
            m_formatBadgeText += L" • PREVIEW IMAGE";
            if (ext == L".doc" || ext == L".xls" || ext == L".ppt") {
                m_formatBadgeText += L" • LEGACY FORMAT";
            }

            int targetW = (int)m_officeWidth;
            int targetH = (int)m_officeHeight;
            if (targetW > 1200) { targetH = (int)((float)targetH * 1200.0f / targetW); targetW = 1200; }
            AdaptWindowToMedia(targetW, targetH);
            success = true;
        }
    }
    // 10. Compressed Archives & Packages (.zip, .jar, .apk, .nupkg, .war, .aar, .whl, .msix, .appx, .vsix, .cbz, .xpi, .crx, .egg)
    else if (isArchiveExt(ext)) {
        if ((ext == L".cbz" || ext == L".cbr") && m_comic.LoadArchive(filePath)) {
            m_docType = DocumentType::Comic;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_comic.GetFormatBadge();
            AdaptWindowToMedia(900, 760);
            UpdateWindow(m_hwnd);
            success = true;
        } else if (m_folder.LoadFromArchive(filePath)) {
            m_docType = DocumentType::Folder;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_folder.GetFormatBadge();
            AdaptWindowToMedia(960, 700);
            UpdateWindow(m_hwnd);
            success = true;
        }
    }
    // 11. Windows System Binaries (.exe, .dll, .sys, .ocx, .cpl, .scr, .msi)
    else if (isBinaryExt(ext)) {
        const bool loaded = (ext == L".msi")
            ? m_system.LoadMsi(filePath, m_d2d.GetDWriteFactory(), m_d2d.GetRenderTarget(), m_d2d.GetWICFactory())
            : m_system.LoadBinary(filePath, m_d2d.GetDWriteFactory(), m_d2d.GetRenderTarget(), m_d2d.GetWICFactory());
        if (loaded) {
            m_docType = DocumentType::Binary;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_system.GetFormatBadge();
            AdaptWindowToMedia(940, 680);
            success = true;
        }
    }
    // 11.5 Password-protected certificate bundles (.pfx/.p12)
    else if ((ext == L".pfx" || ext == L".p12") &&
             GetFileAttributesW(filePath.c_str()) != INVALID_FILE_ATTRIBUTES &&
             !m_system.LoadCertificate(filePath, m_d2d.GetDWriteFactory(), m_d2d.GetRenderTarget(),
                                       m_d2d.GetWICFactory())) {
        m_unsupportedKind = UnsupportedKind::PasswordProtected;
        m_unsupportedDetail = L"Password-protected certificate bundles need their password; open this in certmgr.msc or the app that issued it.";
        m_docType = DocumentType::Unsupported;
        LoadUnsupportedFileInfo(filePath);
        m_showSidebar = false;
        if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
        m_formatBadgeText = m_unsupportedTypeName;
        AdaptWindowToMedia(940, 640);
        success = true;
    }

    // 12. Windows Shell Shortcuts & Links (.lnk, .url)
    else if (isShortcutExt(ext)) {
        if (m_system.LoadShortcut(filePath, m_d2d.GetDWriteFactory(), m_d2d.GetRenderTarget(), m_d2d.GetWICFactory())) {
            m_docType = DocumentType::Shortcut;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_system.GetFormatBadge();
            AdaptWindowToMedia(860, 600);
            success = true;
        }
    }
    // 13. Security Certificates (.cer, .crt, .der, .pem)
    else if (isCertificateExt(ext)) {
        if (m_system.LoadCertificate(filePath, m_d2d.GetDWriteFactory(), m_d2d.GetRenderTarget(), m_d2d.GetWICFactory())) {
            m_docType = DocumentType::Certificate;
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            m_formatBadgeText = m_system.GetFormatBadge();
            if (m_system.GetCertificateCount() > 1) {
                m_formatBadgeText += L" • " + std::to_wstring(m_system.GetCertificateCount()) + L" IN BUNDLE";
            }
            AdaptWindowToMedia(880, 640);
            success = true;
        }
    }
    // 14. Image (via WIC)
    else if ((isImageExt(ext) || ext.empty()) && !(ext.empty() && looksLikeTextFile(filePath))) {
        m_hasDetectedContentBounds = false;
        m_trimBlackBars = true;
        m_imagePageCount = 1;
        m_imagePage = 0;
        D2D1_RECT_F bounds = {};
        const bool imageLoaded = WicDecoder::LoadImageFromFile(
            m_d2d.GetWICFactory(), m_d2d.GetRenderTarget(), filePath,
            &m_imageBitmap, &m_imageWidth, &m_imageHeight, &bounds);
        if (!imageLoaded) {
            m_imageDecodeFailed = true;
            m_imageDecodeMissingCodec = WicDecoder::MissingCodec(m_d2d.GetWICFactory(), filePath);
        }
        if (imageLoaded) {
            m_docType = DocumentType::Image;
            m_contentBounds = bounds;
            float cw = bounds.right - bounds.left;
            float ch = bounds.bottom - bounds.top;
            if ((cw < (float)m_imageWidth - 14.0f) || (ch < (float)m_imageHeight - 14.0f)) {
                m_hasDetectedContentBounds = true;
            }
            WicDecoder::GetImageMetadata(m_d2d.GetWICFactory(), filePath, &m_imageMeta);
            if (ext == L".tif" || ext == L".tiff") {
                UINT frames = WicDecoder::GetFrameCount(filePath);
                if (frames > 1) m_imagePageCount = frames;
            }
            if (ext == L".gif" && LoadAnimation(filePath)) {
                WCHAR animBadge[96];
                swprintf_s(animBadge, L"GIF • %u FRAMES • %u × %u",
                           (unsigned)m_animFrames.size(), m_imageWidth, m_imageHeight);
                m_formatBadgeText = animBadge;
            } else {
                UpdateImageBadge();
            }
            m_showSidebar = false;
            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
            success = true;

            int targetW = (int)m_imageWidth;
            int targetH = (int)m_imageHeight;
            if (m_hasDetectedContentBounds && m_trimBlackBars) {
                targetW = (int)(cw + 0.5f);
                targetH = (int)(ch + 0.5f);
            }
            AdaptWindowToMedia(targetW, targetH);
        }
    }

    // 15. Auto-Detect Plain Text Content for extensionless files or unrecognized
    //     extensions. Known binary families are excluded: a truncated PDF or a
    //     corrupt image must report failure, not open as mojibake.
    auto isFontExt = [](const std::wstring& e) {
        return (e == L".ttf" || e == L".otf" || e == L".woff" || e == L".woff2" || e == L".ttc");
    };
    const bool knownBinaryFamily =
        isImageExt(ext) || isMediaExt(ext) || isSpreadsheetExt(ext) || isOfficeExt(ext) ||
        isArchiveExt(ext) || isBinaryExt(ext) || isCertificateExt(ext) || isFontExt(ext) ||
        ext == L".pdf" || ext == L".epub" || ext == L".dbf";

    if (!success && !knownBinaryFamily && fileAttrs != INVALID_FILE_ATTRIBUTES &&
        !(fileAttrs & FILE_ATTRIBUTE_DIRECTORY)) {
        HANDLE hProbe = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (hProbe != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER liProbe;
            if (GetFileSizeEx(hProbe, &liProbe) && liProbe.QuadPart > 0 && liProbe.QuadPart <= 16 * 1024 * 1024) {
                BYTE probeBuf[1024] = {};
                DWORD bytesRead = 0;
                if (ReadFile(hProbe, probeBuf, 1024, &bytesRead, NULL) && bytesRead > 0) {
                    bool hasNull = false;
                    for (DWORD i = 0; i < bytesRead; ++i) {
                        if (probeBuf[i] == 0) { hasNull = true; break; }
                    }
                    if (!hasNull) {
                        CloseHandle(hProbe);
                        hProbe = INVALID_HANDLE_VALUE;
                        if (m_text.LoadFile(filePath, m_d2d.GetDWriteFactory())) {
                            m_docType = DocumentType::Text;
                            m_showSidebar = false;
                            if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
                            WCHAR badge[128];
                            swprintf_s(badge, L"%s • %d LINES • %0.1f KB",
                                m_text.GetLanguageName().c_str(), m_text.GetLineCount(), (float)m_text.GetFileSize() / 1024.0f);
                            m_formatBadgeText = badge;
                            AdaptWindowToMedia(960, 720);
                            success = true;
                        }
                    }
                }
            }
            if (hProbe != INVALID_HANDLE_VALUE) CloseHandle(hProbe);
        }
    }

    // 16. Fallback for non-supported binary formats (.bin, .dat, .iso, etc.)
    if (!success && fileAttrs != INVALID_FILE_ATTRIBUTES && !(fileAttrs & FILE_ATTRIBUTE_DIRECTORY)) {
        m_unsupportedKind = UnsupportedKind::None;
        m_unsupportedDetail.clear();
        if (m_imageDecodeFailed) {
            // WebP and JPEG XL ship their own decoders, so a failure there is a
            // damaged file even when Windows has no codec registered.
            const bool bundledDecoder = (ext == L".webp" || ext == L".jxl");
            if (m_imageDecodeMissingCodec && !bundledDecoder) {
                m_unsupportedKind = UnsupportedKind::NeedsCodec;
                if (ext == L".heic" || ext == L".heif" || ext == L".avif") {
                    m_unsupportedDetail = L"HEIF and AVIF images need the HEIF Image Extensions from the Microsoft Store.";
                } else if (isImageExt(ext)) {
                    m_unsupportedDetail = L"Windows has no image codec registered for this format.";
                }
            } else {
                m_unsupportedKind = UnsupportedKind::NotSupportedYet;
                m_unsupportedDetail = L"This image could not be decoded; it may be truncated or use a feature the decoder does not support.";
            }
        }
        m_docType = DocumentType::Unsupported;
        LoadUnsupportedFileInfo(filePath);
        m_showSidebar = false;
        if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
        m_formatBadgeText = m_unsupportedTypeName;
        int targetW = (int)(620.0f * m_dpiScale + 0.5f);
        int targetH = (int)(460.0f * m_dpiScale + 0.5f);
        AdaptWindowToMedia(targetW, targetH);
        UpdateLayout();
        success = true;
    }

    if (success) {
        UpdateWindowTitle();

        m_rotation = 0;
        FitToWindow();
        UpdateLayout();
        m_lastTimerTick = GetTickCount64();
        GetCursorPos(&m_lastGlobalMousePos);
        POINT clPt = m_lastGlobalMousePos;
        ScreenToClient(m_hwnd, &clPt);
        m_lastActiveMousePos = clPt;

        // Controls start visible (like Quick Look / Photos) and fade out after a
        // short idle period. Clicking the canvas toggles them at any time.
        WakeAllUiAndCursor();
        if (m_cleanShowcaseMode) {
            m_dockOpacity = 1.0f;
            m_dockTargetOpacity = 1.0f;
            m_inactivityMs = 0;
        }
        // Space must type a space in both the code editor and the table editor,
        // not close the preview through the global QuickLook hook.
        SyncSpaceSuppression();
        if ((m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) &&
            m_text.IsReadOnly()) {
            ShowToast(L"Files over 16 MB open read-only.");
        }
        InvalidateRect(m_hwnd, NULL, FALSE);
    }

    return success;
}

void AppWindow::SetPage(int page) {
    if (m_docType != DocumentType::Pdf || page < 0 || page >= m_totalPages) return;
    m_currentPage = page;

    // The stale page bitmap is dropped immediately; the new one arrives a frame
    // or two later via WM_PDF_RASTER_DONE so pdfium never blocks the UI thread.
    SafeRelease(m_pdfPageBitmap);
    m_pdfRasterScale = 0.0f;

    float pw = 0.0f, ph = 0.0f;
    if (m_pdf.GetPageSize(page, &pw, &ph)) {
        m_pdfPageWidth = pw;
        m_pdfPageHeight = ph;
        m_pdf.LoadTextPage(page);
    }

    InvalidateRect(m_hwnd, NULL, FALSE);
    RequestPdfRaster(page, 1.75f); // crisp initial sample; EnsurePdfSharpness refines
}

// ---------------------------------------------------------------------------
// Background PDF rasterization
// ---------------------------------------------------------------------------

void AppWindow::RequestPdfRaster(int page, float sampleScale, UINT delayMs) {
    if (m_docType != DocumentType::Pdf || page < 0 || page >= m_totalPages) return;

    sampleScale = (std::clamp)(sampleScale, 1.0f, 5.0f);

    // Debounce: re-arming the same timer resets it, so a burst of zoom changes
    // (or arrow-key page flips) collapses into a single render of the final state.
    m_pdfRasterPendingPage = page;
    m_pdfRasterPendingScale = (std::max)(sampleScale, m_pdfRasterScale);
    SetTimer(m_hwnd, TIMER_PDF_RASTER, delayMs ? delayMs : 1, NULL);
}

void AppWindow::RenderPdfPageAsync(int page, float sampleScale) {
    if (page < 0 || page >= m_totalPages) return;

    if (!m_pdfRasterCtx) {
        m_pdfRasterCtx = std::make_shared<PdfRasterContext>();
        m_pdfRasterCtx->engine = &m_pdf;
        m_pdfRasterCtx->hwnd = m_hwnd;
    }
    auto ctx = m_pdfRasterCtx;
    // The context's engine/hwnd are immutable for the window's lifetime; only the
    // generation changes, and it is atomic.
    if (!ctx->hwnd) ctx->hwnd = m_hwnd;

    const unsigned int gen = ++m_pdfRasterGen;
    ctx->requestedGen.store(gen, std::memory_order_release);
    std::thread([ctx, page, sampleScale, gen]() {
        PdfRasterPayload* payload = new PdfRasterPayload();
        payload->gen = gen;
        payload->page = page;
        payload->sampleScale = sampleScale;

        // The context lock serializes this render with window/app teardown; the
        // worker never dereferences AppWindow itself.
        std::lock_guard<std::mutex> lock(ctx->mutex);
        if (!ctx->alive || !ctx->engine) {
            delete payload;
            return;
        }
        // A newer page/zoom was requested while this job waited for the lock:
        // do not burn a full-page raster on an abandoned frame.
        if (ctx->requestedGen.load(std::memory_order_acquire) != gen) {
            delete payload;
            return;
        }

        // Worker render: the winding order is BGRA top-down, matching what the
        // UI thread creates its bitmap from. All pdfium access is serialized by
        // PdfEngine's internal mutex.
        payload->ok = ctx->engine->GetPageSize(page, &payload->pageWidth, &payload->pageHeight);
        if (payload->ok) {
            int pxW = (int)(payload->pageWidth * sampleScale + 0.5f);
            int pxH = (int)(payload->pageHeight * sampleScale + 0.5f);

            // Memory ceiling (~64 MB BGRA) so huge pages at high zoom can't OOM.
            constexpr int kMaxPixels = 16 * 1024 * 1024;
            float shrink = 1.0f;
            if ((long long)pxW * (long long)pxH > kMaxPixels) {
                shrink = sqrtf((float)kMaxPixels / ((float)pxW * (float)pxH));
                pxW = (int)(pxW * shrink + 0.5f);
                pxH = (int)(pxH * shrink + 0.5f);
                payload->sampleScale = sampleScale * shrink;
            }
            if (pxW > 0 && pxH > 0) {
                payload->width = pxW;
                payload->height = pxH;
                payload->ok = ctx->engine->RenderPageToMemory(page, pxW, pxH, payload->pixels, payload->stride);
            } else {
                payload->ok = false;
            }
        }

        if (!ctx->alive || !ctx->hwnd || !IsWindow(ctx->hwnd)) {
            delete payload;
            return;
        }
        if (!PostMessageW(ctx->hwnd, WM_PDF_RASTER_DONE, (WPARAM)payload, 0)) {
            delete payload;
        }
    }).detach();
}

void AppWindow::EnsurePdfSharpness() {
    if (m_docType != DocumentType::Pdf) return;

    // Resolution needed to look 1:1 sharp at the current zoom & DPI.
    const float needed = m_zoom * m_dpiScale;
    if (needed <= 0.0f) return;

    // Re-rasterize only when the existing bitmap is meaningfully under-resolved.
    if (needed <= m_pdfRasterScale * 1.15f) return;

    // Provide 25% headroom so moderate zoom changes don't trigger re-renders.
    const float target = (std::clamp)(needed * 1.25f, 1.75f, 5.0f);
    RequestPdfRaster(m_currentPage, target, 120);
}

void AppWindow::OpenCurrentFileInDefaultApp() {
    if (m_currentFilePath.empty()) return;
    ShellExecuteW(NULL, L"open", m_currentFilePath.c_str(), NULL, NULL, SW_SHOWNORMAL);
    HideMainWindow();
}

// ---------------------------------------------------------------------------
// Peer-list cache for arrow-key folder navigation.
// Enumerating the whole directory with FindFirstFile on every keypress adds
// noticeable latency in large folders; we enumerate once per directory and
// reuse the (logically sorted) list until the preview moves to another folder.
// ---------------------------------------------------------------------------
static std::wstring  s_peerCacheDir;
static std::vector<std::wstring> s_peerCache;
static DWORD s_peerCacheTime = 0;

static bool BuildFolderPeerList(
    const std::wstring& folder,
    std::vector<std::wstring>& outPeers)
{
    std::wstring searchPattern = folder;
    if (searchPattern.empty() || (searchPattern.back() != L'\\' && searchPattern.back() != L'/')) {
        searchPattern += L'\\';
    }
    std::wstring prefix = searchPattern;
    searchPattern += L"*.*";

    WIN32_FIND_DATAW ffd;
    HANDLE hFind = FindFirstFileW(searchPattern.c_str(), &ffd);
    if (hFind == INVALID_HANDLE_VALUE) return false;

    struct PeerEntry {
        std::wstring path;
        bool isDirectory;
    };
    std::vector<PeerEntry> entries;

    do {
        // Skip hidden and system files
        if (ffd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;

        std::wstring filename = ffd.cFileName;
        if (filename == L"." || filename == L"..") continue;
        if (!filename.empty() && filename[0] == L'.') continue;

        bool isDir = (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        entries.push_back({ prefix + filename, isDir });
    } while (FindNextFileW(hFind, &ffd) != 0);

    FindClose(hFind);

    // Windows Explorer natural numeric/logical sort: directories first, then files
    std::sort(entries.begin(), entries.end(), [](const PeerEntry& a, const PeerEntry& b) {
        if (a.isDirectory != b.isDirectory) {
            return a.isDirectory; // Directories come before files
        }
        return StrCmpLogicalW(a.path.c_str(), b.path.c_str()) < 0;
    });

    outPeers.clear();
    outPeers.reserve(entries.size());
    for (const auto& e : entries) {
        outPeers.push_back(e.path);
    }
    return true;
}

void AppWindow::NavigateFolder(int delta) {
    if (m_currentFilePath.empty() || m_docType == DocumentType::None) return;

    DWORD now = GetTickCount();
    static DWORD s_lastNavTime = 0;
    // Throttle keyboard repeat to at most 1 navigation every 40ms to keep UI responsive
    if (delta != 0 && now - s_lastNavTime < 40) {
        return;
    }    s_lastNavTime = now;

    // Auto-save modified text or spreadsheet files before navigating away so edits are never lost
    if ((m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) && m_text.IsModified()) {
        if (!m_text.SaveFile()) {
            ShowToast(L"Could not save your edits — navigation cancelled to protect the file.");
            return;
        }
    }

    std::wstring current = m_currentFilePath;
    while (!current.empty() && (current.back() == L'\\' || current.back() == L'/')) {
        current.pop_back();
    }
    size_t lastSlash = current.find_last_of(L"\\/");
    if (lastSlash == std::wstring::npos) return;

    std::wstring folder = current.substr(0, lastSlash);

    std::vector<std::wstring> peerFiles;
    int curIdx = -1;

    // Check if we have a fresh valid cache (within 4000ms TTL) for the same folder
    bool isCacheFresh = (now - s_peerCacheTime < 4000);
    bool sameDir = (s_peerCacheDir.size() == folder.size() && _wcsicmp(s_peerCacheDir.c_str(), folder.c_str()) == 0);

    if (sameDir && isCacheFresh && !s_peerCache.empty()) {
        peerFiles = s_peerCache;
        for (size_t i = 0; i < peerFiles.size(); i++) {
            if (_wcsicmp(peerFiles[i].c_str(), m_currentFilePath.c_str()) == 0 ||
                _wcsicmp(peerFiles[i].c_str(), current.c_str()) == 0) {
                curIdx = (int)i;
                break;
            }
        }
    } else {
        // 1. Primary: Query active Windows Explorer or Desktop window directly!
        // This obtains the EXACT placement order and visual sequence as displayed in the folder view
        // (respecting user sort order by name, date modified, type, size, grouped view, etc.).
        if (ExplorerHook::GetExplorerViewItems(m_currentFilePath, peerFiles, curIdx) && !peerFiles.empty()) {
            s_peerCache = peerFiles;
            s_peerCacheDir = folder;
            s_peerCacheTime = now;
        } else {
            // 2. Fallback: Filesystem directory enumeration when opened standalone without an Explorer window
            s_peerCache.clear();
            if (!BuildFolderPeerList(folder, s_peerCache)) return;
            s_peerCacheDir = folder;
            s_peerCacheTime = now;
            peerFiles = s_peerCache;

            for (size_t i = 0; i < peerFiles.size(); i++) {
                if (_wcsicmp(peerFiles[i].c_str(), m_currentFilePath.c_str()) == 0 ||
                    _wcsicmp(peerFiles[i].c_str(), current.c_str()) == 0) {
                    curIdx = (int)i;
                    break;
                }
            }
            if (curIdx < 0 && !peerFiles.empty()) {
                curIdx = 0;
            }
        }
    }

    int totalCount = (int)peerFiles.size();
    if (totalCount <= 1 || curIdx < 0) return;

    // Step to the next or previous index based on arrow key
    int nextIdx = curIdx + delta;

    // Continuous loop navigation:
    // If at the end item -> start from 1st item
    // If at the 1st item -> wrap around to the end item
    if (m_loopFolderNav) {
        if (nextIdx >= totalCount) {
            nextIdx = 0;
        } else if (nextIdx < 0) {
            nextIdx = totalCount - 1;
        }
    } else {
        if (nextIdx < 0 || nextIdx >= totalCount) {
            return;
        }
    }

    std::wstring nextFile = peerFiles[nextIdx];

    // Cancel any pending Explorer navigation timer so it doesn't trigger a duplicate reload
    KillTimer(m_hwnd, TIMER_EXPLORER_NAV);

    // Synchronize Windows Explorer selection so Explorer's live highlight matches the preview
    ExplorerHook::SelectExplorerItem(nextFile);

    OpenFile(nextFile);
    InvalidateRect(m_hwnd, NULL, FALSE);

    // Avoid pathological memory: the cache only ever holds one folder's names.
    if (s_peerCache.size() > 20000) s_peerCache.clear();
}

void AppWindow::NextPage() {
    if (m_docType == DocumentType::Pdf && m_currentPage + 1 < m_totalPages) {
        SetPage(m_currentPage + 1);
    } else if (m_docType == DocumentType::Rtf && m_rtf.GetPage() + 1 < m_rtf.GetPageCount()) {
        m_rtf.NextPage();
        m_formatBadgeText = m_rtf.GetFormatBadge();
        InvalidateRect(m_hwnd, NULL, FALSE);
    } else {
        NavigateFolder(1);
    }
}

void AppWindow::PrevPage() {
    if (m_docType == DocumentType::Pdf && m_currentPage > 0) {
        SetPage(m_currentPage - 1);
    } else if (m_docType == DocumentType::Rtf && m_rtf.GetPage() > 0) {
        m_rtf.PrevPage();
        m_formatBadgeText = m_rtf.GetFormatBadge();
        InvalidateRect(m_hwnd, NULL, FALSE);
    } else {
        NavigateFolder(-1);
    }
}

void AppWindow::Rotate(int delta) {
    m_rotation = (m_rotation + delta + 360) % 360;
    if (m_isFitMode) FitToWindow();
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::FitToWindow() {
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    float clientWDip = PxToDip(rc.right - rc.left);
    float clientHDip = PxToDip(rc.bottom - rc.top);
    float pad = (m_docType == DocumentType::Pdf) ? 48.0f : 0.0f;
    float availW = clientWDip - (m_showSidebar ? m_sidebarWidth : 0.0f) - pad;
    float availH = clientHDip - pad;

    if (availW <= 10.0f || availH <= 10.0f) return;

    float docW = 0.0f, docH = 0.0f;
    if (m_docType == DocumentType::Image) {
        if (m_hasDetectedContentBounds && m_trimBlackBars) {
            docW = m_contentBounds.right - m_contentBounds.left;
            docH = m_contentBounds.bottom - m_contentBounds.top;
        } else {
            docW = (float)m_imageWidth;
            docH = (float)m_imageHeight;
        }
    } else if (m_docType == DocumentType::Pdf) {
        docW = m_pdfPageWidth;
        docH = m_pdfPageHeight;
    } else if (m_docType == DocumentType::Office) {
        docW = (float)m_officeWidth;
        docH = (float)m_officeHeight;
    } else {
        return;
    }

    if (docW <= 0.0f || docH <= 0.0f) return;

    if (m_rotation == 90 || m_rotation == 270) {
        std::swap(docW, docH);
    }

    float scaleX = availW / docW;
    float scaleY = availH / docH;
    m_zoom = (std::min)(scaleX, scaleY);
    if (m_zoom > 2.0f && m_docType == DocumentType::Pdf) m_zoom = 2.0f;

    m_panX = 0.0f;
    m_panY = 0.0f;

    // Height-constrained tall documents otherwise fill the window from y=0 and
    // slide underneath the floating toolbar pill. When the dock is visible and
    // the height axis is the binding constraint, bias the vertical centering
    // down into the free band below the dock (62dip band → +31dip shift).
    const float kDockBand = 62.0f;
    if (scaleY < scaleX && m_dockOpacity > 0.1f && !m_isFullscreen) {
        m_panY += kDockBand * 0.5f;
    }

    m_targetZoom = m_zoom;
    m_targetPanX = m_panX;
    m_targetPanY = m_panY;
    m_isMomentumActive = false;
    m_dragVelX = 0.0f;
    m_dragVelY = 0.0f;
    m_isFitMode = true;

    EnsurePdfSharpness();
}

void AppWindow::AdaptWindowToMedia(int mediaW, int mediaH) {
    if (m_rememberWindowSize) return;
    if (mediaW <= 0 || mediaH <= 0 || m_isFullscreen) return;

    HMONITOR hMon = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfo(hMon, &mi)) return;

    RECT work = mi.rcWork;
    int workW = work.right - work.left;
    int workH = work.bottom - work.top;

    float maxAvailW = (float)workW * 0.88f;
    float maxAvailH = (float)workH * 0.88f;
    float maxCanvasH = maxAvailH;
    float maxCanvasW = maxAvailW;

    float minCanvasW = 340.0f * m_dpiScale;
    float minCanvasH = 220.0f * m_dpiScale;

    float scale = 1.0f;
    if ((float)mediaW > maxCanvasW || (float)mediaH > maxCanvasH) {
        scale = (std::min)(maxCanvasW / (float)mediaW, maxCanvasH / (float)mediaH);
    }

    float targetCanvasW = (float)mediaW * scale;
    float targetCanvasH = (float)mediaH * scale;

    if (targetCanvasW < minCanvasW) {
        float up = minCanvasW / targetCanvasW;
        targetCanvasW = minCanvasW;
        targetCanvasH = (std::min)(targetCanvasH * up, maxCanvasH);
    }
    if (targetCanvasH < minCanvasH) {
        float up = minCanvasH / targetCanvasH;
        targetCanvasH = minCanvasH;
        targetCanvasW = (std::min)(targetCanvasW * up, maxCanvasW);
    }

    int clientW = (int)(targetCanvasW + 0.5f);
    int clientH = (int)(targetCanvasH + 0.5f);

    DWORD style = (DWORD)GetWindowLongPtr(m_hwnd, GWL_STYLE);
    DWORD exStyle = (DWORD)GetWindowLongPtr(m_hwnd, GWL_EXSTYLE);
    RECT winRc = { 0, 0, clientW, clientH };

    typedef BOOL (WINAPI *PFN_AdjustWindowRectExForDpi)(LPRECT, DWORD, BOOL, DWORD, UINT);
    typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    PFN_AdjustWindowRectExForDpi pfnAdjust = hUser32 ? (PFN_AdjustWindowRectExForDpi)GetProcAddress(hUser32, "AdjustWindowRectExForDpi") : nullptr;
    PFN_GetDpiForWindow pfnGetDpi = hUser32 ? (PFN_GetDpiForWindow)GetProcAddress(hUser32, "GetDpiForWindow") : nullptr;

    if (pfnAdjust && pfnGetDpi) {
        UINT dpi = pfnGetDpi(m_hwnd);
        pfnAdjust(&winRc, style, FALSE, exStyle, dpi);
    } else {
        AdjustWindowRectEx(&winRc, style, FALSE, exStyle);
    }

    int totalWinW = winRc.right - winRc.left;
    int totalWinH = winRc.bottom - winRc.top;

    int posX = work.left + (workW - totalWinW) / 2;
    int posY = work.top + (workH - totalWinH) / 2;
    if (posY < work.top) posY = work.top;
    if (posX < work.left) posX = work.left;

    SetWindowPos(m_hwnd, NULL, posX, posY, totalWinW, totalWinH, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    // Exact single-pixel client area verification & fine calibration
    RECT actualClient;
    GetClientRect(m_hwnd, &actualClient);
    int actualW = actualClient.right - actualClient.left;
    int actualH = actualClient.bottom - actualClient.top;
    if (actualW != clientW || actualH != clientH) {
        totalWinW += (clientW - actualW);
        totalWinH += (clientH - actualH);
        posX = work.left + (workW - totalWinW) / 2;
        posY = work.top + (workH - totalWinH) / 2;
        if (posY < work.top) posY = work.top;
        if (posX < work.left) posX = work.left;
        SetWindowPos(m_hwnd, NULL, posX, posY, totalWinW, totalWinH, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    FitToWindow();
    UpdateLayout();
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ZoomIn() {
    if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
        m_text.ZoomIn();
    } else {
        float oldZoom = m_zoom;
        m_zoom = (std::clamp)(m_zoom * 1.25f, 0.05f, 25.0f);
        float factor = m_zoom / (oldZoom > 0.001f ? oldZoom : 1.0f);
        m_panX *= factor;
        m_panY *= factor;
        m_targetZoom = m_zoom;
        m_targetPanX = m_panX;
        m_targetPanY = m_panY;
        m_isFitMode = false;
        EnsurePdfSharpness();
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ZoomOut() {
    if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
        m_text.ZoomOut();
    } else {
        float oldZoom = m_zoom;
        m_zoom = (std::clamp)(m_zoom * 0.8f, 0.05f, 25.0f);
        float factor = m_zoom / (oldZoom > 0.001f ? oldZoom : 1.0f);
        m_panX *= factor;
        m_panY *= factor;
        m_targetZoom = m_zoom;
        m_targetPanX = m_panX;
        m_targetPanY = m_panY;
        m_isFitMode = false;
        EnsurePdfSharpness();
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ResetZoom() {
    m_zoom = 1.0f;
    m_panX = 0.0f;
    m_panY = 0.0f;
    m_targetZoom = 1.0f;
    m_targetPanX = 0.0f;
    m_targetPanY = 0.0f;
    m_isFitMode = false;
    EnsurePdfSharpness();
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ToggleFullscreen() {
    if (!m_isFullscreen) {
        m_preFullscreenStyle = GetWindowLong(m_hwnd, GWL_STYLE);
        GetWindowRect(m_hwnd, &m_preFullscreenRect);

        SetWindowLong(m_hwnd, GWL_STYLE, m_preFullscreenStyle & ~(WS_CAPTION | WS_THICKFRAME));

        HMONITOR hMon = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfo(hMon, &mi);

        SetWindowPos(m_hwnd, HWND_TOP,
            mi.rcMonitor.left, mi.rcMonitor.top,
            mi.rcMonitor.right - mi.rcMonitor.left,
            mi.rcMonitor.bottom - mi.rcMonitor.top,
            SWP_NOOWNERZORDER | SWP_FRAMECHANGED);

        m_isFullscreen = true;
        WakeAllUiAndCursor();
    } else {
        SetWindowLong(m_hwnd, GWL_STYLE, m_preFullscreenStyle);
        SetWindowPos(m_hwnd, NULL,
            m_preFullscreenRect.left, m_preFullscreenRect.top,
            m_preFullscreenRect.right - m_preFullscreenRect.left,
            m_preFullscreenRect.bottom - m_preFullscreenRect.top,
            SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);

        m_isFullscreen = false;
        WakeAllUiAndCursor();
    }
    UpdateLayout();
    UpdateHudPosition();
}

void AppWindow::LoadThumbnails() {
    ClearThumbnails();
    if (m_docType != DocumentType::Pdf || m_totalPages <= 0) return;

    m_thumbnails.reserve(m_totalPages);
    for (int i = 0; i < m_totalPages; i++) {
        ThumbnailItem item;
        item.pageIndex = i;
        item.label = std::to_wstring(i + 1);
        item.bitmap = nullptr; // Lazily rendered when entering viewport!
        m_thumbnails.push_back(item);
    }
}

void AppWindow::ClearThumbnails() {
    for (auto& item : m_thumbnails) {
        SafeRelease(item.bitmap);
    }
    m_thumbnails.clear();
}

void AppWindow::LoadOutline() {
    m_outline.clear();
    if (m_docType == DocumentType::Pdf) {
        m_outline = m_pdf.GetOutline();
    }
}

D2D1_SIZE_F AppWindow::GetClientSizeDip() const {
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    float scale = (m_dpiScale > 0.05f) ? m_dpiScale : 1.0f;
    return D2D1::SizeF((float)(rc.right - rc.left) / scale, (float)(rc.bottom - rc.top) / scale);
}

D2D1_RECT_F AppWindow::GetCanvasRectDip() const {
    D2D1_SIZE_F sz = GetClientSizeDip();
    return D2D1::RectF(
        (m_showSidebar && m_docType == DocumentType::Pdf) ? m_sidebarWidth : 0.0f,
        0.0f,
        sz.width,
        sz.height
    );
}

POINT AppWindow::WindowToCanvas(const POINT& pt, const D2D1_RECT_F& canvasRect) {
    POINT cPt;
    cPt.x = (LONG)((float)pt.x - canvasRect.left);
    cPt.y = (LONG)((float)pt.y - canvasRect.top);
    return cPt;
}

D2D1_POINT_2F AppWindow::CanvasToPageCoords(float mouseX, float mouseY, const D2D1_RECT_F& canvasRect) {
    if (m_docType != DocumentType::Pdf || m_pdfPageWidth <= 0.0f || m_pdfPageHeight <= 0.0f) {
        return D2D1::Point2F(0.0f, 0.0f);
    }
    float targetW = m_pdfPageWidth * m_zoom;
    float targetH = m_pdfPageHeight * m_zoom;
    float canvasCenterX = canvasRect.left + (canvasRect.right - canvasRect.left) / 2.0f;
    float canvasCenterY = canvasRect.top + (canvasRect.bottom - canvasRect.top) / 2.0f;
    float destLeft = canvasCenterX - (targetW / 2.0f) + m_panX;
    float destTop = canvasCenterY - (targetH / 2.0f) + m_panY;

    // Center of page for rotation
    D2D1_POINT_2F center = D2D1::Point2F(destLeft + targetW / 2.0f, destTop + targetH / 2.0f);
    float rad = -(float)m_rotation * 3.14159265358979323846f / 180.0f;
    float dx = mouseX - center.x;
    float dy = mouseY - center.y;
    float unrotX = center.x + dx * std::cos(rad) - dy * std::sin(rad);
    float unrotY = center.y + dx * std::sin(rad) + dy * std::cos(rad);

    float relX = unrotX - destLeft;
    float relY = unrotY - destTop;

    float pdfX = (relX / targetW) * m_pdfPageWidth;
    float pdfY = m_pdfPageHeight - (relY / targetH) * m_pdfPageHeight; // PDF Y is inverted (0 at bottom)
    return D2D1::Point2F(pdfX, pdfY);
}

void AppWindow::UpdateLayout() {
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;

    m_d2d.Resize(width, height);

    // Responsive PDF sidebar: the fixed 220dip panel is fine on normal windows, but on
    // a narrow one it must never crowd out the page canvas. Below 360dip of client
    // width it auto-collapses (transiently — restores when space returns) and never
    // touches the persisted preference. While shown, it is capped at half the window
    // so the canvas always keeps workable room.
    if (m_docType == DocumentType::Pdf) {
        float scale = (m_dpiScale > 0.05f) ? m_dpiScale : 1.0f;
        float clientWDip = (float)width / scale;
        if (m_showSidebar) {
            m_sidebarWidth = (std::min)(220.0f, clientWDip * 0.5f);
            if (clientWDip < 360.0f) {
                m_sidebarAutoCollapsed = true;
                m_showSidebar = false;
                m_sidebarWidth = 220.0f;
            }
        } else if (m_sidebarAutoCollapsed) {
            m_sidebarWidth = 220.0f;
            if (clientWDip >= 420.0f) {
                m_sidebarAutoCollapsed = false;
                m_showSidebar = true;
                m_sidebarWidth = (std::min)(220.0f, clientWDip * 0.5f);
            }
        } else {
            m_sidebarWidth = 220.0f;
        }
    }

    if (m_docType == DocumentType::Media) {
        if (m_isAudioOnly) {
            m_media.ShowVideoWindow(false);
        } else {
            int canvasX = m_showSidebar ? (int)(m_sidebarWidth * m_dpiScale + 0.5f) : 0;
            int canvasY = 0;
            int canvasW = width - canvasX;
            int canvasH = height;
            m_media.Resize(canvasX, canvasY, canvasW, canvasH);
            m_media.ShowVideoWindow(true);
            PositionVideoInputOverlay(canvasX, canvasY, canvasW, canvasH);
        }
        UpdateHudPosition();
    } else {
        m_media.ShowVideoWindow(false);
        if (m_videoInputHwnd) ShowWindow(m_videoInputHwnd, SW_HIDE);
        if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
    }
}

void AppWindow::DrawIconButton(const D2D1_RECT_F& rect, IconType icon, int buttonId, bool enabled) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(rect, 6.0f, 6.0f);

    float cx = rect.left + (rect.right - rect.left) / 2.0f;
    float cy = rect.top + (rect.bottom - rect.top) / 2.0f;
    float iconSize = 17.0f;

    bool isLoopActive = (buttonId == BTN_LOOP) && m_isLooping;
    bool isCropActive = (buttonId == BTN_CROP) && (m_isCropActive || (m_hasDetectedContentBounds && m_trimBlackBars));
    bool isSearchActive = (buttonId == BTN_SEARCH) && m_showSearch;
    bool isInfoActive = (buttonId == BTN_INFO) && m_showInspector;
    bool isSettingsActive = (buttonId == BTN_SETTINGS) && m_showSettings;
    bool isWrapActive = (buttonId == BTN_WRAP_TEXT) && m_text.IsWordWrap();
    bool isTableActive = (buttonId == BTN_TABLE_VIEW) && m_text.IsTableView();
    bool isSaveActive = (buttonId == BTN_SAVE_FILE) && m_text.IsModified();
    bool isOverflowActive = (buttonId == BTN_OVERFLOW_MENU) && m_showOverflowMenu;

    bool isStateActive = isLoopActive || isCropActive || isSearchActive || isInfoActive || isSettingsActive || isWrapActive || isTableActive || isSaveActive || isOverflowActive;

    // Active (press) state: tactile scale down (0.96) + active fill (Emil Kowalski / better-ui)
    if (m_pressedButtonId == buttonId && enabled) {
        float halfW = (rect.right - rect.left) * 0.5f;
        float halfH = (rect.bottom - rect.top) * 0.5f;
        D2D1_RECT_F insetRect = D2D1::RectF(cx - halfW * 0.96f, cy - halfH * 0.96f + 0.5f, cx + halfW * 0.96f, cy + halfH * 0.96f + 0.5f);
        D2D1_ROUNDED_RECT insetR = D2D1::RoundedRect(insetRect, 5.5f, 5.5f);
        rt->FillRoundedRectangle(insetR, m_d2d.BrushActive);
        iconSize *= 0.96f;
        cy += 0.5f; // optical press down
    } else if (isStateActive) {
        rt->FillRoundedRectangle(rrect, m_d2d.BrushCardSelected);
        rt->DrawRoundedRectangle(rrect, m_d2d.BrushAccent, 1.2f);
    } else if (m_hoveredButtonId == buttonId && enabled) {
        rt->FillRoundedRectangle(rrect, m_d2d.BrushHover);
    }

    ID2D1Brush* brush = isStateActive ? (ID2D1Brush*)m_d2d.BrushAccent :
                        (enabled ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted);

    switch (icon) {
        case ICON_SIDEBAR:        m_d2d.DrawIconSidebar(cx, cy, iconSize, m_showSidebar, brush); break;
        case ICON_CHEVRON_LEFT:   m_d2d.DrawIconChevronLeft(cx, cy, iconSize, brush); break;
        case ICON_CHEVRON_RIGHT:  m_d2d.DrawIconChevronRight(cx, cy, iconSize, brush); break;
        case ICON_ZOOM_OUT:       m_d2d.DrawIconZoomOut(cx, cy, iconSize, brush); break;
        case ICON_ZOOM_IN:        m_d2d.DrawIconZoomIn(cx, cy, iconSize, brush); break;
        case ICON_ZOOM_FIT:       m_d2d.DrawIconFit(cx, cy, iconSize, brush); break;
        case ICON_ROTATE_LEFT:    m_d2d.DrawIconRotateLeft(cx, cy, iconSize, brush); break;
        case ICON_ROTATE_RIGHT:   m_d2d.DrawIconRotateRight(cx, cy, iconSize, brush); break;
        case ICON_PLAY:           m_d2d.DrawIconPlay(cx, cy, iconSize, brush); break;
        case ICON_PAUSE:          m_d2d.DrawIconPause(cx, cy, iconSize, brush); break;
        case ICON_VOLUME:         m_d2d.DrawIconVolume(cx, cy, iconSize, m_media.IsMuted(), brush); break;
        case ICON_FULLSCREEN:     m_d2d.DrawIconFullscreen(cx, cy, iconSize, m_isFullscreen, brush); break;
        case ICON_SKIP_BACK:      m_d2d.DrawIconSkipBack(cx, cy, iconSize, brush); break;
        case ICON_SKIP_FORWARD:   m_d2d.DrawIconSkipForward(cx, cy, iconSize, brush); break;
        case ICON_LOOP:           m_d2d.DrawIconLoop(cx, cy, iconSize, m_isLooping, brush); break;
        case ICON_FILE_PDF:       m_d2d.DrawIconFilePdf(cx, cy, iconSize, brush); break;
        case ICON_FILE_IMAGE:     m_d2d.DrawIconFileImage(cx, cy, iconSize, brush); break;
        case ICON_FILE_VIDEO:     m_d2d.DrawIconFileVideo(cx, cy, iconSize, brush); break;
        case ICON_SEARCH:         m_d2d.DrawIconSearch(cx, cy, iconSize, brush); break;
        case ICON_CROP:           m_d2d.DrawIconCrop(cx, cy, iconSize, brush); break;
        case ICON_INFO:           m_d2d.DrawIconInfo(cx, cy, iconSize, brush); break;
        case ICON_SETTINGS:       m_d2d.DrawIconSettings(cx, cy, iconSize, brush); break;
        case ICON_OUTLINE:        m_d2d.DrawIconOutline(cx, cy, iconSize, brush); break;
        case ICON_COPY:           m_d2d.DrawIconCopy(cx, cy, iconSize, brush); break;
        case ICON_WRAP:           m_d2d.DrawIconWrap(cx, cy, iconSize, m_text.IsWordWrap(), brush); break;
        case ICON_TABLE:          m_d2d.DrawIconTable(cx, cy, iconSize, m_text.IsTableView(), brush); break;
        case ICON_SAVE:           m_d2d.DrawIconSave(cx, cy, iconSize, m_text.IsModified(), brush); break;
        case ICON_UNDO:           m_d2d.DrawIconUndo(cx, cy, iconSize, brush); break;
        case ICON_REDO:           m_d2d.DrawIconRedo(cx, cy, iconSize, brush); break;
        case ICON_CUT:            m_d2d.DrawIconCut(cx, cy, iconSize, brush); break;
        case ICON_PASTE:          m_d2d.DrawIconPaste(cx, cy, iconSize, brush); break;
        case ICON_OPEN_WITH:      m_d2d.DrawIconExternalLink(cx, cy, iconSize, brush); break;
        case ICON_MORE:           m_d2d.DrawIconHamburger(cx, cy, iconSize, brush); break;
        case ICON_FOLDER:         m_d2d.DrawIconFolder(cx, cy, iconSize, brush); break;
    }
}

void AppWindow::DrawTextButton(const D2D1_RECT_F& rect, const WCHAR* label, int buttonId, bool enabled) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(rect, 6.0f, 6.0f);
    D2D1_RECT_F drawRect = rect;

    if (m_pressedButtonId == buttonId && enabled) {
        float halfW = (rect.right - rect.left) * 0.5f;
        float halfH = (rect.bottom - rect.top) * 0.5f;
        float cx = rect.left + halfW;
        float cy = rect.top + halfH;
        D2D1_RECT_F insetRect = D2D1::RectF(cx - halfW * 0.96f, cy - halfH * 0.96f + 0.5f, cx + halfW * 0.96f, cy + halfH * 0.96f + 0.5f);
        D2D1_ROUNDED_RECT insetR = D2D1::RoundedRect(insetRect, 5.5f, 5.5f);
        rt->FillRoundedRectangle(insetR, m_d2d.BrushActive);
        drawRect.top += 0.5f;
        drawRect.bottom += 0.5f;
    } else if (m_hoveredButtonId == buttonId && enabled) {
        rt->FillRoundedRectangle(rrect, m_d2d.BrushHover);
        rt->DrawRoundedRectangle(rrect, m_d2d.BrushBorderSubtle, 1.0f);
    }

    ID2D1Brush* brush = enabled ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted;
    IDWriteTextFormat* font = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
    rt->DrawText(label, (UINT32)wcslen(label), font, drawRect, brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
}

const WCHAR* AppWindow::GetButtonTooltip(int buttonId) const {
    switch (buttonId) {
        case BTN_SIDEBAR: return m_showSidebar ? L"Hide sidebar (S)" : L"Show sidebar (S)";
        case BTN_PREV_PAGE: return (m_docType == DocumentType::Pdf && m_totalPages > 1) ? L"Previous page (←)" : L"Previous file (←)";
        case BTN_NEXT_PAGE: return (m_docType == DocumentType::Pdf && m_totalPages > 1) ? L"Next page (→)" : L"Next file (→)";
        case BTN_ZOOM_OUT: return L"Zoom out (-)";
        case BTN_ZOOM_IN: return L"Zoom in (+)";
        case BTN_ZOOM_FIT: return L"Fit to window (0)";
        case BTN_ZOOM_RESET: return L"Actual size 100% (1)";
        case BTN_ROTATE_L: return L"Rotate left (L)";
        case BTN_ROTATE_R: return L"Rotate right (R)";
        case BTN_PLAY_PAUSE: return m_media.IsPlaying() ? L"Pause (Space)" : L"Play (Space)";
        case BTN_MUTE:
        case BTN_TOOLBAR_MUTE: return m_media.IsMuted() ? L"Unmute (M)" : L"Mute (M)";
        case BTN_FULLSCREEN:
        case BTN_TOOLBAR_FS: return m_isFullscreen ? L"Exit fullscreen (Esc)" : L"Fullscreen (F)";
        case BTN_LOOP:
        case BTN_HUD_LOOP: return m_isLooping ? L"Loop on" : L"Loop off";
        case BTN_HUD_MORE: return L"More actions";
        case BTN_SKIP_BACK: return L"Previous file (←)";
        case BTN_SKIP_FORWARD: return L"Next file (→)";
        case BTN_SEARCH: return L"Search document (Ctrl+F)";
        case BTN_CROP:
            if (m_hasDetectedContentBounds) {
                return m_trimBlackBars ? L"Show black bars (Ctrl+T)" : L"Trim black bars (Ctrl+T)";
            }
            return m_isCropActive ? L"Apply crop (Enter)" : L"Crop image (C)";
        case BTN_INFO: return L"File info (I)";
        case BTN_SIDEBAR_TAB_THUMBS: return L"Thumbnails";
        case BTN_SIDEBAR_TAB_OUTLINE: return L"Contents";
        case BTN_SEARCH_PREV: return L"Previous match (Shift+Enter)";
        case BTN_SEARCH_NEXT: return L"Next match (Enter)";
        case BTN_SEARCH_CLOSE: return L"Close search (Esc)";
        case BTN_INSPECTOR_CLOSE: return L"Close file info (Esc)";
        case BTN_INSPECTOR_COPY: return L"Copy details";
        case BTN_UNSUPPORTED_OPEN: return L"Open file (Enter)";
        case BTN_UNSUPPORTED_REVEAL: return L"Show in folder (Ctrl+Shift+R)";
        case BTN_UNSUPPORTED_COPY: return L"Copy path (Ctrl+C)";
        case BTN_SAVE_FILE: return m_text.IsModified() ? L"Save changes (Ctrl+S)" : L"Saved (Ctrl+S)";
        case BTN_UNDO: return L"Undo (Ctrl+Z)";
        case BTN_REDO: return L"Redo (Ctrl+Y)";
        case BTN_CUT: return L"Cut selection (Ctrl+X)";
        case BTN_COPY_TEXT: return (m_docType == DocumentType::Spreadsheet && m_text.IsTableView()) ? L"Copy table (Ctrl+C)" : (m_text.HasSelection() ? L"Copy selection (Ctrl+C)" : L"Copy line (Ctrl+C)");
        case BTN_PASTE: return L"Paste (Ctrl+V)";
        case BTN_WRAP_TEXT: return m_text.IsWordWrap() ? L"Turn off word wrap (W)" : L"Turn on word wrap (W)";
        case BTN_TABLE_VIEW: return m_text.IsTableView() ? L"Switch to text view (T)" : L"Switch to table view (T)";
        case BTN_OPEN_WITH:
            m_openWithTooltip = L"Open with " + (m_openWithAppName.empty() ? L"default app" : m_openWithAppName) + L" (Enter)";
            return m_openWithTooltip.c_str();
        case BTN_SETTINGS: return L"Settings (Ctrl+,)";
        case BTN_OVERFLOW_MENU: return L"More actions";
        case BTN_LOG_LUT: return m_media.GetLogProfileName(m_media.GetLogTransform());
        default: return nullptr;
    }
}

D2D1_RECT_F AppWindow::GetButtonRect(int buttonId) const {
    switch (buttonId) {
        case BTN_SIDEBAR: return m_btnSidebarRect;
        case BTN_PREV_PAGE: return m_btnPrevPageRect;
        case BTN_NEXT_PAGE: return m_btnNextPageRect;
        case BTN_ZOOM_OUT: return m_btnZoomOutRect;
        case BTN_ZOOM_IN: return m_btnZoomInRect;
        case BTN_ZOOM_FIT: return m_btnZoomFitRect;
        case BTN_ZOOM_RESET: return m_btnZoomResetRect;
        case BTN_ROTATE_L: return m_btnRotateLeftRect;
        case BTN_ROTATE_R: return m_btnRotateRightRect;
        case BTN_PLAY_PAUSE: return m_hudBtnPlayPause;
        case BTN_LOOP: return m_hudBtnLoop;
        case BTN_HUD_LOOP: return m_hudBtnLoop;
        case BTN_LOG_LUT: return m_hudBtnLog;
        case BTN_TOOLBAR_MUTE: return m_hudBtnMute;
        case BTN_HUD_MORE: return m_hudBtnMore;
        case BTN_UPDATE_PRIMARY: return m_updateSheetPrimary;
        case BTN_UPDATE_SECONDARY: return m_updateSheetSecondary;
        case BTN_UPDATE_TERTIARY: return m_updateSheetTertiary;
        case BTN_UPDATE_CLOSE: return m_updateSheetClose;
        case BTN_FULLSCREEN: return m_hudBtnFullscreen;
        case BTN_TOOLBAR_FS: return m_btnToolbarFsRect;
        case BTN_SEARCH: return m_btnSearchRect;
        case BTN_CROP: return m_btnCropRect;
        case BTN_INFO: return m_btnInfoRect;
        case BTN_OPEN_WITH: return m_btnOpenWithRect;
        case BTN_SETTINGS: return m_btnSettingsRect;
        case BTN_SIDEBAR_TAB_THUMBS: return m_tabThumbsRect;
        case BTN_SIDEBAR_TAB_OUTLINE: return m_tabOutlineRect;
        case BTN_SEARCH_PREV: return m_searchPrevBtn;
        case BTN_SEARCH_NEXT: return m_searchNextBtn;
        case BTN_SEARCH_CLOSE: return m_searchCloseBtn;
        case BTN_INSPECTOR_CLOSE: return m_inspectorCloseRect;
        case BTN_INSPECTOR_COPY: return m_inspectorCopyRect;
        case BTN_UNSUPPORTED_OPEN: return m_unsupportedOpenBtnRect;
        case BTN_UNSUPPORTED_REVEAL: return m_unsupportedRevealBtnRect;
        case BTN_UNSUPPORTED_COPY: return m_unsupportedCopyBtnRect;
        case BTN_SAVE_FILE: return m_btnSaveTextRect;
        case BTN_UNDO: return m_btnUndoRect;
        case BTN_REDO: return m_btnRedoRect;
        case BTN_CUT: return m_btnCutTextRect;
        case BTN_COPY_TEXT: return m_btnCopyTextRect;
        case BTN_PASTE: return m_btnPasteTextRect;
        case BTN_WRAP_TEXT: return m_btnWrapTextRect;
        case BTN_TABLE_VIEW: return m_btnTableViewRect;
        case BTN_OVERFLOW_MENU: return m_btnOverflowRect;
        default: return D2D1::RectF(0, 0, 0, 0);
    }
}

bool AppWindow::SaveScreenshot(const std::wstring& outPath) {
    LogTime("SaveScreenshot entered");
    if (!m_d2d.GetRenderTarget()) {
        m_d2d.CreateDeviceResources(m_hwnd);
    }
    m_dockOpacity = 1.0f;
    m_dockTargetOpacity = 1.0f;
    m_guiVisible = true;
    if (m_showUpdateSheet) m_updateSheetAnim = 1.0f;
    if (m_showSettings) m_settingsAnim = 1.0f;
    UpdateLayout();
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return false;

    // Use exact pixel dimensions of the Direct2D render target
    D2D1_SIZE_U pixSize = rt->GetPixelSize();
    int width = (int)pixSize.width;
    int height = (int)pixSize.height;
    if (width <= 0) width = 1240;
    if (height <= 0) height = 820;

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height; // Top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HDC screenDC = GetDC(NULL);
    HDC memDC = CreateCompatibleDC(screenDC);
    HBITMAP hBitmap = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &pBits, NULL, 0);
    HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, hBitmap);

    Render(memDC);

    // Guarantee full opacity across all pixel rows
    if (pBits) {
        DWORD* pPixels = (DWORD*)pBits;
        int total = width * height;
        for (int i = 0; i < total; ++i) {
            pPixels[i] |= 0xFF000000;
        }
    }

    IWICImagingFactory* pWic = m_d2d.GetWICFactory();
    bool saved = false;
    if (pWic) {
        IWICBitmap* wicBmp = nullptr;
        HRESULT hr = pWic->CreateBitmapFromHBITMAP(hBitmap, NULL, WICBitmapUseAlpha, &wicBmp);
        if (FAILED(hr)) {
            char err[64];
            sprintf_s(err, "CreateBitmapFromHBITMAP failed: 0x%08X", (unsigned int)hr);
            LogTime(err);
        }
        if (SUCCEEDED(hr) && wicBmp) {
            IWICStream* stream = nullptr;
            pWic->CreateStream(&stream);
            if (stream) {
                DeleteFileW(outPath.c_str());
                hr = stream->InitializeFromFilename(outPath.c_str(), GENERIC_WRITE);
                if (FAILED(hr)) {
                    char err[64];
                    sprintf_s(err, "InitializeFromFilename failed: 0x%08X", (unsigned int)hr);
                    LogTime(err);
                }
                if (SUCCEEDED(hr)) {
                    IWICBitmapEncoder* encoder = nullptr;
                    pWic->CreateEncoder(GUID_ContainerFormatPng, NULL, &encoder);
                    if (encoder) {
                        encoder->Initialize(stream, WICBitmapEncoderNoCache);
                        IWICBitmapFrameEncode* frame = nullptr;
                        encoder->CreateNewFrame(&frame, NULL);
                        if (frame) {
                            frame->Initialize(NULL);
                            frame->WriteSource(wicBmp, NULL);
                            frame->Commit();
                            frame->Release();
                        }
                        encoder->Commit();
                        encoder->Release();
                        saved = true;
                    }
                }
                stream->Release();
            }
            wicBmp->Release();
        }
    }
    LogTime(saved ? "SaveScreenshot SUCCESS" : "SaveScreenshot FAILED");

    SelectObject(memDC, oldBmp);
    DeleteObject(hBitmap);
    DeleteDC(memDC);
    ReleaseDC(NULL, screenDC);
    return saved;
}

void AppWindow::Render(HDC outHdc) {
    SyncAccessibilityValue();
    if (!m_d2d.GetRenderTarget()) {
        m_d2d.CreateDeviceResources(m_hwnd);
    }
    m_d2d.BeginDraw();
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    D2D1_SIZE_F size = rt->GetSize();

    // 1. Clear background (#101012 Deep Zinc)
    rt->Clear(D2D1::ColorF(0.063f, 0.063f, 0.071f, 1.0f));

    // Calculate regions
    D2D1_RECT_F sidebarRect = D2D1::RectF(0.0f, 0.0f, m_sidebarWidth, size.height);
    D2D1_RECT_F canvasRect = D2D1::RectF(
        (m_showSidebar && m_docType == DocumentType::Pdf) ? m_sidebarWidth : 0.0f,
        0.0f,
        size.width,
        size.height
    );

    // 2. Render Canvas or Empty State or Unsupported State
    if (m_docType == DocumentType::None) {
        RenderEmptyState(canvasRect);
    } else if (m_docType == DocumentType::Unsupported) {
        RenderUnsupportedState(canvasRect);
    } else {
        RenderCanvas(canvasRect);
    }

    // 3. Render Sidebar (if visible)
    if (m_showSidebar && m_docType == DocumentType::Pdf) {
        RenderSidebar(sidebarRect);
    }

    // 4. Render Toolbar on top
    if ((m_docType == DocumentType::Image || m_docType == DocumentType::Pdf ||
         m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet ||
         m_docType == DocumentType::Office || m_docType == DocumentType::OfficeDoc ||
         m_docType == DocumentType::Comic || m_docType == DocumentType::Rtf ||
         m_docType == DocumentType::Markdown ||
         m_docType == DocumentType::Notebook || m_docType == DocumentType::Svg ||
         m_docType == DocumentType::Font || m_docType == DocumentType::Folder ||
         m_docType == DocumentType::Binary || m_docType == DocumentType::Shortcut ||
         m_docType == DocumentType::Certificate) && m_dockOpacity > 0.005f) {
        if (!m_dockLayer) {
            rt->CreateLayer(NULL, &m_dockLayer);
        }
        if (m_dockLayer) {
            rt->PushLayer(
                D2D1::LayerParameters(
                    D2D1::InfiniteRect(),
                    NULL,
                    D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                    D2D1::IdentityMatrix(),
                    m_dockOpacity
                ),
                m_dockLayer
            );
            RenderToolbar(D2D1::RectF(0.0f, 0.0f, size.width, size.height));
            rt->PopLayer();
        } else {
            RenderToolbar(D2D1::RectF(0.0f, 0.0f, size.width, size.height));
        }
    } else {
        m_topDockRect = {};
        m_btnSidebarRect = {};
        m_btnPrevPageRect = {};
        m_btnNextPageRect = {};
        m_btnZoomOutRect = {};
        m_btnZoomResetRect = {};
        m_btnZoomInRect = {};
        m_btnZoomFitRect = {};
        m_btnRotateLeftRect = {};
        m_btnRotateRightRect = {};
        m_btnToolbarPlayPauseRect = {};
        m_btnLoopRect = {};
        m_btnToolbarMuteRect = {};
        m_btnToolbarFsRect = {};
        m_btnSearchRect = {};
        m_btnCropRect = {};
        m_btnInfoRect = {};
        m_btnSaveTextRect = {};
        m_btnUndoRect = {};
        m_btnRedoRect = {};
        m_btnCutTextRect = {};
        m_btnCopyTextRect = {};
        m_btnPasteTextRect = {};
        m_btnWrapTextRect = {};
        m_btnTableViewRect = {};
        m_btnSettingsRect = {};
        m_btnOpenWithRect = {};
        m_btnOverflowRect = {};
        // Only the dock overflow belongs to the dock: a HUD/context menu is
        // anchored elsewhere and must survive the dock being absent.
        if (!m_menuAbove && !m_menuContext) CloseThemedMenu();
    }

    // 5. Render Floating Overlays (Search Bar, Inspector, Settings Modal, and Overflow Menu)
    if (m_showSearch && m_docType == DocumentType::Pdf) {
        RenderSearchBar(canvasRect);
    }
    if (m_showInspector) {
        RenderInspector(canvasRect);
    }
    if (m_showUpdateSheet || m_updateSheetAnim > 0.005f) {
        RenderUpdateSheet(canvasRect);
    }
    if (m_showSettings) {
        RenderSettingsModal(canvasRect);
    }
    if (m_showOverflowMenu) {
        RenderOverflowMenu(canvasRect);
    } else if (m_menuClipActive) {
        ClearMenuChildClip();
    }

    // 6. Render Micro-tooltip if active
    bool isDockBtn = (m_hoveredButtonId >= BTN_SIDEBAR && m_hoveredButtonId <= BTN_TOOLBAR_FS) ||
                     m_hoveredButtonId == BTN_SEARCH || m_hoveredButtonId == BTN_CROP ||
                     m_hoveredButtonId == BTN_INFO || m_hoveredButtonId == BTN_OPEN_WITH ||
                     m_hoveredButtonId == BTN_SETTINGS || m_hoveredButtonId == BTN_OVERFLOW_MENU;

    UpdateTooltipOverlay();

    // 7. Render Toast Notification (always on top of canvas and dock)
    if (m_toastOpacity > 0.01f) {
        RenderToast(canvasRect);
    }

        // In-App Auto-Update Notification: Rendered in D2D surface if popup window is hidden or in screenshots
    if (!m_updateHwnd || !IsWindowVisible(m_updateHwnd)) {
        RenderUpdateBanner(canvasRect);
    }

    if (outHdc) {
        ID2D1GdiInteropRenderTarget* gdiInterop = nullptr;
        if (SUCCEEDED(rt->QueryInterface(__uuidof(ID2D1GdiInteropRenderTarget), (void**)&gdiInterop)) && gdiInterop) {
            HDC hdcD2D = nullptr;
            if (SUCCEEDED(gdiInterop->GetDC(D2D1_DC_INITIALIZE_MODE_COPY, &hdcD2D)) && hdcD2D) {
                // Direct2D GetDC sets a custom mapping mode matching DIPs.
                // Reset to 1:1 physical pixel mapping (MM_TEXT) with identity transform
                // so BitBlt transfers the entire physical buffer without clipping or scaling distortions!
                SetMapMode(hdcD2D, MM_TEXT);
                SetGraphicsMode(hdcD2D, GM_ADVANCED);
                XFORM identity = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };
                SetWorldTransform(hdcD2D, &identity);

                D2D1_SIZE_U pixSize = rt->GetPixelSize();
                BitBlt(outHdc, 0, 0, (int)pixSize.width, (int)pixSize.height, hdcD2D, 0, 0, SRCCOPY);
                gdiInterop->ReleaseDC(nullptr);
            }
            gdiInterop->Release();
        }
    }

    HRESULT hr = m_d2d.EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        SafeRelease(m_dockLayer);
        SafeRelease(m_inspectorLayer);
        SafeRelease(m_searchLayer);
        SafeRelease(m_overflowMenuLayer);
        SafeRelease(m_settingsLayer);
        // Every cached bitmap belonged to the old device; drawing them against the
        // recreated target fails with D2DERR_WRONG_RESOURCE_DOMAIN.
        ReleaseImageBitmap();
        SafeRelease(m_pdfPageBitmap);
        SafeRelease(m_audioAlbumArt);
        SafeRelease(m_audioAlbumBrush);
        SafeRelease(m_officeBitmap);
        SafeRelease(m_unsupportedIconBitmap);
        SafeRelease(m_appLogoBitmap);
        for (auto& item : m_thumbnails) {
            SafeRelease(item.bitmap);
            item.attempted = false;
        }
        if (!m_currentFilePath.empty()) {
            PostMessageW(m_hwnd, WM_APP + 300, 0, 0); // re-open once the stack unwinds
        }
    }
}

void AppWindow::RenderToolbar(const D2D1_RECT_F& rect) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    // Clear hitboxes
    m_topDockRect = {};
    m_btnOverflowRect = {};
    m_btnSidebarRect = {};
    m_btnPrevPageRect = {};
    m_btnNextPageRect = {};
    m_btnZoomOutRect = {};
    m_btnZoomResetRect = {};
    m_btnZoomInRect = {};
    m_btnZoomFitRect = {};
    m_btnRotateLeftRect = {};
    m_btnRotateRightRect = {};
    m_btnToolbarPlayPauseRect = {};
    m_btnLoopRect = {};
    m_btnToolbarMuteRect = {};
    m_btnToolbarFsRect = {};
    m_btnSearchRect = {};
    m_btnCropRect = {};
    m_btnInfoRect = {};
    m_btnSettingsRect = {};
    m_btnSaveTextRect = {};
    m_btnUndoRect = {};
    m_btnRedoRect = {};
    m_btnCutTextRect = {};
    m_btnCopyTextRect = {};
    m_btnPasteTextRect = {};
    m_btnWrapTextRect = {};
    m_btnTableViewRect = {};
    m_btnOpenWithRect = {};

    if (m_docType != DocumentType::Image && m_docType != DocumentType::Pdf &&
        m_docType != DocumentType::Text && m_docType != DocumentType::Spreadsheet &&
        m_docType != DocumentType::Office && m_docType != DocumentType::OfficeDoc &&
        m_docType != DocumentType::Comic && m_docType != DocumentType::Rtf &&
        m_docType != DocumentType::Markdown &&
        m_docType != DocumentType::Notebook && m_docType != DocumentType::Svg &&
        m_docType != DocumentType::Font && m_docType != DocumentType::Folder &&
        m_docType != DocumentType::Binary && m_docType != DocumentType::Shortcut &&
        m_docType != DocumentType::Certificate) return;
    if (m_dockOpacity <= 0.005f) return;

    float totalW = rect.right - rect.left;
    float availLeft = (m_showSidebar && m_docType == DocumentType::Pdf) ? m_sidebarWidth : 0.0f;
    float availW = totalW - availLeft;
    float dockH = 38.0f;
    float dockRadius = dockH / 2.0f; // 19.0f smooth circular pill caps
    float dockY = 12.0f + (1.0f - (std::clamp)(m_dockOpacity, 0.0f, 1.0f)) * -6.0f;
    float btnH = 30.0f;
    float btnY = dockY + (dockH - btnH) / 2.0f;

    float contentW = 0.0f;
    bool showPdfNav = (m_docType == DocumentType::Pdf && m_totalPages > 1);

    // The pill width and the painted button set must agree on one tier, or the
    // buttons spill outside the pill (narrow image windows used to do exactly
    // that: the width chose "standard" at 460px while the paint chose "full"
    // from 420px).
    // One tier decides both the pill width and the painted button set. Each
    // viewer has three widths that match exactly what its three paint paths
    // draw, so a narrow window can never paint icons outside the pill.
    int dockTier = 1;  // 0 compact, 1 standard (overflow menu), 2 full
    float widthFull = 0.0f, widthStandard = 0.0f, widthCompact = 0.0f;
    float thresholdFull = 460.0f, thresholdCompact = 250.0f;

    if (m_docType == DocumentType::Image) {
        widthFull = 415.0f; widthStandard = 200.0f; widthCompact = 126.0f;
        thresholdFull = 460.0f; thresholdCompact = 250.0f;
    } else if (m_docType == DocumentType::Pdf) {
        if (showPdfNav) {
            widthFull = 587.0f; widthStandard = 372.0f; widthCompact = 234.0f;
            thresholdFull = 650.0f; thresholdCompact = 420.0f;
        } else {
            widthFull = 375.0f; widthStandard = 200.0f; widthCompact = 126.0f;
            thresholdFull = 420.0f; thresholdCompact = 250.0f;
        }
    } else if (m_docType == DocumentType::Text) {
        widthFull = 503.0f; widthStandard = 354.0f; widthCompact = 222.0f;
        thresholdFull = 540.0f; thresholdCompact = 390.0f;
    } else if (m_docType == DocumentType::Spreadsheet) {
        widthFull = 473.0f; widthStandard = 354.0f; widthCompact = 222.0f;
        thresholdFull = 520.0f; thresholdCompact = 390.0f;
    } else if (m_docType == DocumentType::Office || m_docType == DocumentType::Svg) {
        widthFull = 381.0f; widthStandard = 200.0f; widthCompact = 126.0f;
        thresholdFull = 430.0f; thresholdCompact = 240.0f;
    } else if (m_docType == DocumentType::Markdown || m_docType == DocumentType::Notebook ||
               m_docType == DocumentType::OfficeDoc || m_docType == DocumentType::Comic ||
               m_docType == DocumentType::Rtf) {
        widthFull = 179.0f; widthStandard = 77.0f; widthCompact = 77.0f;
        thresholdFull = 230.0f; thresholdCompact = 0.0f;
    } else if (m_docType == DocumentType::Font) {
        widthFull = 132.0f; widthStandard = 70.0f; widthCompact = 70.0f;
        thresholdFull = 190.0f; thresholdCompact = 0.0f;
    } else if (m_docType == DocumentType::Folder || m_docType == DocumentType::Binary ||
               m_docType == DocumentType::Shortcut || m_docType == DocumentType::Certificate) {
        // Utility viewers (folder, archive, binary, shortcut, certificate) get the same
        // File info / Open with / Settings / Fullscreen set as every other format.
        widthFull = 149.0f; widthStandard = 79.0f; widthCompact = 79.0f;
        thresholdFull = 200.0f; thresholdCompact = 0.0f;
    }

    if (availW >= thresholdFull) {
        dockTier = 2;
    } else if (availW < thresholdCompact) {
        dockTier = 0;
    } else {
        dockTier = 1;
    }

    const float kDockPaddingX = 8.0f;
    const float kDockMinSpace = 16.0f;
    const float widths[3] = { widthCompact, widthStandard, widthFull };

    // If the window is narrower than the tier budgets, step down instead of
    // painting outside the pill (this is the guard that made the image dock
    // spill its crop/info buttons on a 430px window).
    while (dockTier > 0 && widths[dockTier] + kDockPaddingX * 2.0f > availW - kDockMinSpace) {
        --dockTier;
    }
    contentW = widths[dockTier];

    m_dockTier = dockTier;
    float dockW = contentW + kDockPaddingX * 2.0f;

    // Hard overflow guard: no matter how the tiers chose, the pill can never be wider
    // than the space right of the PDF sidebar minus a small margin on each side.
    if (availW - kDockMinSpace <= kDockMinSpace) {
        m_topDockRect = {};
        m_dockTier = 0;
        return; // Too narrow to host any dock; ShowToast/empty states cover this case.
    }
    if (dockW > availW - kDockMinSpace) dockW = availW - kDockMinSpace;

    float dockX = availLeft + (availW - dockW) / 2.0f;
    if (dockX < availLeft + 8.0f) dockX = availLeft + 8.0f;
    dockX = std::floor(dockX + 0.5f);
    dockY = std::floor(dockY + 0.5f);
    dockW = std::floor(dockW + 0.5f);
    dockH = std::floor(dockH + 0.5f);

    m_topDockRect = D2D1::RectF(dockX, dockY, dockX + dockW, dockY + dockH);

    // 1. Ambient Drop Shadow (Multi-stop smooth falloff)
    D2D1_ROUNDED_RECT rShadow = D2D1::RoundedRect(
        D2D1::RectF(dockX, dockY + 2.5f, dockX + dockW, dockY + dockH + 5.5f),
        dockRadius, dockRadius
    );
    m_d2d.BrushShadowDark->SetOpacity(0.35f);
    rt->FillRoundedRectangle(rShadow, m_d2d.BrushShadowDark);
    m_d2d.BrushShadowDark->SetOpacity(0.40f);

    // 2. Elevated Floating Pill Container (#18181B / 96% opacity dark glass)
    D2D1_ROUNDED_RECT rDock = D2D1::RoundedRect(m_topDockRect, dockRadius, dockRadius);
    m_d2d.BrushToolbar->SetOpacity(0.96f);
    rt->FillRoundedRectangle(rDock, m_d2d.BrushToolbar);
    m_d2d.BrushToolbar->SetOpacity(1.0f);

    // 3. Subtle outer 1px border
    rt->DrawRoundedRectangle(rDock, m_d2d.BrushBorderSubtle, 1.0f);

    // Helper for vertical separator line
    auto drawDivider = [&](float x) {
        rt->DrawLine(
            D2D1::Point2F(x, dockY + 9.0f),
            D2D1::Point2F(x, dockY + dockH - 9.0f),
            m_d2d.BrushBorder, 1.0f
        );
    };

    float curX = dockX + kDockPaddingX;

    // =========================================================================
    // DOCK RENDERING: IMAGE MODE
    // =========================================================================
    if (m_docType == DocumentType::Image) {
        bool isFull = (dockTier == 2);
        bool isCompact = (dockTier == 0);

        if (!isCompact) {
            // Segment 1: Inset Zoom Capsule [ - | 100% | + ]
            float capH = 28.0f;
            float capY = dockY + (dockH - capH) / 2.0f;
            float zoomBtnW = 27.0f;
            float zoomTextW = 50.0f;
            float totalCapW = zoomBtnW + 1.0f + zoomTextW + 1.0f + zoomBtnW; // 106px

            D2D1_RECT_F capRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
            D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(capRect, 6.0f, 6.0f);
            rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
            rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

            // Zoom Out [-]
            m_btnZoomOutRect = D2D1::RectF(curX, capY, curX + zoomBtnW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_OUT) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_OUT) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushHover);
            }
            float minusCx = m_btnZoomOutRect.left + zoomBtnW / 2.0f;
            float minusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_OUT ? 0.5f : 0.0f);
            m_d2d.DrawIconZoomOut(minusCx, minusCy, 14.0f, m_d2d.BrushText);

            float div1X = curX + zoomBtnW;
            rt->DrawLine(D2D1::Point2F(div1X, capY + 4.0f), D2D1::Point2F(div1X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

            // Zoom Percent Readout
            m_btnZoomResetRect = D2D1::RectF(div1X + 1.0f, capY, div1X + 1.0f + zoomTextW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_RESET) {
                rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushHover);
            }
            WCHAR zoomBuf[16];
            swprintf_s(zoomBuf, L"%d%%", (int)(m_zoom * 100.0f + 0.5f));
            IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
            rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

            float div2X = div1X + 1.0f + zoomTextW;
            rt->DrawLine(D2D1::Point2F(div2X, capY + 4.0f), D2D1::Point2F(div2X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

            // Zoom In [+]
            m_btnZoomInRect = D2D1::RectF(div2X + 1.0f, capY, curX + totalCapW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_IN) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_IN) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushHover);
            }
            float plusCx = m_btnZoomInRect.left + zoomBtnW / 2.0f;
            float plusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_IN ? 0.5f : 0.0f);
            m_d2d.DrawIconZoomIn(plusCx, plusCy, 14.0f, m_d2d.BrushText);

            curX += totalCapW;
            drawDivider(curX + 8.0f);
            curX += 17.0f;

            // Fit to Window [ <-> ]
            m_btnZoomFitRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnZoomFitRect, ICON_ZOOM_FIT, BTN_ZOOM_FIT, true);
            curX += 30.0f;

            if (isFull) {
                // Rotation [ ↺  ↻ ]
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnRotateLeftRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnRotateLeftRect, ICON_ROTATE_LEFT, BTN_ROTATE_L, true);
                curX += 32.0f;

                m_btnRotateRightRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnRotateRightRect, ICON_ROTATE_RIGHT, BTN_ROTATE_R, true);
                curX += 30.0f;

                drawDivider(curX + 8.0f);
                curX += 17.0f;

                // Actions [ ⯐ ] [ ⓘ ] [ ↗ ] [ ⚙ ] [ ⛶ ]
                m_btnCropRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnCropRect, ICON_CROP, BTN_CROP, true);
                curX += 34.0f;

                m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
                curX += 34.0f;

                m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
                curX += 34.0f;

                m_btnSettingsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnSettingsRect, ICON_SETTINGS, BTN_SETTINGS, true);
                curX += 34.0f;

                m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
            } else {
                // Responsive Overflow Button [ ☰ ]
                drawDivider(curX + 8.0f);
                curX += 17.0f;
                m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
            }
        } else {
            // Ultra-compact tier (< 320px down to 200px)
            // Inset Zoom Reset Pill [ 100% ]
            float capH = 26.0f;
            float capY = dockY + (dockH - capH) / 2.0f;
            float totalCapW = 46.0f;

            m_btnZoomResetRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
            D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(m_btnZoomResetRect, 6.0f, 6.0f);
            if (m_pressedButtonId == BTN_ZOOM_RESET) {
                rt->FillRoundedRectangle(capR, m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                rt->FillRoundedRectangle(capR, m_d2d.BrushHover);
            } else {
                rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
            }
            rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

            WCHAR zoomBuf[16];
            swprintf_s(zoomBuf, L"%d%%", (int)(m_zoom * 100.0f + 0.5f));
            IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
            rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

            curX += totalCapW;
            drawDivider(curX + 5.5f);
            curX += 12.0f;

            // Fit [ <-> ]
            m_btnZoomFitRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnZoomFitRect, ICON_ZOOM_FIT, BTN_ZOOM_FIT, true);
            curX += 28.0f;

            // Overflow [ ☰ ]
            drawDivider(curX + 5.5f);
            curX += 12.0f;
            m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
        }
    }
        // =========================================================================
    // DOCK RENDERING: PDF MODE
    // =========================================================================
    else if (m_docType == DocumentType::Pdf) {
        bool isFull = (dockTier == 2);
        bool isCompact = (dockTier == 0);

        if (showPdfNav) {
            if (!isCompact) {
                // Sidebar Toggle
                m_btnSidebarRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnSidebarRect, ICON_SIDEBAR, BTN_SIDEBAR, true);
                curX += 30.0f;

                drawDivider(curX + 8.0f);
                curX += 17.0f;

                // Page Nav Capsule: [ ◀  1 / N  ▶ ] (108px)
                float navH = 28.0f;
                float navY = dockY + (dockH - navH) / 2.0f;
                float navBtnW = 26.0f;
                float navTextW = 54.0f;
                float totalNavW = navBtnW + 1.0f + navTextW + 1.0f + navBtnW; // 108px

                D2D1_RECT_F navRect = D2D1::RectF(curX, navY, curX + totalNavW, navY + navH);
                D2D1_ROUNDED_RECT navR = D2D1::RoundedRect(navRect, 6.0f, 6.0f);
                rt->FillRoundedRectangle(navR, m_d2d.BrushCard);
                rt->DrawRoundedRectangle(navR, m_d2d.BrushBorderSubtle, 1.0f);

                // Prev Page [◀]
                m_btnPrevPageRect = D2D1::RectF(curX, navY, curX + navBtnW, navY + navH);
                if (m_pressedButtonId == BTN_PREV_PAGE && m_currentPage > 0) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnPrevPageRect, 5.0f, 5.0f), m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_PREV_PAGE && m_currentPage > 0) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnPrevPageRect, 5.0f, 5.0f), m_d2d.BrushHover);
                }
                float prevCx = m_btnPrevPageRect.left + navBtnW / 2.0f;
                float prevCy = navY + navH / 2.0f + (m_pressedButtonId == BTN_PREV_PAGE ? 0.5f : 0.0f);
                m_d2d.DrawIconChevronLeft(prevCx, prevCy, 14.0f, (m_currentPage > 0) ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted);

                // Divider 1
                float div1X = curX + navBtnW;
                rt->DrawLine(D2D1::Point2F(div1X, navY + 4.0f), D2D1::Point2F(div1X, navY + navH - 4.0f), m_d2d.BrushBorder, 1.0f);

                // Page text readout
                D2D1_RECT_F pageTextRect = D2D1::RectF(div1X + 1.0f, navY, div1X + 1.0f + navTextW, navY + navH);
                WCHAR pageBuf[32];
                swprintf_s(pageBuf, L"%d / %d", m_currentPage + 1, m_totalPages);
                IDWriteTextFormat* fontNav = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
                rt->DrawText(pageBuf, (UINT32)wcslen(pageBuf), fontNav, pageTextRect, m_d2d.BrushText);

                // Divider 2
                float div2X = div1X + 1.0f + navTextW;
                rt->DrawLine(D2D1::Point2F(div2X, navY + 4.0f), D2D1::Point2F(div2X, navY + navH - 4.0f), m_d2d.BrushBorder, 1.0f);

                // Next Page [▶]
                m_btnNextPageRect = D2D1::RectF(div2X + 1.0f, navY, curX + totalNavW, navY + navH);
                if (m_pressedButtonId == BTN_NEXT_PAGE && m_currentPage + 1 < m_totalPages) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnNextPageRect, 5.0f, 5.0f), m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_NEXT_PAGE && m_currentPage + 1 < m_totalPages) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnNextPageRect, 5.0f, 5.0f), m_d2d.BrushHover);
                }
                float nextCx = m_btnNextPageRect.left + navBtnW / 2.0f;
                float nextCy = navY + navH / 2.0f + (m_pressedButtonId == BTN_NEXT_PAGE ? 0.5f : 0.0f);
                m_d2d.DrawIconChevronRight(nextCx, nextCy, 14.0f, (m_currentPage + 1 < m_totalPages) ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted);

                curX += totalNavW;
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                // Inset Zoom Capsule [ - | 100% | + ]
                float capH = 28.0f;
                float capY = dockY + (dockH - capH) / 2.0f;
                float zoomBtnW = 27.0f;
                float zoomTextW = 50.0f;
                float totalCapW = zoomBtnW + 1.0f + zoomTextW + 1.0f + zoomBtnW; // 106px

                D2D1_RECT_F capRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
                D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(capRect, 6.0f, 6.0f);
                rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
                rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

                // Zoom Out [-]
                m_btnZoomOutRect = D2D1::RectF(curX, capY, curX + zoomBtnW, capY + capH);
                if (m_pressedButtonId == BTN_ZOOM_OUT) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_ZOOM_OUT) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushHover);
                }
                float minusCx = m_btnZoomOutRect.left + zoomBtnW / 2.0f;
                float minusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_OUT ? 0.5f : 0.0f);
                m_d2d.DrawIconZoomOut(minusCx, minusCy, 14.0f, m_d2d.BrushText);

                float div1CapX = curX + zoomBtnW;
                rt->DrawLine(D2D1::Point2F(div1CapX, capY + 4.0f), D2D1::Point2F(div1CapX, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

                // Zoom Readout
                m_btnZoomResetRect = D2D1::RectF(div1CapX + 1.0f, capY, div1CapX + 1.0f + zoomTextW, capY + capH);
                if (m_pressedButtonId == BTN_ZOOM_RESET) {
                    rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                    rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushHover);
                }
                WCHAR zoomBuf[16];
                swprintf_s(zoomBuf, L"%d%%", (int)(m_zoom * 100.0f + 0.5f));
                IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
                rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

                float div2CapX = div1CapX + 1.0f + zoomTextW;
                rt->DrawLine(D2D1::Point2F(div2CapX, capY + 4.0f), D2D1::Point2F(div2CapX, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

                // Zoom In [+]
                m_btnZoomInRect = D2D1::RectF(div2CapX + 1.0f, capY, curX + totalCapW, capY + capH);
                if (m_pressedButtonId == BTN_ZOOM_IN) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_ZOOM_IN) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushHover);
                }
                float plusCx = m_btnZoomInRect.left + zoomBtnW / 2.0f;
                float plusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_IN ? 0.5f : 0.0f);
                m_d2d.DrawIconZoomIn(plusCx, plusCy, 14.0f, m_d2d.BrushText);

                curX += totalCapW;
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                // Fit to Window
                m_btnZoomFitRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnZoomFitRect, ICON_ZOOM_FIT, BTN_ZOOM_FIT, true);
                curX += 30.0f;

                if (isFull) {
                    // Rotate Left & Right
                    drawDivider(curX + 8.0f);
                    curX += 17.0f;

                    m_btnRotateLeftRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnRotateLeftRect, ICON_ROTATE_LEFT, BTN_ROTATE_L, true);
                    curX += 32.0f;

                    m_btnRotateRightRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnRotateRightRect, ICON_ROTATE_RIGHT, BTN_ROTATE_R, true);
                    curX += 30.0f;

                    drawDivider(curX + 8.0f);
                    curX += 17.0f;

                    // Search, Info, Open With, Settings, Fullscreen
                    m_btnSearchRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnSearchRect, ICON_SEARCH, BTN_SEARCH, true);
                    curX += 34.0f;

                    m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
                    curX += 34.0f;

                    m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
                    curX += 34.0f;

                    m_btnSettingsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnSettingsRect, ICON_SETTINGS, BTN_SETTINGS, true);
                    curX += 34.0f;

                    m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
                } else {
                    // Overflow Button [ ☰ ]
                    drawDivider(curX + 8.0f);
                    curX += 17.0f;
                    m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
                }
            } else {
                // Ultra-compact tier (< 420px): Sidebar moved to overflow menu!
                float navH = 26.0f;
                float navY = dockY + (dockH - navH) / 2.0f;
                float navBtnW = 23.0f;
                float navTextW = 48.0f;
                float totalNavW = 96.0f;

                D2D1_RECT_F navRect = D2D1::RectF(curX, navY, curX + totalNavW, navY + navH);
                D2D1_ROUNDED_RECT navR = D2D1::RoundedRect(navRect, 6.0f, 6.0f);
                rt->FillRoundedRectangle(navR, m_d2d.BrushCard);
                rt->DrawRoundedRectangle(navR, m_d2d.BrushBorderSubtle, 1.0f);

                // Prev Page [◀]
                m_btnPrevPageRect = D2D1::RectF(curX, navY, curX + navBtnW, navY + navH);
                if (m_pressedButtonId == BTN_PREV_PAGE && m_currentPage > 0) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnPrevPageRect, 5.0f, 5.0f), m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_PREV_PAGE && m_currentPage > 0) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnPrevPageRect, 5.0f, 5.0f), m_d2d.BrushHover);
                }
                float prevCx = m_btnPrevPageRect.left + navBtnW / 2.0f;
                float prevCy = navY + navH / 2.0f + (m_pressedButtonId == BTN_PREV_PAGE ? 0.5f : 0.0f);
                m_d2d.DrawIconChevronLeft(prevCx, prevCy, 14.0f, (m_currentPage > 0) ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted);

                float div1X = curX + navBtnW;
                rt->DrawLine(D2D1::Point2F(div1X, navY + 4.0f), D2D1::Point2F(div1X, navY + navH - 4.0f), m_d2d.BrushBorder, 1.0f);

                // Page text readout
                D2D1_RECT_F pageTextRect = D2D1::RectF(div1X + 1.0f, navY, div1X + 1.0f + navTextW, navY + navH);
                WCHAR pageBuf[32];
                swprintf_s(pageBuf, L"%d/%d", m_currentPage + 1, m_totalPages);
                IDWriteTextFormat* fontNav = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
                rt->DrawText(pageBuf, (UINT32)wcslen(pageBuf), fontNav, pageTextRect, m_d2d.BrushText);

                float div2X = div1X + 1.0f + navTextW;
                rt->DrawLine(D2D1::Point2F(div2X, navY + 4.0f), D2D1::Point2F(div2X, navY + navH - 4.0f), m_d2d.BrushBorder, 1.0f);

                // Next Page [▶]
                m_btnNextPageRect = D2D1::RectF(div2X + 1.0f, navY, curX + totalNavW, navY + navH);
                if (m_pressedButtonId == BTN_NEXT_PAGE && m_currentPage + 1 < m_totalPages) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnNextPageRect, 5.0f, 5.0f), m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_NEXT_PAGE && m_currentPage + 1 < m_totalPages) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnNextPageRect, 5.0f, 5.0f), m_d2d.BrushHover);
                }
                float nextCx = m_btnNextPageRect.left + navBtnW / 2.0f;
                float nextCy = navY + navH / 2.0f + (m_pressedButtonId == BTN_NEXT_PAGE ? 0.5f : 0.0f);
                m_d2d.DrawIconChevronRight(nextCx, nextCy, 14.0f, (m_currentPage + 1 < m_totalPages) ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted);

                curX += totalNavW;
                drawDivider(curX + 5.5f);
                curX += 12.0f;

                // Compact Zoom Pill [ 100% ]
                float capH = 26.0f;
                float capY = dockY + (dockH - capH) / 2.0f;
                float totalCapW = 46.0f;

                m_btnZoomResetRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
                D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(m_btnZoomResetRect, 6.0f, 6.0f);
                if (m_pressedButtonId == BTN_ZOOM_RESET) {
                    rt->FillRoundedRectangle(capR, m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                    rt->FillRoundedRectangle(capR, m_d2d.BrushHover);
                } else {
                    rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
                }
                rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

                WCHAR zoomBuf[16];
                swprintf_s(zoomBuf, L"%d%%", (int)(m_zoom * 100.0f + 0.5f));
                IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
                rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

                curX += totalCapW;
                drawDivider(curX + 5.5f);
                curX += 12.0f;

                // Fit [ <-> ]
                m_btnZoomFitRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
                DrawIconButton(m_btnZoomFitRect, ICON_ZOOM_FIT, BTN_ZOOM_FIT, true);
                curX += 28.0f;

                // Overflow [ ☰ ]
                drawDivider(curX + 5.5f);
                curX += 12.0f;
                m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
                DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
            }
        } else {
            // Single-page PDF (No folder navigation chevrons)
            if (!isCompact) {
                float capH = 28.0f;
                float capY = dockY + (dockH - capH) / 2.0f;
                float zoomBtnW = 27.0f;
                float zoomTextW = 50.0f;
                float totalCapW = zoomBtnW + 1.0f + zoomTextW + 1.0f + zoomBtnW;

                D2D1_RECT_F capRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
                D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(capRect, 6.0f, 6.0f);
                rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
                rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

                m_btnZoomOutRect = D2D1::RectF(curX, capY, curX + zoomBtnW, capY + capH);
                if (m_pressedButtonId == BTN_ZOOM_OUT) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_ZOOM_OUT) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushHover);
                }
                float minusCx = m_btnZoomOutRect.left + zoomBtnW / 2.0f;
                float minusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_OUT ? 0.5f : 0.0f);
                m_d2d.DrawIconZoomOut(minusCx, minusCy, 14.0f, m_d2d.BrushText);

                float div1X = curX + zoomBtnW;
                rt->DrawLine(D2D1::Point2F(div1X, capY + 4.0f), D2D1::Point2F(div1X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

                m_btnZoomResetRect = D2D1::RectF(div1X + 1.0f, capY, div1X + 1.0f + zoomTextW, capY + capH);
                if (m_pressedButtonId == BTN_ZOOM_RESET) {
                    rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                    rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushHover);
                }
                WCHAR zoomBuf[16];
                swprintf_s(zoomBuf, L"%d%%", (int)(m_zoom * 100.0f + 0.5f));
                IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
                rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

                float div2X = div1X + 1.0f + zoomTextW;
                rt->DrawLine(D2D1::Point2F(div2X, capY + 4.0f), D2D1::Point2F(div2X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

                m_btnZoomInRect = D2D1::RectF(div2X + 1.0f, capY, curX + totalCapW, capY + capH);
                if (m_pressedButtonId == BTN_ZOOM_IN) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_ZOOM_IN) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushHover);
                }
                float plusCx = m_btnZoomInRect.left + zoomBtnW / 2.0f;
                float plusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_IN ? 0.5f : 0.0f);
                m_d2d.DrawIconZoomIn(plusCx, plusCy, 14.0f, m_d2d.BrushText);

                curX += totalCapW;
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnZoomFitRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnZoomFitRect, ICON_ZOOM_FIT, BTN_ZOOM_FIT, true);
                curX += 30.0f;

                if (isFull) {
                    drawDivider(curX + 8.0f);
                    curX += 17.0f;

                    m_btnRotateLeftRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnRotateLeftRect, ICON_ROTATE_LEFT, BTN_ROTATE_L, true);
                    curX += 32.0f;

                    m_btnRotateRightRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnRotateRightRect, ICON_ROTATE_RIGHT, BTN_ROTATE_R, true);
                    curX += 30.0f;

                    drawDivider(curX + 8.0f);
                    curX += 17.0f;

                    m_btnSearchRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnSearchRect, ICON_SEARCH, BTN_SEARCH, true);
                    curX += 34.0f;

                    m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
                    curX += 34.0f;

                    m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
                    curX += 34.0f;

                    m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
                } else {
                    drawDivider(curX + 8.0f);
                    curX += 17.0f;
                    m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                    DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
                }
            } else {
                // Compact Single-page PDF
                float capH = 26.0f;
                float capY = dockY + (dockH - capH) / 2.0f;
                float totalCapW = 46.0f;

                m_btnZoomResetRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
                D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(m_btnZoomResetRect, 6.0f, 6.0f);
                if (m_pressedButtonId == BTN_ZOOM_RESET) {
                    rt->FillRoundedRectangle(capR, m_d2d.BrushActive);
                } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                    rt->FillRoundedRectangle(capR, m_d2d.BrushHover);
                } else {
                    rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
                }
                rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

                WCHAR zoomBuf[16];
                swprintf_s(zoomBuf, L"%d%%", (int)(m_zoom * 100.0f + 0.5f));
                IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
                rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

                curX += totalCapW;
                drawDivider(curX + 5.5f);
                curX += 12.0f;

                m_btnZoomFitRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
                DrawIconButton(m_btnZoomFitRect, ICON_ZOOM_FIT, BTN_ZOOM_FIT, true);
                curX += 28.0f;

                drawDivider(curX + 5.5f);
                curX += 12.0f;
                m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
                DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
            }
        }
    }
        // =========================================================================
    // DOCK RENDERING: TEXT & CODE MODE
    // =========================================================================
    else if (m_docType == DocumentType::Text) {
        bool isFull = (dockTier == 2);
        bool isCompact = (dockTier == 0);

        if (!isCompact) {
            // Save, Undo, Redo
            m_btnSaveTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnSaveTextRect, ICON_SAVE, BTN_SAVE_FILE, true);
            curX += 30.0f;

            m_btnUndoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnUndoRect, ICON_UNDO, BTN_UNDO, m_text.CanUndo());
            curX += 30.0f;

            m_btnRedoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnRedoRect, ICON_REDO, BTN_REDO, m_text.CanRedo());
            curX += 30.0f;

            drawDivider(curX + 8.0f);
            curX += 17.0f;

            if (isFull) {
                m_btnCutTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnCutTextRect, ICON_CUT, BTN_CUT, true);
                curX += 30.0f;

                m_btnCopyTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnCopyTextRect, ICON_COPY, BTN_COPY_TEXT, true);
                curX += 30.0f;

                m_btnPasteTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnPasteTextRect, ICON_PASTE, BTN_PASTE, true);
                curX += 30.0f;
            } else {
                m_btnCopyTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnCopyTextRect, ICON_COPY, BTN_COPY_TEXT, true);
                curX += 30.0f;
            }

            drawDivider(curX + 8.0f);
            curX += 17.0f;

            // Inset Font Zoom Capsule [ - | 100% | + ]
            float capH = 28.0f;
            float capY = dockY + (dockH - capH) / 2.0f;
            float zoomBtnW = 27.0f;
            float zoomTextW = 50.0f;
            float totalCapW = zoomBtnW + 1.0f + zoomTextW + 1.0f + zoomBtnW; // 106px

            D2D1_RECT_F capRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
            D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(capRect, 6.0f, 6.0f);
            rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
            rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

            m_btnZoomOutRect = D2D1::RectF(curX, capY, curX + zoomBtnW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_OUT) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_OUT) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushHover);
            }
            float minusCx = m_btnZoomOutRect.left + zoomBtnW / 2.0f;
            float minusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_OUT ? 0.5f : 0.0f);
            m_d2d.DrawIconZoomOut(minusCx, minusCy, 14.0f, m_d2d.BrushText);

            float div1X = curX + zoomBtnW;
            rt->DrawLine(D2D1::Point2F(div1X, capY + 4.0f), D2D1::Point2F(div1X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

            m_btnZoomResetRect = D2D1::RectF(div1X + 1.0f, capY, div1X + 1.0f + zoomTextW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_RESET) {
                rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushHover);
            }
            WCHAR zoomBuf[16];
            swprintf_s(zoomBuf, L"%d%%", (int)(m_text.GetFontSize() / 13.0f * 100.0f + 0.5f));
            IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
            rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

            float div2X = div1X + 1.0f + zoomTextW;
            rt->DrawLine(D2D1::Point2F(div2X, capY + 4.0f), D2D1::Point2F(div2X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

            m_btnZoomInRect = D2D1::RectF(div2X + 1.0f, capY, curX + totalCapW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_IN) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_IN) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushHover);
            }
            float plusCx = m_btnZoomInRect.left + zoomBtnW / 2.0f;
            float plusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_IN ? 0.5f : 0.0f);
            m_d2d.DrawIconZoomIn(plusCx, plusCy, 14.0f, m_d2d.BrushText);

            curX += totalCapW;

            if (isFull) {
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnWrapTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnWrapTextRect, ICON_WRAP, BTN_WRAP_TEXT, true);
                curX += 34.0f;

                m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
                curX += 34.0f;

                m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
                curX += 34.0f;

                m_btnSettingsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnSettingsRect, ICON_SETTINGS, BTN_SETTINGS, true);
                curX += 34.0f;

                m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
            } else {
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnWrapTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnWrapTextRect, ICON_WRAP, BTN_WRAP_TEXT, true);
                curX += 30.0f;

                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
            }
        } else {
            // Compact tier (< 420px)
            m_btnSaveTextRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnSaveTextRect, ICON_SAVE, BTN_SAVE_FILE, true);
            curX += 28.0f;

            m_btnUndoRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnUndoRect, ICON_UNDO, BTN_UNDO, m_text.CanUndo());
            curX += 28.0f;

            m_btnRedoRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnRedoRect, ICON_REDO, BTN_REDO, m_text.CanRedo());
            curX += 28.0f;

            drawDivider(curX + 5.5f);
            curX += 12.0f;

            m_btnCopyTextRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnCopyTextRect, ICON_COPY, BTN_COPY_TEXT, true);
            curX += 28.0f;

            drawDivider(curX + 5.5f);
            curX += 12.0f;

            // Compact Font Zoom Readout [ 100% ]
            float capH = 26.0f;
            float capY = dockY + (dockH - capH) / 2.0f;
            float totalCapW = 46.0f;

            m_btnZoomResetRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
            D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(m_btnZoomResetRect, 6.0f, 6.0f);
            if (m_pressedButtonId == BTN_ZOOM_RESET) {
                rt->FillRoundedRectangle(capR, m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                rt->FillRoundedRectangle(capR, m_d2d.BrushHover);
            } else {
                rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
            }
            rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

            WCHAR zoomBuf[16];
            swprintf_s(zoomBuf, L"%d%%", (int)(m_text.GetFontSize() / 13.0f * 100.0f + 0.5f));
            IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
            rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

            curX += totalCapW;
            drawDivider(curX + 5.5f);
            curX += 12.0f;

            m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
        }
    }
    // =========================================================================
    // DOCK RENDERING: SPREADSHEET MODE
    // =========================================================================
    else if (m_docType == DocumentType::Spreadsheet) {
        bool isFull = (dockTier == 2);
        bool isCompact = (dockTier == 0);

        if (!isCompact) {
            // Save, Undo, Redo
            m_btnSaveTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnSaveTextRect, ICON_SAVE, BTN_SAVE_FILE, true);
            curX += 30.0f;

            m_btnUndoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnUndoRect, ICON_UNDO, BTN_UNDO, m_text.CanUndo());
            curX += 30.0f;

            m_btnRedoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnRedoRect, ICON_REDO, BTN_REDO, m_text.CanRedo());
            curX += 30.0f;

            drawDivider(curX + 8.0f);
            curX += 17.0f;

            m_btnCopyTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnCopyTextRect, ICON_COPY, BTN_COPY_TEXT, true);
            curX += 30.0f;

            if (isFull) {
                m_btnPasteTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnPasteTextRect, ICON_PASTE, BTN_PASTE, true);
                curX += 30.0f;
            }

            drawDivider(curX + 8.0f);
            curX += 17.0f;

            // Inset Font Zoom Capsule
            float capH = 28.0f;
            float capY = dockY + (dockH - capH) / 2.0f;
            float zoomBtnW = 27.0f;
            float zoomTextW = 50.0f;
            float totalCapW = zoomBtnW + 1.0f + zoomTextW + 1.0f + zoomBtnW;

            D2D1_RECT_F capRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
            D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(capRect, 6.0f, 6.0f);
            rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
            rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

            m_btnZoomOutRect = D2D1::RectF(curX, capY, curX + zoomBtnW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_OUT) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_OUT) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushHover);
            }
            float minusCx = m_btnZoomOutRect.left + zoomBtnW / 2.0f;
            float minusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_OUT ? 0.5f : 0.0f);
            m_d2d.DrawIconZoomOut(minusCx, minusCy, 14.0f, m_d2d.BrushText);

            float div1X = curX + zoomBtnW;
            rt->DrawLine(D2D1::Point2F(div1X, capY + 4.0f), D2D1::Point2F(div1X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

            m_btnZoomResetRect = D2D1::RectF(div1X + 1.0f, capY, div1X + 1.0f + zoomTextW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_RESET) {
                rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushHover);
            }
            WCHAR zoomBuf[16];
            swprintf_s(zoomBuf, L"%d%%", (int)(m_text.GetFontSize() / 13.0f * 100.0f + 0.5f));
            IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
            rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

            float div2X = div1X + 1.0f + zoomTextW;
            rt->DrawLine(D2D1::Point2F(div2X, capY + 4.0f), D2D1::Point2F(div2X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

            m_btnZoomInRect = D2D1::RectF(div2X + 1.0f, capY, curX + totalCapW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_IN) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_IN) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushHover);
            }
            float plusCx = m_btnZoomInRect.left + zoomBtnW / 2.0f;
            float plusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_IN ? 0.5f : 0.0f);
            m_d2d.DrawIconZoomIn(plusCx, plusCy, 14.0f, m_d2d.BrushText);

            curX += totalCapW;

            if (isFull) {
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnTableViewRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnTableViewRect, ICON_TABLE, BTN_TABLE_VIEW, true);
                curX += 34.0f;

                m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
                curX += 34.0f;

                m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
                curX += 34.0f;

                m_btnSettingsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnSettingsRect, ICON_SETTINGS, BTN_SETTINGS, true);
                curX += 34.0f;

                m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
            } else {
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnTableViewRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnTableViewRect, ICON_TABLE, BTN_TABLE_VIEW, true);
                curX += 30.0f;

                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
            }
        } else {
            // Compact tier
            m_btnSaveTextRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnSaveTextRect, ICON_SAVE, BTN_SAVE_FILE, true);
            curX += 28.0f;

            m_btnUndoRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnUndoRect, ICON_UNDO, BTN_UNDO, m_text.CanUndo());
            curX += 28.0f;

            m_btnRedoRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnRedoRect, ICON_REDO, BTN_REDO, m_text.CanRedo());
            curX += 28.0f;

            drawDivider(curX + 5.5f);
            curX += 12.0f;

            m_btnCopyTextRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnCopyTextRect, ICON_COPY, BTN_COPY_TEXT, true);
            curX += 28.0f;

            drawDivider(curX + 5.5f);
            curX += 12.0f;

            // Compact Font Zoom Readout
            float capH = 26.0f;
            float capY = dockY + (dockH - capH) / 2.0f;
            float totalCapW = 46.0f;

            m_btnZoomResetRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
            D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(m_btnZoomResetRect, 6.0f, 6.0f);
            if (m_pressedButtonId == BTN_ZOOM_RESET) {
                rt->FillRoundedRectangle(capR, m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                rt->FillRoundedRectangle(capR, m_d2d.BrushHover);
            } else {
                rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
            }
            rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

            WCHAR zoomBuf[16];
            swprintf_s(zoomBuf, L"%d%%", (int)(m_text.GetFontSize() / 13.0f * 100.0f + 0.5f));
            IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
            rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

            curX += totalCapW;
            drawDivider(curX + 5.5f);
            curX += 12.0f;

            m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
        }
    }
    // =========================================================================
    // DOCK RENDERING: OFFICE / PRESENTATION SLIDE MODE
    // =========================================================================
    else if (m_docType == DocumentType::Office || m_docType == DocumentType::Svg) {
        bool isFull = (dockTier == 2);
        bool isCompact = (dockTier == 0);

        if (!isCompact) {
            float capH = 28.0f;
            float capY = dockY + (dockH - capH) / 2.0f;
            float zoomBtnW = 27.0f;
            float zoomTextW = 50.0f;
            float totalCapW = zoomBtnW + 1.0f + zoomTextW + 1.0f + zoomBtnW;

            D2D1_RECT_F capRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
            D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(capRect, 6.0f, 6.0f);
            rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
            rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

            m_btnZoomOutRect = D2D1::RectF(curX, capY, curX + zoomBtnW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_OUT) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_OUT) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomOutRect, 5.0f, 5.0f), m_d2d.BrushHover);
            }
            float minusCx = m_btnZoomOutRect.left + zoomBtnW / 2.0f;
            float minusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_OUT ? 0.5f : 0.0f);
            m_d2d.DrawIconZoomOut(minusCx, minusCy, 14.0f, m_d2d.BrushText);

            float div1X = curX + zoomBtnW;
            rt->DrawLine(D2D1::Point2F(div1X, capY + 4.0f), D2D1::Point2F(div1X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

            m_btnZoomResetRect = D2D1::RectF(div1X + 1.0f, capY, div1X + 1.0f + zoomTextW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_RESET) {
                rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                rt->FillRectangle(m_btnZoomResetRect, m_d2d.BrushHover);
            }
            WCHAR zoomBuf[16];
            swprintf_s(zoomBuf, L"%d%%", (int)(m_zoom * 100.0f + 0.5f));
            IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
            rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

            float div2X = div1X + 1.0f + zoomTextW;
            rt->DrawLine(D2D1::Point2F(div2X, capY + 4.0f), D2D1::Point2F(div2X, capY + capH - 4.0f), m_d2d.BrushBorder, 1.0f);

            m_btnZoomInRect = D2D1::RectF(div2X + 1.0f, capY, curX + totalCapW, capY + capH);
            if (m_pressedButtonId == BTN_ZOOM_IN) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_IN) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(m_btnZoomInRect, 5.0f, 5.0f), m_d2d.BrushHover);
            }
            float plusCx = m_btnZoomInRect.left + zoomBtnW / 2.0f;
            float plusCy = capY + capH / 2.0f + (m_pressedButtonId == BTN_ZOOM_IN ? 0.5f : 0.0f);
            m_d2d.DrawIconZoomIn(plusCx, plusCy, 14.0f, m_d2d.BrushText);

            curX += totalCapW;
            drawDivider(curX + 8.0f);
            curX += 17.0f;

            m_btnZoomFitRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnZoomFitRect, ICON_ZOOM_FIT, BTN_ZOOM_FIT, true);
            curX += 30.0f;

            if (isFull) {
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnRotateLeftRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnRotateLeftRect, ICON_ROTATE_LEFT, BTN_ROTATE_L, true);
                curX += 32.0f;

                m_btnRotateRightRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnRotateRightRect, ICON_ROTATE_RIGHT, BTN_ROTATE_R, true);
                curX += 30.0f;

                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
                curX += 34.0f;

                m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
                curX += 34.0f;

                m_btnSettingsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnSettingsRect, ICON_SETTINGS, BTN_SETTINGS, true);
                curX += 34.0f;

                m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
            } else {
                drawDivider(curX + 8.0f);
                curX += 17.0f;

                m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
                DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
            }
        } else {
            // Compact tier
            float capH = 26.0f;
            float capY = dockY + (dockH - capH) / 2.0f;
            float totalCapW = 46.0f;

            m_btnZoomResetRect = D2D1::RectF(curX, capY, curX + totalCapW, capY + capH);
            D2D1_ROUNDED_RECT capR = D2D1::RoundedRect(m_btnZoomResetRect, 6.0f, 6.0f);
            if (m_pressedButtonId == BTN_ZOOM_RESET) {
                rt->FillRoundedRectangle(capR, m_d2d.BrushActive);
            } else if (m_hoveredButtonId == BTN_ZOOM_RESET) {
                rt->FillRoundedRectangle(capR, m_d2d.BrushHover);
            } else {
                rt->FillRoundedRectangle(capR, m_d2d.BrushCard);
            }
            rt->DrawRoundedRectangle(capR, m_d2d.BrushBorderSubtle, 1.0f);

            WCHAR zoomBuf[16];
            swprintf_s(zoomBuf, L"%d%%", (int)(m_zoom * 100.0f + 0.5f));
            IDWriteTextFormat* fontZoom = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
            rt->DrawText(zoomBuf, (UINT32)wcslen(zoomBuf), fontZoom, m_btnZoomResetRect, m_d2d.BrushText);

            curX += totalCapW;
            drawDivider(curX + 5.5f);
            curX += 12.0f;

            m_btnZoomFitRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnZoomFitRect, ICON_ZOOM_FIT, BTN_ZOOM_FIT, true);
            curX += 28.0f;

            drawDivider(curX + 5.5f);
            curX += 12.0f;
            m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
        }
    }
        // =========================================================================
    // DOCK RENDERING: MARKDOWN & NOTEBOOK MODE
    // =========================================================================
    else if (m_docType == DocumentType::Markdown || m_docType == DocumentType::Notebook ||
             m_docType == DocumentType::OfficeDoc || m_docType == DocumentType::Comic ||
             m_docType == DocumentType::Rtf) {
        bool isFull = (dockTier == 2);

        m_btnCopyTextRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
        DrawIconButton(m_btnCopyTextRect, ICON_COPY, BTN_COPY_TEXT, true);
        curX += 30.0f;

        if (isFull) {
            drawDivider(curX + 8.0f);
            curX += 17.0f;

            m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
            curX += 34.0f;

            m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
            curX += 34.0f;

            m_btnSettingsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnSettingsRect, ICON_SETTINGS, BTN_SETTINGS, true);
            curX += 34.0f;

            m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
        } else {
            drawDivider(curX + 8.0f);
            curX += 17.0f;

            m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
        }
    }
        // =========================================================================
    // DOCK RENDERING: FONT MODE
    // =========================================================================
    else if (m_docType == DocumentType::Font) {
        bool isFull = (dockTier == 2);

        if (isFull) {
            m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
            curX += 34.0f;

            m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
            curX += 34.0f;

            m_btnSettingsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnSettingsRect, ICON_SETTINGS, BTN_SETTINGS, true);
            curX += 34.0f;

            m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
        } else {
            m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
            curX += 30.0f;

            drawDivider(curX + 5.5f);
            curX += 12.0f;

            m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
        }
    }
    // =========================================================================
    // DOCK RENDERING: FOLDER / ARCHIVE / BINARY / SHORTCUT / CERTIFICATE
    // =========================================================================
    else if (m_docType == DocumentType::Folder || m_docType == DocumentType::Binary ||
             m_docType == DocumentType::Shortcut || m_docType == DocumentType::Certificate) {
        bool isFull = (dockTier == 2);

        if (isFull) {
            m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
            curX += 34.0f;

            m_btnOpenWithRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnOpenWithRect, ICON_OPEN_WITH, BTN_OPEN_WITH, true);
            curX += 34.0f;

            drawDivider(curX + 8.0f);
            curX += 17.0f;

            m_btnSettingsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnSettingsRect, ICON_SETTINGS, BTN_SETTINGS, true);
            curX += 34.0f;

            m_btnToolbarFsRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnToolbarFsRect, ICON_FULLSCREEN, BTN_TOOLBAR_FS, true);
        } else {
            m_btnInfoRect = D2D1::RectF(curX, btnY, curX + 30.0f, btnY + btnH);
            DrawIconButton(m_btnInfoRect, ICON_INFO, BTN_INFO, true);
            curX += 30.0f;

            drawDivider(curX + 5.5f);
            curX += 12.0f;

            m_btnOverflowRect = D2D1::RectF(curX, btnY, curX + 28.0f, btnY + btnH);
            DrawIconButton(m_btnOverflowRect, ICON_MORE, BTN_OVERFLOW_MENU, true);
        }
    }

    // Keyboard focus ring: Tab reaches every dock button, Enter presses it.
    if (m_keyboardFocusId != 0 && m_dockOpacity > 0.02f) {
        D2D1_RECT_F focused = GetButtonRect(m_keyboardFocusId);
        if (focused.right > focused.left && focused.bottom > focused.top) {
            D2D1_ROUNDED_RECT ring = D2D1::RoundedRect(
                D2D1::RectF(focused.left - 3.0f, focused.top - 3.0f,
                            focused.right + 3.0f, focused.bottom + 3.0f), 9.0f, 9.0f);
            rt->DrawRoundedRectangle(ring, m_d2d.BrushAccent, 2.0f);
        }
    }

    // Self-check: no painted button may extend past the pill. Reported through
    // WM_APP + 255 so tests assert the real geometry instead of reading pixels.
    float contentRight = 0.0f;
    const D2D1_RECT_F* dockRects[] = {
        &m_btnSidebarRect, &m_btnPrevPageRect, &m_btnNextPageRect, &m_btnZoomOutRect,
        &m_btnZoomResetRect, &m_btnZoomInRect, &m_btnZoomFitRect, &m_btnRotateLeftRect,
        &m_btnRotateRightRect, &m_btnToolbarPlayPauseRect, &m_btnLoopRect, &m_btnToolbarMuteRect,
        &m_btnToolbarFsRect, &m_btnSearchRect, &m_btnCropRect, &m_btnInfoRect, &m_btnSaveTextRect,
        &m_btnUndoRect, &m_btnRedoRect, &m_btnCutTextRect, &m_btnCopyTextRect, &m_btnPasteTextRect,
        &m_btnWrapTextRect, &m_btnTableViewRect, &m_btnSettingsRect, &m_btnOpenWithRect,
        &m_btnOverflowRect
    };
    for (const auto* rect : dockRects) contentRight = (std::max)(contentRight, rect->right);
    const float pillRight = m_topDockRect.right - kDockPaddingX;
    m_dockOverflowPx = (std::max)(0.0f, contentRight - pillRight);
}

std::vector<AppWindow::OverflowMenuItem> AppWindow::GetCurrentOverflowItems() const {
    std::vector<OverflowMenuItem> items;
    std::wstring appName = m_openWithAppName.empty() ? L"default app" : m_openWithAppName;
    if (appName.length() > 18) {
        appName = appName.substr(0, 16) + L"...";
    }
    std::wstring openWithLabel = L"Open with " + appName;

    if (m_docType == DocumentType::Model) {
        items.push_back({ BTN_MODEL_RESET, ICON_ZOOM_FIT, L"Reset view", L"R", false, false, true });
        items.push_back({ BTN_MODEL_WIREFRAME, ICON_CROP, L"Wireframe", L"W", false, m_modelWireframe, true });
        items.push_back({ BTN_MODEL_SMOOTH, ICON_INFO, m_modelSmooth ? L"Smooth shading" : L"Flat shading",
                          L"S", false, m_modelSmooth, true });
        items.push_back({ BTN_MODEL_GRID, ICON_TABLE, L"Ground grid", L"G", false, m_modelGrid, true });
        items.push_back({ BTN_MODEL_STUDIO, ICON_FULLSCREEN, L"Studio background", L"", false, m_modelStudio, true });
        items.push_back({ BTN_MODEL_AUTOROTATE, ICON_ROTATE_RIGHT, L"Auto-rotate", L"A", false,
                          m_modelAutoRotate, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ BTN_UNSUPPORTED_REVEAL, ICON_FOLDER, L"Show in folder", L"Ctrl+Shift+R", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN,
                          m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
        return items;
    }

    if (m_docType == DocumentType::Image) {
        items.push_back({ BTN_ROTATE_L, ICON_ROTATE_LEFT, L"Rotate left", L"L", false, false, true });
        items.push_back({ BTN_ROTATE_R, ICON_ROTATE_RIGHT, L"Rotate right", L"R", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_CROP, ICON_CROP, L"Crop image", L"C", false, false, true });
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN, m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    } else if (m_docType == DocumentType::Pdf) {
        if (m_totalPages > 1) {
            items.push_back({ BTN_SIDEBAR, ICON_SIDEBAR, m_showSidebar ? L"Hide sidebar" : L"Show sidebar", L"S", false, false, true });
        }
        items.push_back({ BTN_SEARCH, ICON_SEARCH, L"Search document", L"Ctrl+F", false, false, true });
        items.push_back({ BTN_ROTATE_L, ICON_ROTATE_LEFT, L"Rotate left", L"L", false, false, true });
        items.push_back({ BTN_ROTATE_R, ICON_ROTATE_RIGHT, L"Rotate right", L"R", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN, m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    } else if (m_docType == DocumentType::Text) {
        items.push_back({ BTN_CUT, ICON_CUT, L"Cut selection", L"Ctrl+X", false, false, m_text.HasSelection() });
        items.push_back({ BTN_COPY_TEXT, ICON_COPY, L"Copy", L"Ctrl+C", false, false, true });
        items.push_back({ BTN_PASTE, ICON_PASTE, L"Paste", L"Ctrl+V", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_WRAP_TEXT, ICON_WRAP, m_text.IsWordWrap() ? L"Turn off word wrap" : L"Turn on word wrap", L"W", false, m_text.IsWordWrap(), true });
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN, m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    } else if (m_docType == DocumentType::Spreadsheet) {
        items.push_back({ BTN_TABLE_VIEW, ICON_TABLE, m_text.IsTableView() ? L"Text view" : L"Table view", L"T", false, m_text.IsTableView(), true });
        items.push_back({ BTN_COPY_TEXT, ICON_COPY, L"Copy table", L"Ctrl+C", false, false, true });
        items.push_back({ BTN_PASTE, ICON_PASTE, L"Paste", L"Ctrl+V", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN, m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    } else if (m_docType == DocumentType::Office || m_docType == DocumentType::Svg ||
               m_docType == DocumentType::OfficeDoc) {
        items.push_back({ BTN_ROTATE_L, ICON_ROTATE_LEFT, L"Rotate left", L"L", false, false, true });
        items.push_back({ BTN_ROTATE_R, ICON_ROTATE_RIGHT, L"Rotate right", L"R", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN, m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    } else if (m_docType == DocumentType::Markdown || m_docType == DocumentType::Notebook ||
               m_docType == DocumentType::OfficeDoc || m_docType == DocumentType::Comic ||
               m_docType == DocumentType::Rtf) {
        items.push_back({ BTN_COPY_TEXT, ICON_COPY, L"Copy all text", L"Ctrl+C", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN, m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    } else if (m_docType == DocumentType::Font) {
        items.push_back({ BTN_INFO, ICON_INFO, L"Font info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN, m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    } else if (m_docType == DocumentType::Folder || m_docType == DocumentType::Binary ||
               m_docType == DocumentType::Shortcut || m_docType == DocumentType::Certificate) {
        bool isArchive = m_folder.IsArchive();
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, openWithLabel, L"Enter", false, false, true });
        items.push_back({ BTN_UNSUPPORTED_REVEAL, ICON_FOLDER, isArchive ? L"Show archive in folder" : L"Show in folder", L"Ctrl+Shift+R", false, false, true });
        items.push_back({ BTN_UNSUPPORTED_COPY, ICON_COPY, L"Copy path", L"Ctrl+C", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false }); // divider
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN, m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    }

    return items;
}

void AppWindow::OpenThemedMenu(std::vector<OverflowMenuItem> items,
                               const D2D1_RECT_F& anchor, bool above, bool context) {
    if (items.empty()) return;
    m_menuItems = std::move(items);
    m_menuAnchor = anchor;
    m_menuAbove = above;
    m_menuContext = context;
    m_showOverflowMenu = true;
    m_overflowMenuAnim = 0.0f;
    m_overflowScrollY = 0.0f;
    m_targetOverflowScrollY = 0.0f;
    m_overflowHoveredIndex = -1;
    m_menuClipRect = {};
    EnsureAnimTimer();
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::CloseThemedMenu() {
    if (!m_showOverflowMenu && !m_menuClipActive) return;
    m_showOverflowMenu = false;
    m_overflowHoveredIndex = -1;
    m_overflowMenuAnim = 0.0f;
    // Restoring the child surface is the part that must never be skipped: a
    // leftover clip leaves a black hole where the menu was.
    ClearMenuChildClip();
    if (m_hwnd) InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ClearMenuChildClip() {
    if (!m_menuClipActive && !m_menuClipVideo && !m_menuClipWeb) return;
    m_menuClipActive = false;
    m_menuClipRect = {};
    m_menuClipChildRect = {};
    // Restore the surfaces that actually carry the hole: the media engine keeps
    // its window for reuse, so looking up "the current video" is not enough.
    if (m_menuClipVideo && IsWindow(m_menuClipVideo)) {
        SetWindowRgn(m_menuClipVideo, nullptr, TRUE);
    }
    if (m_menuClipWeb && IsWindow(m_menuClipWeb)) {
        SetWindowRgn(m_menuClipWeb, nullptr, TRUE);
    }
    m_menuClipVideo = nullptr;
    m_menuClipWeb = nullptr;
}

void AppWindow::UpdateMenuChildClip() {
    if (!m_showOverflowMenu) {
        ClearMenuChildClip();
        return;
    }
    HWND video = (!m_isAudioOnly && m_docType == DocumentType::Media)
                     ? m_media.GetVideoHwnd() : nullptr;
    HWND web = (m_html.IsActive() && m_html.HostWindow()) ? m_html.HostWindow() : nullptr;
    if (!video && !web) {
        ClearMenuChildClip();
        return;
    }
    if (m_overflowMenuRect.right <= m_overflowMenuRect.left) return;

    RECT childNow = {};
    HWND guarded = video ? video : web;
    if (guarded) GetWindowRect(guarded, &childNow);
    const bool childMoved = m_menuClipChildRect.left != childNow.left ||
                            m_menuClipChildRect.top != childNow.top ||
                            m_menuClipChildRect.right != childNow.right ||
                            m_menuClipChildRect.bottom != childNow.bottom;
    if (m_menuClipActive && !childMoved &&
        m_menuClipRect.left == m_overflowMenuRect.left &&
        m_menuClipRect.top == m_overflowMenuRect.top &&
        m_menuClipRect.right == m_overflowMenuRect.right &&
        m_menuClipRect.bottom == m_overflowMenuRect.bottom) {
        return;  // unchanged
    }

    // Menu rect in client pixels, padded for the drop shadow.
    const float pad = 10.0f;
    RECT holePx = {
        (LONG)((m_overflowMenuRect.left - pad) * m_dpiScale),
        (LONG)((m_overflowMenuRect.top - pad) * m_dpiScale),
        (LONG)((m_overflowMenuRect.right + pad) * m_dpiScale),
        (LONG)((m_overflowMenuRect.bottom + pad) * m_dpiScale)
    };

    auto clip = [&](HWND child) {
        RECT rc = {};
        GetClientRect(child, &rc);
        if (rc.right <= 0 || rc.bottom <= 0) return;
        // Client px -> screen -> child client px.
        POINT tl = { holePx.left, holePx.top };
        POINT br = { holePx.right, holePx.bottom };
        ClientToScreen(m_hwnd, &tl);
        ClientToScreen(m_hwnd, &br);
        ScreenToClient(child, &tl);
        ScreenToClient(child, &br);
        RECT hole = { tl.x, tl.y, br.x, br.y };
        if (hole.right <= 0 || hole.bottom <= 0 ||
            hole.left >= rc.right || hole.top >= rc.bottom) {
            SetWindowRgn(child, nullptr, TRUE);  // menu is off the child entirely
            return;
        }
        HRGN full = CreateRectRgn(rc.left, rc.top, rc.right, rc.bottom);
        HRGN cut = CreateRectRgn(hole.left, hole.top, hole.right, hole.bottom);
        if (CombineRgn(full, full, cut, RGN_DIFF) == ERROR) {
            DeleteObject(cut);
            DeleteObject(full);
            return;
        }
        DeleteObject(cut);
        SetWindowRgn(child, full, TRUE);  // window owns the region now
    };

    if (video) clip(video);
    if (web) clip(web);
    m_menuClipVideo = video;
    m_menuClipWeb = web;

    m_menuClipRect = m_overflowMenuRect;
    m_menuClipChildRect = childNow;
    m_menuClipActive = true;
}

std::vector<AppWindow::OverflowMenuItem> AppWindow::GetHudMoreItems() const {
    std::vector<OverflowMenuItem> items;
    std::wstring appName = m_openWithAppName.empty() ? L"default app" : m_openWithAppName;
    if (appName.length() > 18) appName = appName.substr(0, 16) + L"...";

    items.push_back({ BTN_PLAY_PAUSE, m_media.IsPlaying() ? ICON_PAUSE : ICON_PLAY,
                      m_media.IsPlaying() ? L"Pause" : L"Play", L"Space", false, false, true });
    items.push_back({ BTN_HUD_LOOP, ICON_LOOP, m_isLooping ? L"Loop on" : L"Loop off",
                      L"", false, m_isLooping, true });
    items.push_back({ BTN_MUTE, ICON_VOLUME, m_media.IsMuted() ? L"Unmute" : L"Mute",
                      L"M", false, m_media.IsMuted(), true });
    if (!m_isAudioOnly) {
        items.push_back({ BTN_LOG_LUT, ICON_ZOOM_FIT,
                          m_media.IsLogTransformActive() ? L"Rec.709 active" : L"Convert Log to Rec.709",
                          L"C", false, m_media.IsLogTransformActive(), true });
    }
    items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
    items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
    items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, L"Open with " + appName, L"Enter", false, false, true });
    items.push_back({ BTN_UNSUPPORTED_REVEAL, ICON_FOLDER, L"Show in folder", L"Ctrl+Shift+R", false, false, true });
    items.push_back({ BTN_UNSUPPORTED_COPY, ICON_COPY, L"Copy path", L"Ctrl+C", false, false, true });
    items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
    items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
    items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN,
                      m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
    return items;
}

void AppWindow::RenderOverflowMenu(const D2D1_RECT_F& canvasRect) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!m_showOverflowMenu && m_menuClipActive) ClearMenuChildClip();
    if (!rt || (m_overflowMenuAnim <= 0.005f && !m_showOverflowMenu)) {
        m_overflowMenuRect = {};
        return;
    }

    const std::vector<OverflowMenuItem>& items = m_menuItems;
    if (items.empty()) {
        m_overflowMenuRect = {};
        return;
    }

    float itemH = 28.0f;
    float dividerH = 5.0f;
    float padY = 5.0f;
    float menuW = 230.0f;

    // Explicit anchor (HUD / context menu), otherwise the dock overflow button.
    D2D1_RECT_F anchor = m_menuAnchor;
    if (anchor.right <= anchor.left) anchor = m_btnOverflowRect;
    if (anchor.right <= anchor.left) {
        m_overflowMenuRect = {};
        return;
    }

    float totalMenuH = padY * 2.0f;
    for (const auto& it : items) {
        if (it.isDivider) totalMenuH += dividerH;
        else totalMenuH += itemH;
    }
    m_overflowTotalH = totalMenuH;

    float menuX = 0.0f;
    float menuY = 0.0f;
    float renderH = 0.0f;
    bool needsScroll = false;

    if (m_menuContext) {
        // At the cursor: below by default, flipped above when space runs out.
        float spaceBelow = canvasRect.bottom - anchor.top - 8.0f;
        bool openAbove = (totalMenuH > spaceBelow) && (anchor.top - canvasRect.top > 120.0f);
        float space = openAbove ? (anchor.top - canvasRect.top - 8.0f) : spaceBelow;
        renderH = (std::min)(totalMenuH, (std::max)(80.0f, space));
        menuX = std::floor(anchor.left + 0.5f);
        menuY = openAbove ? (anchor.top - 4.0f - renderH) : (anchor.top + 2.0f);
    } else if (m_menuAbove) {
        // HUD: grows upwards, never over the bar.
        float spaceAbove = anchor.top - canvasRect.top - 8.0f;
        renderH = (std::min)(totalMenuH, (std::max)(80.0f, spaceAbove));
        menuX = std::floor(anchor.right - menuW + 0.5f);
        menuY = std::floor(anchor.top - 6.0f - renderH + 0.5f);
    } else {
        // Dock: right-aligned, strictly downwards.
        menuX = std::floor(anchor.right - menuW + 0.5f);
        menuY = std::floor(anchor.bottom + 6.0f + 0.5f);
        float availH = canvasRect.bottom - menuY - 8.0f;
        if (availH < 80.0f) availH = 80.0f;
        renderH = (std::min)(totalMenuH, availH);
    }
    needsScroll = (totalMenuH > renderH);

    float slideY = (1.0f - m_overflowMenuAnim) * (m_menuAbove ? 6.0f : -6.0f);
    menuY = std::floor(menuY + slideY + 0.5f);

    if (menuX + menuW > canvasRect.right - 8.0f) menuX = canvasRect.right - 8.0f - menuW;
    if (menuX < 8.0f) menuX = 8.0f;

    if (!needsScroll) {
        m_overflowScrollY = 0.0f;
        m_targetOverflowScrollY = 0.0f;
    } else {
        float maxScroll = totalMenuH - renderH;
        if (m_overflowScrollY < 0.0f) m_overflowScrollY = 0.0f;
        if (m_overflowScrollY > maxScroll) m_overflowScrollY = maxScroll;
    }

    m_overflowMenuRect = D2D1::RectF(menuX, menuY, menuX + menuW, menuY + renderH);

    bool pushLayer = (m_overflowMenuAnim < 0.995f);
    if (pushLayer) {
        if (!m_overflowMenuLayer) rt->CreateLayer(NULL, &m_overflowMenuLayer);
        if (m_overflowMenuLayer) {
            rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), NULL, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), m_overflowMenuAnim), m_overflowMenuLayer);
        }
    }

    // 1. Ambient drop shadow (multi-pass falloff)
    D2D1_ROUNDED_RECT rShadow = D2D1::RoundedRect(
        D2D1::RectF(menuX, menuY + 2.5f, menuX + menuW, menuY + renderH + 6.0f),
        8.0f, 8.0f
    );
    m_d2d.BrushShadowDark->SetOpacity(0.40f);
    rt->FillRoundedRectangle(rShadow, m_d2d.BrushShadowDark);

    // 2. Acrylic dark glass background (#18181BF8)
    D2D1_ROUNDED_RECT rMenu = D2D1::RoundedRect(m_overflowMenuRect, 8.0f, 8.0f);
    m_d2d.BrushToolbar->SetOpacity(0.97f);
    rt->FillRoundedRectangle(rMenu, m_d2d.BrushToolbar);
    m_d2d.BrushToolbar->SetOpacity(1.0f);

    // 3. Subtle 1px outer border
    rt->DrawRoundedRectangle(rMenu, m_d2d.BrushBorderSubtle, 1.0f);

    // 4. Render Items with Axis Aligned Clip for smooth scrolling
    rt->PushAxisAlignedClip(m_overflowMenuRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    float curY = menuY + padY - m_overflowScrollY;

    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        if (it.isDivider) {
            float lineY = curY + dividerH / 2.0f;
            if (lineY >= menuY && lineY <= menuY + renderH) {
                rt->DrawLine(
                    D2D1::Point2F(menuX + 10.0f, lineY),
                    D2D1::Point2F(menuX + menuW - 10.0f, lineY),
                    m_d2d.BrushBorder, 1.0f
                );
            }
            curY += dividerH;
        } else {
            D2D1_RECT_F itemRect = D2D1::RectF(menuX + 4.0f, curY, menuX + menuW - 4.0f, curY + itemH);

            if (itemRect.bottom >= menuY && itemRect.top <= menuY + renderH) {
                bool isHovered = (m_overflowHoveredIndex == (int)i);
                if (isHovered && it.isEnabled) {
                    D2D1_ROUNDED_RECT rHover = D2D1::RoundedRect(itemRect, 4.0f, 4.0f);
                    rt->FillRoundedRectangle(rHover, m_d2d.BrushHover);
                }

                ID2D1Brush* textBrush = it.isEnabled ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted;

                // Draw Icon at left (center = itemRect.left + 14.0f, curY + itemH / 2.0f)
                float iconCx = itemRect.left + 14.0f;
                float iconCy = curY + itemH / 2.0f;
                DrawMenuIcon(iconCx, iconCy, 14.0f, it.icon, textBrush);

                // Draw Label
                D2D1_RECT_F labelRect = D2D1::RectF(itemRect.left + 32.0f, curY, itemRect.right - 54.0f, curY + itemH);
                rt->DrawText(it.label.c_str(), (UINT32)it.label.length(), m_d2d.FontMenu ? m_d2d.FontMenu : m_d2d.FontCaption, labelRect, textBrush);

                // Draw Shortcut Hint at right
                if (!it.shortcut.empty()) {
                    D2D1_RECT_F scRect = D2D1::RectF(itemRect.right - 52.0f, curY, itemRect.right - 8.0f, curY + itemH);
                    IDWriteTextFormat* scFont = m_d2d.FontCaptionRight ? m_d2d.FontCaptionRight : m_d2d.FontCaption;
                    rt->DrawText(it.shortcut.c_str(), (UINT32)it.shortcut.length(), scFont, scRect, m_d2d.BrushTextMuted);
                }
            }

            curY += itemH;
        }
    }

    rt->PopAxisAlignedClip();

    // 5. Scroll indicator when scrollable
    if (needsScroll) {
        float trackH = renderH - 8.0f;
        float thumbH = (std::max)(18.0f, (renderH / totalMenuH) * trackH);
        float maxScroll = totalMenuH - renderH;
        float scrollPct = (maxScroll > 0.0f) ? (m_overflowScrollY / maxScroll) : 0.0f;
        float thumbY = menuY + 4.0f + scrollPct * (trackH - thumbH);
        D2D1_RECT_F thumbRect = D2D1::RectF(menuX + menuW - 4.5f, thumbY, menuX + menuW - 2.0f, thumbY + thumbH);
        D2D1_ROUNDED_RECT thumbR = D2D1::RoundedRect(thumbRect, 1.5f, 1.5f);
        m_d2d.BrushBorderSubtle->SetOpacity(0.85f);
        rt->FillRoundedRectangle(thumbR, m_d2d.BrushBorderSubtle);
        m_d2d.BrushBorderSubtle->SetOpacity(1.0f);
    }

    if (pushLayer && m_overflowMenuLayer) {
        rt->PopLayer();
    }

    UpdateMenuChildClip();
}

void AppWindow::DrawMenuIcon(float cx, float cy, float size, IconType icon, ID2D1Brush* brush) {
    switch (icon) {
        case ICON_SIDEBAR:        m_d2d.DrawIconSidebar(cx, cy, size, m_showSidebar, brush); break;
        case ICON_CHEVRON_LEFT:   m_d2d.DrawIconChevronLeft(cx, cy, size, brush); break;
        case ICON_CHEVRON_RIGHT:  m_d2d.DrawIconChevronRight(cx, cy, size, brush); break;
        case ICON_ZOOM_OUT:       m_d2d.DrawIconZoomOut(cx, cy, size, brush); break;
        case ICON_ZOOM_IN:        m_d2d.DrawIconZoomIn(cx, cy, size, brush); break;
        case ICON_ZOOM_FIT:       m_d2d.DrawIconFit(cx, cy, size, brush); break;
        case ICON_ROTATE_LEFT:    m_d2d.DrawIconRotateLeft(cx, cy, size, brush); break;
        case ICON_ROTATE_RIGHT:   m_d2d.DrawIconRotateRight(cx, cy, size, brush); break;
        case ICON_FULLSCREEN:     m_d2d.DrawIconFullscreen(cx, cy, size, m_isFullscreen, brush); break;
        case ICON_SEARCH:         m_d2d.DrawIconSearch(cx, cy, size, brush); break;
        case ICON_CROP:           m_d2d.DrawIconCrop(cx, cy, size, brush); break;
        case ICON_INFO:           m_d2d.DrawIconInfo(cx, cy, size, brush); break;
        case ICON_SETTINGS:       m_d2d.DrawIconSettings(cx, cy, size, brush); break;
        case ICON_COPY:           m_d2d.DrawIconCopy(cx, cy, size, brush); break;
        case ICON_WRAP:           m_d2d.DrawIconWrap(cx, cy, size, m_text.IsWordWrap(), brush); break;
        case ICON_TABLE:          m_d2d.DrawIconTable(cx, cy, size, m_text.IsTableView(), brush); break;
        case ICON_SAVE:           m_d2d.DrawIconSave(cx, cy, size, m_text.IsModified(), brush); break;
        case ICON_UNDO:           m_d2d.DrawIconUndo(cx, cy, size, brush); break;
        case ICON_REDO:           m_d2d.DrawIconRedo(cx, cy, size, brush); break;
        case ICON_CUT:            m_d2d.DrawIconCut(cx, cy, size, brush); break;
        case ICON_PASTE:          m_d2d.DrawIconPaste(cx, cy, size, brush); break;
        case ICON_OPEN_WITH:      m_d2d.DrawIconExternalLink(cx, cy, size, brush); break;
        case ICON_MORE:           m_d2d.DrawIconHamburger(cx, cy, size, brush); break;
        case ICON_FOLDER:         m_d2d.DrawIconFolder(cx, cy, size, brush); break;
        default: break;
    }
}

int AppWindow::GetOverflowItemIndexAt(const D2D1_POINT_2F& pt) const {
    if (!m_showOverflowMenu) return -1;
    if (pt.x < m_overflowMenuRect.left || pt.x > m_overflowMenuRect.right ||
        pt.y < m_overflowMenuRect.top || pt.y > m_overflowMenuRect.bottom) {
        return -1;
    }

    const std::vector<OverflowMenuItem>& items = m_menuItems;
    float itemH = 28.0f;
    float dividerH = 5.0f;
    float padY = 5.0f;
    float curY = m_overflowMenuRect.top + padY - m_overflowScrollY;

    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].isDivider) {
            curY += dividerH;
        } else {
            if (pt.y >= curY && pt.y < curY + itemH) {
                return (int)i;
            }
            curY += itemH;
        }
    }
    return -1;
}

void AppWindow::HandleOverflowMenuClick(const D2D1_POINT_2F& pt) {
    int idx = GetOverflowItemIndexAt(pt);
    if (idx >= 0) {
        if (idx < (int)m_menuItems.size() && m_menuItems[idx].isEnabled &&
            !m_menuItems[idx].isDivider) {
            ExecuteOverflowCommand(m_menuItems[idx].id);
        }
    }
}

void AppWindow::ExecuteOverflowCommand(int buttonId) {
    CloseThemedMenu();
    InvalidateRect(m_hwnd, NULL, FALSE);

    switch (buttonId) {
        case BTN_MODEL_RESET:
            ResetModelView();
            break;
        case BTN_MODEL_WIREFRAME:
            m_modelWireframe = !m_modelWireframe;
            ShowToast(m_modelWireframe ? L"Wireframe on" : L"Wireframe off");
            InvalidateModelFrame();
            break;
        case BTN_MODEL_SMOOTH:
            m_modelSmooth = !m_modelSmooth;
            ShowToast(m_modelSmooth ? L"Smooth shading" : L"Flat shading");
            InvalidateModelFrame();
            break;
        case BTN_MODEL_GRID:
            m_modelGrid = !m_modelGrid;
            ShowToast(m_modelGrid ? L"Grid on" : L"Grid off");
            InvalidateModelFrame();
            break;
        case BTN_MODEL_STUDIO:
            m_modelStudio = !m_modelStudio;
            ShowToast(m_modelStudio ? L"Studio background" : L"Transparent background");
            InvalidateModelFrame();
            break;
        case BTN_MODEL_AUTOROTATE:
            m_modelAutoRotate = !m_modelAutoRotate;
            ShowToast(m_modelAutoRotate ? L"Auto-rotate on" : L"Auto-rotate off");
            InvalidateModelFrame();
            break;

        case BTN_SIDEBAR:
            m_showSidebar = !m_showSidebar;
            SavePdfSidebarPref();
            UpdateLayout();
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case BTN_ROTATE_L:
            Rotate(-90);
            break;
        case BTN_ROTATE_R:
            Rotate(90);
            break;
        case BTN_CROP:
            ToggleCrop();
            break;
        case BTN_SEARCH:
            ToggleSearch();
            break;
        case BTN_INFO:
            ToggleInspector();
            break;
        case BTN_OPEN_WITH:
            OpenCurrentFileInDefaultApp();
            break;
        case BTN_UNSUPPORTED_REVEAL: {
            std::wstring params = L"/select,\"" + m_currentFilePath + L"\"";
            ShellExecuteW(NULL, L"open", L"explorer.exe", params.c_str(), NULL, SW_SHOWNORMAL);
            break;
        }
        case BTN_UNSUPPORTED_COPY:
            CopyTextToClipboard(m_hwnd, m_currentFilePath);
            ShowToast(L"Copied file path");
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case BTN_SETTINGS:
            ToggleSettings();
            break;
        case BTN_TOOLBAR_FS:
            ToggleFullscreen();
            break;
        case BTN_CUT:
            if (m_text.Cut(m_hwnd)) {
                UpdateWindowTitle();
                ShowToast(L"Cut to clipboard");
                InvalidateRect(m_hwnd, NULL, FALSE);
            }
            break;
        case BTN_COPY_TEXT:
            if (m_docType == DocumentType::Spreadsheet && m_text.IsTableView()) {
                CopyTextToClipboard(m_hwnd, m_text.GetAllText());
                ShowToast(L"Table copied");
            } else {
                if (m_text.Copy(m_hwnd)) {
                    ShowToast(m_text.HasSelection() ? L"Copied selection" : L"Copied line");
                }
            }
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case BTN_PASTE:
            if (m_text.Paste(m_hwnd)) {
                UpdateWindowTitle();
                ShowToast(L"Pasted");
                InvalidateRect(m_hwnd, NULL, FALSE);
            }
            break;
        case BTN_WRAP_TEXT:
            m_text.ToggleWordWrap();
            ShowToast(m_text.IsWordWrap() ? L"Word wrap on" : L"Word wrap off");
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case BTN_TABLE_VIEW:
            m_text.ToggleTableView();
            ShowToast(m_text.IsTableView() ? L"Table view" : L"Text view");
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case BTN_PLAY_PAUSE:
            WakeAllUiAndCursor();
            m_media.TogglePlayPause();
            EnsureAnimTimer();
            InvalidateRect(m_hwnd, NULL, FALSE);
            if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
            break;
        case BTN_MUTE:
            m_media.ToggleMute();
            InvalidateRect(m_hwnd, NULL, FALSE);
            if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
            break;
        case BTN_HUD_LOOP:
            m_isLooping = !m_isLooping;
            SaveLoopPref();
            InvalidateRect(m_hwnd, NULL, FALSE);
            if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
            break;
        case BTN_LOG_LUT:
            m_media.CycleLogTransform();
            ShowToast(m_media.GetLogTransformStatusText());
            InvalidateRect(m_hwnd, NULL, FALSE);
            if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
            break;
        default:
            if (buttonId >= IDM_CTX_UNDO && buttonId <= IDM_CTX_SIMULATE_UPDATE) {
                ExecuteContextCommand(buttonId);
            }
            break;
    }
}


void AppWindow::RenderSidebar(const D2D1_RECT_F& rect) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();

    // Background & right divider
    rt->FillRectangle(rect, m_d2d.BrushSidebar);
    rt->DrawLine(
        D2D1::Point2F(rect.right, rect.top),
        D2D1::Point2F(rect.right, rect.bottom),
        m_d2d.BrushBorder, 1.0f
    );

    // Segmented tab capsule at top of sidebar
    float tabY = rect.top + 10.0f;
    float tabH = 28.0f;
    float halfW = (rect.right - rect.left - 24.0f) / 2.0f;

    m_tabThumbsRect = D2D1::RectF(rect.left + 12.0f, tabY, rect.left + 12.0f + halfW, tabY + tabH);
    m_tabOutlineRect = D2D1::RectF(rect.left + 12.0f + halfW, tabY, rect.right - 12.0f, tabY + tabH);

    D2D1_ROUNDED_RECT capOuter = D2D1::RoundedRect(D2D1::RectF(rect.left + 12.0f, tabY, rect.right - 12.0f, tabY + tabH), 6.0f, 6.0f);
    rt->FillRoundedRectangle(capOuter, m_d2d.BrushCard);
    rt->DrawRoundedRectangle(capOuter, m_d2d.BrushBorderSubtle, 1.0f);

    if (m_sidebarTab == 0) {
        D2D1_ROUNDED_RECT selTab = D2D1::RoundedRect(m_tabThumbsRect, 5.0f, 5.0f);
        rt->FillRoundedRectangle(selTab, m_d2d.BrushCardSelected);
        rt->DrawRoundedRectangle(selTab, m_d2d.BrushAccent, 1.0f);
    } else {
        D2D1_ROUNDED_RECT selTab = D2D1::RoundedRect(m_tabOutlineRect, 5.0f, 5.0f);
        rt->FillRoundedRectangle(selTab, m_d2d.BrushCardSelected);
        rt->DrawRoundedRectangle(selTab, m_d2d.BrushAccent, 1.0f);
    }

    D2D1_RECT_F t1Text = D2D1::RectF(m_tabThumbsRect.left, tabY + 5.0f, m_tabThumbsRect.right, tabY + tabH);
    rt->DrawText(L"Pages", 5, m_d2d.FontBadge, t1Text, m_sidebarTab == 0 ? (ID2D1Brush*)m_d2d.BrushAccent : (ID2D1Brush*)m_d2d.BrushTextMuted);

    D2D1_RECT_F t2Text = D2D1::RectF(m_tabOutlineRect.left, tabY + 5.0f, m_tabOutlineRect.right, tabY + tabH);
    rt->DrawText(L"Outline", 7, m_d2d.FontBadge, t2Text, m_sidebarTab == 1 ? (ID2D1Brush*)m_d2d.BrushAccent : (ID2D1Brush*)m_d2d.BrushTextMuted);

    // Separator line under tabs
    rt->DrawLine(D2D1::Point2F(rect.left, tabY + tabH + 8.0f), D2D1::Point2F(rect.right, tabY + tabH + 8.0f), m_d2d.BrushBorder, 1.0f);

    if (m_sidebarTab == 0) {
        // Thumbnails container
        float startY = rect.top + 54.0f + m_sidebarScrollY;
        float cardW = rect.right - rect.left - 24.0f;

        for (size_t i = 0; i < m_thumbnails.size(); i++) {
            auto& item = m_thumbnails[i];
            float cardH = 136.0f;
            D2D1_RECT_F cardRect = D2D1::RectF(rect.left + 12.0f, startY, rect.left + 12.0f + cardW, startY + cardH);
            item.rect = cardRect;

            // Clip/skip invisible cards
            if (cardRect.bottom >= rect.top && cardRect.top <= rect.bottom) {
                D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(cardRect, 8.0f, 8.0f);

                bool isSelected = (item.pageIndex == m_currentPage);
                bool isHovered = (m_hoveredThumbnailIndex == (int)i);

                if (isSelected) {
                    rt->FillRoundedRectangle(rrect, m_d2d.BrushCardSelected);
                    rt->DrawRoundedRectangle(rrect, m_d2d.BrushAccent, 1.8f);

                    // Left active indicator pill
                    D2D1_ROUNDED_RECT indPill = D2D1::RoundedRect(
                        D2D1::RectF(cardRect.left - 8.0f, cardRect.top + (cardH - 32.0f) / 2.0f,
                                    cardRect.left - 4.0f, cardRect.top + (cardH + 32.0f) / 2.0f),
                        2.0f, 2.0f
                    );
                    rt->FillRoundedRectangle(indPill, m_d2d.BrushAccent);
                } else if (isHovered) {
                    rt->FillRoundedRectangle(rrect, m_d2d.BrushHover);
                    rt->DrawRoundedRectangle(rrect, m_d2d.BrushBorder, 1.0f);
                } else {
                    rt->FillRoundedRectangle(rrect, m_d2d.BrushCard);
                    rt->DrawRoundedRectangle(rrect, m_d2d.BrushBorderSubtle, 1.0f);
                }

                // Lazy load thumbnail bitmap on demand if visible in viewport!
                if (!item.bitmap && !item.attempted) {
                    item.attempted = true;
                    m_pdf.RenderThumbnail(item.pageIndex, 160.0f, m_d2d.GetRenderTarget(), &item.bitmap);
                }

                // Draw thumbnail bitmap
                if (item.bitmap) {
                    D2D1_SIZE_F bmpSize = item.bitmap->GetSize();
                    if (bmpSize.width <= 0.0f || bmpSize.height <= 0.0f) {
                        SafeRelease(item.bitmap);
                    } else {
                    float bmpAspect = bmpSize.width / bmpSize.height;
                    float thumbMaxW = cardW - 16.0f;
                    float thumbMaxH = cardH - 32.0f;

                    float drawW = thumbMaxW;
                    float drawH = thumbMaxW / bmpAspect;
                    if (drawH > thumbMaxH) {
                        drawH = thumbMaxH;
                        drawW = thumbMaxH * bmpAspect;
                    }

                    float thumbX = cardRect.left + (cardW - drawW) / 2.0f;
                    float thumbY = cardRect.top + (thumbMaxH - drawH) / 2.0f + 6.0f;
                    D2D1_RECT_F thumbRect = D2D1::RectF(thumbX, thumbY, thumbX + drawW, thumbY + drawH);

                    // Subtle shadow behind thumbnail
                    D2D1_RECT_F thumbShadow = D2D1::RectF(thumbRect.left - 1.0f, thumbRect.top, thumbRect.right + 1.0f, thumbRect.bottom + 2.0f);
                    rt->DrawRectangle(thumbShadow, m_d2d.BrushShadowSoft, 1.0f);

                    rt->DrawBitmap(item.bitmap, thumbRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    rt->DrawRectangle(thumbRect, m_d2d.BrushBorderSubtle, 1.0f);
                    }
                }

                // Page label pill badge
                float badgeW = 32.0f;
                float badgeH = 16.0f;
                float badgeX = cardRect.left + (cardW - badgeW) / 2.0f;
                float badgeY = cardRect.bottom - badgeH - 6.0f;
                D2D1_ROUNDED_RECT badgePill = D2D1::RoundedRect(D2D1::RectF(badgeX, badgeY, badgeX + badgeW, badgeY + badgeH), 4.0f, 4.0f);

                if (isSelected) {
                    rt->FillRoundedRectangle(badgePill, m_d2d.BrushAccent);
                    D2D1_RECT_F textR = D2D1::RectF(badgeX, badgeY + 1.0f, badgeX + badgeW, badgeY + badgeH);
                    rt->DrawText(item.label.c_str(), (UINT32)item.label.length(), m_d2d.FontBadge, textR, m_d2d.BrushText);
                } else {
                    rt->FillRoundedRectangle(badgePill, m_d2d.BrushBorderSubtle);
                    D2D1_RECT_F textR = D2D1::RectF(badgeX, badgeY + 1.0f, badgeX + badgeW, badgeY + badgeH);
                    rt->DrawText(item.label.c_str(), (UINT32)item.label.length(), m_d2d.FontBadge, textR, m_d2d.BrushTextMuted);
                }
            } else {
                // Memory optimization: if far offscreen, free bitmap to keep RAM usage minimal
                if (item.bitmap && (cardRect.bottom < rect.top - 600.0f || cardRect.top > rect.bottom + 600.0f)) {
                    SafeRelease(item.bitmap);
                    item.attempted = false; // allow a re-render when scrolled back into view
                }
            }

            startY += cardH + 12.0f;
        }
    } else {
        // Outline / TOC list
        float startY = rect.top + 54.0f + m_outlineScrollY;
        if (m_outline.empty()) {
            D2D1_RECT_F emptyR = D2D1::RectF(rect.left + 16.0f, startY + 20.0f, rect.right - 16.0f, startY + 60.0f);
            const WCHAR* noOutline = L"No outline found in document";
            rt->DrawText(noOutline, (UINT32)wcslen(noOutline), m_d2d.FontCaption, emptyR, m_d2d.BrushTextMuted);
        } else {
            for (size_t i = 0; i < m_outline.size(); i++) {
                const auto& item = m_outline[i];
                float itemH = 28.0f;
                float indent = (std::min)((float)item.level * 12.0f, 48.0f);
                D2D1_RECT_F itemR = D2D1::RectF(rect.left + 10.0f + indent, startY, rect.right - 10.0f, startY + itemH);

                if (itemR.bottom >= rect.top && itemR.top <= rect.bottom) {
                    bool isCur = (item.pageIndex == m_currentPage);
                    D2D1_ROUNDED_RECT rItem = D2D1::RoundedRect(itemR, 4.0f, 4.0f);
                    if (isCur) {
                        rt->FillRoundedRectangle(rItem, m_d2d.BrushCardSelected);
                        rt->DrawRoundedRectangle(rItem, m_d2d.BrushAccent, 1.0f);
                    }

                    // Title
                    D2D1_RECT_F titleR = D2D1::RectF(itemR.left + 6.0f, itemR.top + 5.0f, itemR.right - 34.0f, itemR.bottom);
                    rt->DrawText(item.title.c_str(), (UINT32)item.title.length(), m_d2d.FontCaption, titleR,
                                 isCur ? (ID2D1Brush*)m_d2d.BrushAccent : (ID2D1Brush*)m_d2d.BrushText);

                    // Page number
                    WCHAR pBuf[16];
                    swprintf_s(pBuf, L"%d", item.pageIndex + 1);
                    D2D1_RECT_F pR = D2D1::RectF(itemR.right - 32.0f, itemR.top + 5.0f, itemR.right - 4.0f, itemR.bottom);
                    rt->DrawText(pBuf, (UINT32)wcslen(pBuf), m_d2d.FontBadge, pR, m_d2d.BrushTextMuted);
                }
                startY += itemH + 3.0f;
            }
        }
    }
}

void AppWindow::RenderEmptyState(const D2D1_RECT_F& rect) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    float width = rect.right - rect.left;
    float height = rect.bottom - rect.top;
    float cx = rect.left + width / 2.0f;

    // Load official WinPreview App Logo if not already cached
    if (!m_appLogoBitmap) {
        // Priority 1: High-res 32bpp PNG embedded as RCDATA 102
        HRSRC hRes = FindResourceW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(102), RT_RCDATA);
        if (hRes) {
            HGLOBAL hGlobal = LoadResource(GetModuleHandleW(NULL), hRes);
            if (hGlobal) {
                void* pData = LockResource(hGlobal);
                DWORD resSize = SizeofResource(GetModuleHandleW(NULL), hRes);
                if (pData && resSize > 0) {
                    WicDecoder::LoadImageFromMemory(m_d2d.GetWICFactory(), rt, pData, resSize, &m_appLogoBitmap);
                }
            }
        }
        // Priority 2: Extract from Icon resource 101
        if (!m_appLogoBitmap) {
            HICON hLogo = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(101), IMAGE_ICON, 256, 256, LR_DEFAULTCOLOR);
            if (hLogo) {
                IWICImagingFactory* pWic = m_d2d.GetWICFactory();
                if (pWic) {
                    IWICBitmap* pWicBmp = nullptr;
                    if (SUCCEEDED(pWic->CreateBitmapFromHICON(hLogo, &pWicBmp)) && pWicBmp) {
                        rt->CreateBitmapFromWicBitmap(pWicBmp, &m_appLogoBitmap);
                        pWicBmp->Release();
                    }
                }
                DestroyIcon(hLogo);
            }
        }
    }

    // Zen Editorial Tech Center Layout Calculation
    float totalStackH = 260.0f;
    float startY = rect.top + (height - totalStackH) / 2.0f - 14.0f;
    if (startY < rect.top + 24.0f) startY = rect.top + 24.0f;

    // 1. Sleek Frosted Logo Squircle
    float iconTileSize = 64.0f;
    D2D1_RECT_F iconBox = D2D1::RectF(cx - iconTileSize / 2.0f, startY, cx + iconTileSize / 2.0f, startY + iconTileSize);
    D2D1_ROUNDED_RECT rIconBox = D2D1::RoundedRect(iconBox, 16.0f, 16.0f);
    rt->FillRoundedRectangle(rIconBox, m_d2d.BrushCard);
    rt->DrawRoundedRectangle(rIconBox, m_d2d.BrushBorder, 1.2f);
    if (m_d2d.BrushBorderHighlight) {
        rt->DrawLine(D2D1::Point2F(iconBox.left + 14.0f, iconBox.top), D2D1::Point2F(iconBox.right - 14.0f, iconBox.top), m_d2d.BrushBorderHighlight, 1.0f);
    }

    if (m_appLogoBitmap) {
        float logoSize = 46.0f;
        D2D1_RECT_F logoRect = D2D1::RectF(cx - logoSize / 2.0f, startY + (iconTileSize - logoSize) / 2.0f,
                                          cx + logoSize / 2.0f, startY + (iconTileSize + logoSize) / 2.0f);
        rt->DrawBitmap(m_appLogoBitmap, logoRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    } else {
        m_d2d.DrawIconEye(cx, startY + iconTileSize / 2.0f, 24.0f, m_d2d.BrushAccent);
    }

    // 2. Grand Display Title (28px Bold Zen Editorial Headline)
    float titleY = startY + iconTileSize + 14.0f;
    const WCHAR* title = L"WinPreview";
    D2D1_RECT_F titleRect = D2D1::RectF(rect.left + 16.0f, titleY, rect.right - 16.0f, titleY + 34.0f);
    rt->DrawText(title, (UINT32)wcslen(title), m_d2d.FontDisplayCenter ? m_d2d.FontDisplayCenter : m_d2d.FontHeroCenter, titleRect, m_d2d.BrushText);

    // 3. Monospace Category Subtitle & Botanical Amber Highlight
    float subY = titleY + 34.0f + 4.0f;
    const WCHAR* subtitle = L"PRESS SPACE IN EXPLORER TO PREVIEW ANY FILE";
    D2D1_RECT_F subRect = D2D1::RectF(rect.left + 16.0f, subY, rect.right - 16.0f, subY + 18.0f);
    ID2D1Brush* subBrush = m_d2d.BrushGinkgo ? (ID2D1Brush*)m_d2d.BrushGinkgo : (ID2D1Brush*)m_d2d.BrushTextMuted;
    rt->DrawText(subtitle, (UINT32)wcslen(subtitle), m_d2d.FontUtilityMonoCenter ? m_d2d.FontUtilityMonoCenter : m_d2d.FontCaptionCenter, subRect, subBrush);

    // 4. Central Framed Tech Container (Editorial Tech Card)
    float cardY = subY + 18.0f + 16.0f;
    float cardW = (std::min)(500.0f, width - 40.0f);
    float cardH = 114.0f;
    float cardLeft = std::floor(cx - cardW / 2.0f + 0.5f);
    D2D1_RECT_F centerCard = D2D1::RectF(cardLeft, cardY, cardLeft + cardW, cardY + cardH);
    D2D1_ROUNDED_RECT rCenterCard = D2D1::RoundedRect(centerCard, 14.0f, 14.0f);

    rt->FillRoundedRectangle(rCenterCard, m_d2d.BrushCard);
    rt->DrawRoundedRectangle(rCenterCard, m_d2d.BrushBorder, 1.0f);
    if (m_d2d.BrushBorderHighlight) {
        rt->DrawLine(D2D1::Point2F(centerCard.left + 16.0f, centerCard.top), D2D1::Point2F(centerCard.right - 16.0f, centerCard.top), m_d2d.BrushBorderHighlight, 1.0f);
    }

    // Card Header Row: Section Label + Crimson Status Dot
    float metaY = cardY + 12.0f;
    D2D1_RECT_F metaLabelR = D2D1::RectF(cardLeft + 16.0f, metaY, cardLeft + 220.0f, metaY + 16.0f);
    const WCHAR* metaLabel = L"QUICK START";
    rt->DrawText(metaLabel, (UINT32)wcslen(metaLabel), m_d2d.FontUtilityMono ? m_d2d.FontUtilityMono : m_d2d.FontCaption, metaLabelR, m_d2d.BrushTextDim ? m_d2d.BrushTextDim : m_d2d.BrushTextMuted);

    D2D1_RECT_F statusDotR = D2D1::RectF(centerCard.right - 90.0f, metaY, centerCard.right - 16.0f, metaY + 16.0f);
    const WCHAR* statusReady = L"● READY";
    rt->DrawText(statusReady, (UINT32)wcslen(statusReady), m_d2d.FontUtilityMono ? m_d2d.FontUtilityMono : m_d2d.FontCaption, statusDotR, m_d2d.BrushCrimson ? m_d2d.BrushCrimson : m_d2d.BrushGreen);

    // Editorial Keybind Indicator (Non-interactive clean status badge; single global settings accessed via Ctrl+,)
    float pillY = metaY + 22.0f;
    HotkeyConfig curCfg = ExplorerHook::GetHotkeyConfig();
    std::wstring keybindLabel = (width < 420.0f) ?
        (L"Preview with [ " + curCfg.name + L" ]   •   Settings (Ctrl+,)") :
        (L"Preview with [ " + curCfg.name + L" ]   •   Settings (Ctrl+,)");
    float pillW = cardW - 32.0f;
    float pillH = 34.0f;
    float btnLeft = cardLeft + 16.0f;
    float btnTop = pillY;
    D2D1_RECT_F statusBadgeRect = D2D1::RectF(btnLeft, btnTop, btnLeft + pillW, btnTop + pillH);
    D2D1_ROUNDED_RECT pillR = D2D1::RoundedRect(statusBadgeRect, 8.0f, 8.0f);
    m_emptyStateKeybindBtn = {}; // Non-clickable

    rt->FillRoundedRectangle(pillR, m_d2d.BrushChipBg ? m_d2d.BrushChipBg : m_d2d.BrushCard);
    rt->DrawRoundedRectangle(pillR, m_d2d.BrushChipBorder ? m_d2d.BrushChipBorder : m_d2d.BrushBorderSubtle, 1.0f);
    rt->DrawText(keybindLabel.c_str(), (UINT32)keybindLabel.length(), m_d2d.FontButton, statusBadgeRect, m_d2d.BrushText);

    // Micro prompt inside card
    float cardFootY = pillY + pillH + 6.0f;
    D2D1_RECT_F promptR = D2D1::RectF(cardLeft + 16.0f, cardFootY, centerCard.right - 16.0f, cardFootY + 16.0f);
    const WCHAR* promptText = L"Select a file in Explorer, then press Space  •  Drop files here too";
    rt->DrawText(promptText, (UINT32)wcslen(promptText), m_d2d.FontUtilityMonoCenter ? m_d2d.FontUtilityMonoCenter : m_d2d.FontCaptionCenter, promptR, m_d2d.BrushTextDim ? m_d2d.BrushTextDim : m_d2d.BrushTextMuted);

    // 5. Clean Monospace Utility Keyboard Legend at Bottom
    if (height >= 260.0f) {
        float legendW = 460.0f;
        if (legendW > width - 24.0f) legendW = width - 24.0f;
        float legendH = 30.0f;
        float legendY = rect.bottom - 46.0f;
        D2D1_RECT_F legendRect = D2D1::RectF(cx - legendW / 2.0f, legendY, cx + legendW / 2.0f, legendY + legendH);
        D2D1_ROUNDED_RECT rLegend = D2D1::RoundedRect(legendRect, 8.0f, 8.0f);
        rt->FillRoundedRectangle(rLegend, m_d2d.BrushCard);
        rt->DrawRoundedRectangle(rLegend, m_d2d.BrushBorderSubtle, 1.0f);
        if (m_d2d.BrushBorderHighlight) {
            rt->DrawLine(D2D1::Point2F(legendRect.left + 10.0f, legendRect.top), D2D1::Point2F(legendRect.right - 10.0f, legendRect.top), m_d2d.BrushBorderHighlight, 1.0f);
        }

        const WCHAR* hints = (width < 450.0f) ?
            L"Space  Preview   •   ←/→  Next   •   Esc  Close" :
            L"Space  Preview / Dismiss   •   ←/→  Next File   •   Esc  Close   •   Ctrl+,  Settings";
        rt->DrawText(hints, (UINT32)wcslen(hints), m_d2d.FontUtilityMonoCenter ? m_d2d.FontUtilityMonoCenter : m_d2d.FontCaptionCenter, legendRect, m_d2d.BrushTextMuted);
    }
}

void AppWindow::LoadUnsupportedFileInfo(const std::wstring& filePath) {
    SafeRelease(m_unsupportedIconBitmap);
    m_unsupportedTypeName.clear();
    m_unsupportedSizeStr.clear();
    m_unsupportedDateStr.clear();
    m_unsupportedHexDump.clear();

    // 1. Single-pass Shell Query for File Type and Large Icon (cuts shell latency in half)
    SHFILEINFOW sfi = {};
    if (SHGetFileInfoW(filePath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_TYPENAME | SHGFI_ICON | SHGFI_LARGEICON)) {
        if (sfi.szTypeName[0] != L'\0') {
            m_unsupportedTypeName = sfi.szTypeName;
        }
        if (sfi.hIcon) {
            IWICImagingFactory* pWic = m_d2d.GetWICFactory();
            ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
            if (pWic && rt) {
                IWICBitmap* pWicBmp = nullptr;
                if (SUCCEEDED(pWic->CreateBitmapFromHICON(sfi.hIcon, &pWicBmp)) && pWicBmp) {
                    rt->CreateBitmapFromWicBitmap(pWicBmp, &m_unsupportedIconBitmap);
                    pWicBmp->Release();
                }
            }
            DestroyIcon(sfi.hIcon);
        }
    }

    if (m_unsupportedTypeName.empty()) {
        size_t dot = filePath.find_last_of(L'.');
        if (dot != std::wstring::npos) {
            std::wstring ext = filePath.substr(dot + 1);
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towupper);
            m_unsupportedTypeName = ext + L" File";
        } else {
            m_unsupportedTypeName = L"Binary File";
        }
    }

    // 2. File Size & Clean Date Modified
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad)) {
        ULARGE_INTEGER uli;
        uli.LowPart = fad.nFileSizeLow;
        uli.HighPart = fad.nFileSizeHigh;
        ULONGLONG bytes = uli.QuadPart;

        WCHAR szSize[64];
        if (bytes < 1024) {
            swprintf_s(szSize, L"%llu B", bytes);
        } else if (bytes < 1024 * 1024) {
            swprintf_s(szSize, L"%0.1f KB", (double)bytes / 1024.0);
        } else if (bytes < 1024ULL * 1024ULL * 1024ULL) {
            swprintf_s(szSize, L"%0.2f MB", (double)bytes / (1024.0 * 1024.0));
        } else {
            swprintf_s(szSize, L"%0.2f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
        }
        m_unsupportedSizeStr = szSize;

        FILETIME ftLocal;
        FileTimeToLocalFileTime(&fad.ftLastWriteTime, &ftLocal);
        SYSTEMTIME st;
        FileTimeToSystemTime(&ftLocal, &st);
        WCHAR szDate[64];
        GetDateFormatW(LOCALE_USER_DEFAULT, 0, &st, L"MMM d, yyyy", szDate, 64);
        WCHAR szTime[64];
        GetTimeFormatW(LOCALE_USER_DEFAULT, TIME_NOSECONDS, &st, NULL, szTime, 64);
        m_unsupportedDateStr = std::wstring(szDate) + L", " + szTime;
    }

    // 3. Magic Bytes / Hex Inspector (reads first 32 bytes to provide developer insight).
    //    Only for genuinely unknown files: a recognised format gets its reason line.
    HANDLE hFile = (m_unsupportedKind == UnsupportedKind::None)
                       ? CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL)
                       : INVALID_HANDLE_VALUE;
    if (hFile != INVALID_HANDLE_VALUE) {
        BYTE buffer[32] = {0};
        DWORD bytesRead = 0;
        if (ReadFile(hFile, buffer, sizeof(buffer), &bytesRead, NULL) && bytesRead > 0) {
            std::wstring hexLines;
            for (DWORD offset = 0; offset < bytesRead; offset += 16) {
                DWORD chunk = (bytesRead - offset > 16) ? 16 : (bytesRead - offset);
                WCHAR line[128];
                swprintf_s(line, L"%04X:  ", offset);
                hexLines += line;

                for (DWORD i = 0; i < 16; ++i) {
                    if (i < chunk) {
                        swprintf_s(line, L"%02X ", buffer[offset + i]);
                        hexLines += line;
                    } else {
                        hexLines += L"   ";
                    }
                    if (i == 7) hexLines += L" ";
                }

                hexLines += L" |";
                for (DWORD i = 0; i < chunk; ++i) {
                    BYTE b = buffer[offset + i];
                    hexLines += (b >= 32 && b <= 126) ? (wchar_t)b : L'.';
                }
                hexLines += L"|\n";
            }
            if (!hexLines.empty() && hexLines.back() == L'\n') hexLines.pop_back();
            m_unsupportedHexDump = hexLines;
        }
        CloseHandle(hFile);
    }
}

void AppWindow::RenderUnsupportedState(const D2D1_RECT_F& rect) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    float width = rect.right - rect.left;
    float height = rect.bottom - rect.top;
    float cx = rect.left + width / 2.0f;

    // Total vertical stack:
    // 64 (icon squircle) + 16 (gap) + 26 (name) + 6 (gap) + 18 (meta) + 14 (gap) + 46 (hex/badge) + 18 (gap) + 34 (buttons) = 236px
    float totalStackH = 236.0f + (m_unsupportedDetail.empty() ? 0.0f : 24.0f);
    float startY = rect.top + (height - totalStackH) / 2.0f - 14.0f;
    if (startY < rect.top + 24.0f) startY = rect.top + 24.0f;

    // 1. Sleek Elevated File Icon Squircle (64x64, 16px radius)
    float iconTileSize = 64.0f;
    D2D1_RECT_F iconBox = D2D1::RectF(cx - iconTileSize / 2.0f, startY, cx + iconTileSize / 2.0f, startY + iconTileSize);
    D2D1_ROUNDED_RECT rIconBox = D2D1::RoundedRect(iconBox, 16.0f, 16.0f);
    rt->FillRoundedRectangle(rIconBox, m_d2d.BrushCard);
    rt->DrawRoundedRectangle(rIconBox, m_d2d.BrushBorder, 1.2f);

    if (m_unsupportedIconBitmap) {
        D2D1_SIZE_F bmpSz = m_unsupportedIconBitmap->GetSize();
        float drawW = (std::min)(40.0f, bmpSz.width);
        float drawH = (std::min)(40.0f, bmpSz.height);
        D2D1_RECT_F dstRect = D2D1::RectF(cx - drawW / 2.0f, startY + (iconTileSize - drawH) / 2.0f,
                                          cx + drawW / 2.0f, startY + (iconTileSize + drawH) / 2.0f);
        rt->DrawBitmap(m_unsupportedIconBitmap, dstRect);
    } else {
        m_d2d.DrawIconFileDocument(cx, startY + iconTileSize / 2.0f, 28.0f, m_d2d.BrushAccent);
    }

    // 2. File Name (Large, crisp, semi-bold, centered with ellipsis)
    float nameY = startY + iconTileSize + 16.0f;
    D2D1_RECT_F nameRect = D2D1::RectF(rect.left + 24.0f, nameY, rect.right - 24.0f, nameY + 26.0f);
    rt->DrawText(m_fileName.c_str(), (UINT32)m_fileName.length(), m_d2d.FontTitleCenter ? m_d2d.FontTitleCenter : m_d2d.FontHeroCenter, nameRect, m_d2d.BrushText);

    // 3. Metadata line: [ Type Name ] • [ Size ] • [ Modified Date ]
    std::wstring metaLine;
    if (!m_unsupportedTypeName.empty()) metaLine += m_unsupportedTypeName;
    if (!m_unsupportedSizeStr.empty()) {
        if (!metaLine.empty()) metaLine += L"   •   ";
        metaLine += m_unsupportedSizeStr;
    }
    if (!m_unsupportedDateStr.empty()) {
        if (!metaLine.empty()) metaLine += L"   •   ";
        metaLine += m_unsupportedDateStr;
    }
    float metaY = nameY + 26.0f + 6.0f;
    D2D1_RECT_F metaRect = D2D1::RectF(rect.left + 24.0f, metaY, rect.right - 24.0f, metaY + 18.0f);
    rt->DrawText(metaLine.c_str(), (UINT32)metaLine.length(), m_d2d.FontCaptionCenter ? m_d2d.FontCaptionCenter : m_d2d.FontBodyCenter, metaRect, m_d2d.BrushTextMuted);

    // 4. Developer Magic Bytes Hex Inspector or Format Notice Badge
    float middleY = metaY + 18.0f + 14.0f;
    if (!m_unsupportedHexDump.empty()) {
        float hexW = (std::min)(520.0f, width - 40.0f);
        float hexH = 46.0f;
        D2D1_RECT_F hexBox = D2D1::RectF(cx - hexW / 2.0f, middleY, cx + hexW / 2.0f, middleY + hexH);
        D2D1_ROUNDED_RECT rHex = D2D1::RoundedRect(hexBox, 8.0f, 8.0f);
        rt->FillRoundedRectangle(rHex, m_d2d.BrushCard);
        rt->DrawRoundedRectangle(rHex, m_d2d.BrushBorderSubtle, 1.0f);

        D2D1_RECT_F textR = D2D1::RectF(hexBox.left + 14.0f, hexBox.top + 7.0f, hexBox.right - 14.0f, hexBox.bottom - 4.0f);
        rt->DrawText(m_unsupportedHexDump.c_str(), (UINT32)m_unsupportedHexDump.length(),
                     m_d2d.FontMono ? m_d2d.FontMono : m_d2d.FontCaption, textR, m_d2d.BrushTextMuted);
        middleY += hexH;
    } else {
        // Two honest variants: "not supported yet" vs "needs an additional codec",
        // each with one line of detail. A generic "no preview" hid the difference.
        std::wstring noticeText = L"No preview available for this format";
        ID2D1SolidColorBrush* pillBrush = m_d2d.BrushBorderSubtle;
        ID2D1SolidColorBrush* pillText = m_d2d.BrushTextMuted;
        if (m_unsupportedKind == UnsupportedKind::NotSupportedYet) {
            noticeText = L"Not supported yet";
        } else if (m_unsupportedKind == UnsupportedKind::NeedsCodec) {
            noticeText = L"Needs an additional codec";
            pillBrush = m_d2d.BrushAmber ? m_d2d.BrushAmber : m_d2d.BrushBorderSubtle;
            pillText = m_d2d.BrushText;
        } else if (m_unsupportedKind == UnsupportedKind::PasswordProtected) {
            noticeText = L"Password protected";
            pillBrush = m_d2d.BrushAmber ? m_d2d.BrushAmber : m_d2d.BrushBorderSubtle;
            pillText = m_d2d.BrushText;
        }

        float noticeH = 24.0f;
        float pillW = 40.0f + (float)noticeText.length() * 7.4f;
        D2D1_RECT_F noticeRect = D2D1::RectF(cx - pillW / 2.0f, middleY, cx + pillW / 2.0f, middleY + noticeH);
        D2D1_ROUNDED_RECT rNotice = D2D1::RoundedRect(noticeRect, 12.0f, 12.0f);
        rt->FillRoundedRectangle(rNotice, pillBrush);
        D2D1_RECT_F noticeTextR = D2D1::RectF(noticeRect.left, middleY + 3.0f, noticeRect.right, middleY + noticeH);
        rt->DrawText(noticeText.c_str(), (UINT32)noticeText.length(),
                     m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaptionCenter, noticeTextR, pillText);
        middleY += noticeH;

        if (!m_unsupportedDetail.empty()) {
            D2D1_RECT_F detailRect = D2D1::RectF(rect.left + 32.0f, middleY + 6.0f,
                                                 rect.right - 32.0f, middleY + 24.0f);
            IDWriteTextLayout* detailLayout = nullptr;
            m_d2d.GetDWriteFactory()->CreateTextLayout(m_unsupportedDetail.c_str(),
                (UINT32)m_unsupportedDetail.length(),
                m_d2d.FontCaptionCenter ? m_d2d.FontCaptionCenter : m_d2d.FontBodyCenter,
                detailRect.right - detailRect.left, 18.0f, &detailLayout);
            if (detailLayout) {
                detailLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                detailLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                detailLayout->SetTrimming(&trimming, nullptr);
                rt->DrawTextLayout(D2D1::Point2F(detailRect.left, detailRect.top), detailLayout, m_d2d.BrushTextMuted);
                detailLayout->Release();
            }
            middleY += 24.0f;
        }
    }

    // 5. Action Buttons: "Open File (Enter)", "Show in Folder", "Copy Path (Ctrl+C)"
    float btnW = 140.0f;
    float btnH = 34.0f;
    float btnGap = 10.0f;
    float totalBtnW = btnW * 3.0f + btnGap * 2.0f;
    float btnY = middleY + 18.0f;

    float btnX0 = std::floor(cx - totalBtnW / 2.0f + 0.5f);
    btnY = std::floor(btnY + 0.5f);
    m_unsupportedOpenBtnRect = D2D1::RectF(btnX0, btnY, btnX0 + btnW, btnY + btnH);
    m_unsupportedRevealBtnRect = D2D1::RectF(m_unsupportedOpenBtnRect.right + btnGap, btnY, m_unsupportedOpenBtnRect.right + btnGap + btnW, btnY + btnH);
    m_unsupportedCopyBtnRect = D2D1::RectF(m_unsupportedRevealBtnRect.right + btnGap, btnY, m_unsupportedRevealBtnRect.right + btnGap + btnW, btnY + btnH);

    // Primary: Open File
    D2D1_ROUNDED_RECT rOpenBtn = D2D1::RoundedRect(m_unsupportedOpenBtnRect, 17.0f, 17.0f);
    if (m_pressedButtonId == BTN_UNSUPPORTED_OPEN) {
        float halfW = btnW * 0.5f;
        float halfH = btnH * 0.5f;
        float bcx = m_unsupportedOpenBtnRect.left + halfW;
        float bcy = m_unsupportedOpenBtnRect.top + halfH;
        D2D1_ROUNDED_RECT insetR = D2D1::RoundedRect(D2D1::RectF(bcx - halfW * 0.96f, bcy - halfH * 0.96f + 0.5f, bcx + halfW * 0.96f, bcy + halfH * 0.96f + 0.5f), 16.0f, 16.0f);
        rt->FillRoundedRectangle(insetR, m_d2d.BrushAccent);
    } else if (m_hoveredButtonId == BTN_UNSUPPORTED_OPEN) {
        rt->FillRoundedRectangle(rOpenBtn, m_d2d.BrushAccent);
        rt->DrawRoundedRectangle(rOpenBtn, m_d2d.BrushText, 1.2f);
    } else {
        rt->FillRoundedRectangle(rOpenBtn, m_d2d.BrushAccent);
    }
    const WCHAR* openText = L"Open file";
    rt->DrawText(openText, (UINT32)wcslen(openText), m_d2d.FontButton, m_unsupportedOpenBtnRect, m_d2d.BrushText);

    // Secondary: Show in Folder
    D2D1_ROUNDED_RECT rRevealBtn = D2D1::RoundedRect(m_unsupportedRevealBtnRect, 17.0f, 17.0f);
    if (m_pressedButtonId == BTN_UNSUPPORTED_REVEAL) {
        float halfW = btnW * 0.5f;
        float halfH = btnH * 0.5f;
        float bcx = m_unsupportedRevealBtnRect.left + halfW;
        float bcy = m_unsupportedRevealBtnRect.top + halfH;
        D2D1_ROUNDED_RECT insetR = D2D1::RoundedRect(D2D1::RectF(bcx - halfW * 0.96f, bcy - halfH * 0.96f + 0.5f, bcx + halfW * 0.96f, bcy + halfH * 0.96f + 0.5f), 16.0f, 16.0f);
        rt->FillRoundedRectangle(insetR, m_d2d.BrushActive);
        rt->DrawRoundedRectangle(insetR, m_d2d.BrushAccent, 1.2f);
    } else if (m_hoveredButtonId == BTN_UNSUPPORTED_REVEAL) {
        rt->FillRoundedRectangle(rRevealBtn, m_d2d.BrushHover);
        rt->DrawRoundedRectangle(rRevealBtn, m_d2d.BrushAccent, 1.2f);
    } else {
        rt->FillRoundedRectangle(rRevealBtn, m_d2d.BrushCard);
        rt->DrawRoundedRectangle(rRevealBtn, m_d2d.BrushBorder, 1.0f);
    }
    const WCHAR* revealText = L"Show in folder";
    rt->DrawText(revealText, (UINT32)wcslen(revealText), m_d2d.FontButton, m_unsupportedRevealBtnRect, m_d2d.BrushText);

    // Tertiary: Copy Path
    D2D1_ROUNDED_RECT rCopyBtn = D2D1::RoundedRect(m_unsupportedCopyBtnRect, 17.0f, 17.0f);
    if (m_pressedButtonId == BTN_UNSUPPORTED_COPY) {
        float halfW = btnW * 0.5f;
        float halfH = btnH * 0.5f;
        float bcx = m_unsupportedCopyBtnRect.left + halfW;
        float bcy = m_unsupportedCopyBtnRect.top + halfH;
        D2D1_ROUNDED_RECT insetR = D2D1::RoundedRect(D2D1::RectF(bcx - halfW * 0.96f, bcy - halfH * 0.96f + 0.5f, bcx + halfW * 0.96f, bcy + halfH * 0.96f + 0.5f), 16.0f, 16.0f);
        rt->FillRoundedRectangle(insetR, m_d2d.BrushActive);
        rt->DrawRoundedRectangle(insetR, m_d2d.BrushAccent, 1.2f);
    } else if (m_hoveredButtonId == BTN_UNSUPPORTED_COPY) {
        rt->FillRoundedRectangle(rCopyBtn, m_d2d.BrushHover);
        rt->DrawRoundedRectangle(rCopyBtn, m_d2d.BrushAccent, 1.2f);
    } else {
        rt->FillRoundedRectangle(rCopyBtn, m_d2d.BrushCard);
        rt->DrawRoundedRectangle(rCopyBtn, m_d2d.BrushBorder, 1.0f);
    }
    const WCHAR* copyText = L"Copy path";
    rt->DrawText(copyText, (UINT32)wcslen(copyText), m_d2d.FontButton, m_unsupportedCopyBtnRect, m_d2d.BrushText);

    // 6. Clean bottom shortcuts legend pill
    float legendW = 340.0f;
    float legendH = 26.0f;
    float legendY = rect.bottom - 42.0f;
    D2D1_RECT_F legendRect = D2D1::RectF(cx - legendW / 2.0f, legendY, cx + legendW / 2.0f, legendY + legendH);
    D2D1_ROUNDED_RECT rLegend = D2D1::RoundedRect(legendRect, 13.0f, 13.0f);
    rt->FillRoundedRectangle(rLegend, m_d2d.BrushCard);
    rt->DrawRoundedRectangle(rLegend, m_d2d.BrushBorderSubtle, 1.0f);

    const WCHAR* dismissHint = L"Space  Dismiss   •   Enter  Open   •   Ctrl+C  Copy Path";
    rt->DrawText(dismissHint, (UINT32)wcslen(dismissHint), m_d2d.FontCaptionCenter, legendRect, m_d2d.BrushTextMuted);
}

void AppWindow::ShowToast(const std::wstring& msg) {
    m_toastMessage = msg;
    m_toastOpacity = 1.0f;
    m_toastStartTime = GetTickCount64();
    EnsureAnimTimer();
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::RenderToast(const D2D1_RECT_F& rect) {
    if (m_toastOpacity <= 0.01f || m_toastMessage.empty()) return;
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    ULONGLONG elapsed = GetTickCount64() - m_toastStartTime;

    // Smooth spring ease-out entrance (0..220ms)
    float enterProgress = std::clamp((float)elapsed / 220.0f, 0.0f, 1.0f);
    float easeOut = 1.0f - std::pow(1.0f - enterProgress, 3.0f);
    float slideY = (1.0f - easeOut) * 12.0f;
    float currentAlpha = m_toastOpacity * std::min(1.0f, enterProgress * 1.5f);

    // Dynamic width calculation based on exact message measurement
    float textW = 0.0f;
    IDWriteFactory* dwrite = m_d2d.GetDWriteFactory();
    if (dwrite && m_d2d.FontButton) {
        IDWriteTextLayout* layout = nullptr;
        if (SUCCEEDED(dwrite->CreateTextLayout(m_toastMessage.c_str(), (UINT32)m_toastMessage.length(), m_d2d.FontButton, 2000.0f, 100.0f, &layout))) {
            DWRITE_TEXT_METRICS tm = {};
            layout->GetMetrics(&tm);
            textW = tm.widthIncludingTrailingWhitespace;
            layout->Release();
        }
    }
    if (textW <= 1.0f) {
        textW = (float)m_toastMessage.length() * 8.2f;
    }

    float toastW = std::max(160.0f, textW + 44.0f);
    float toastH = 36.0f;
    float cornerR = toastH / 2.0f;

    float cx = rect.left + (rect.right - rect.left) / 2.0f;
    float bottomMargin = 48.0f;
    if (m_hudHwnd && IsWindowVisible(m_hudHwnd) && m_docType == DocumentType::Media) {
        bottomMargin = (54.0f + 36.0f);
    }

    // The update banner lives at 24dip (pill H 38): when it is on screen, float the
    // toast on top of it instead of letting both bottom-centered pills collide.
    UpdateState updState = m_updater.GetState();
    if (updState == UpdateState::UpdateAvailable ||
        updState == UpdateState::Downloading ||
        updState == UpdateState::Downloaded) {
        bottomMargin += (38.0f + 12.0f);
    }
    float toastY = rect.bottom - bottomMargin + slideY;
    D2D1_RECT_F toastRect = D2D1::RectF(cx - toastW / 2.0f, toastY - toastH / 2.0f, cx + toastW / 2.0f, toastY + toastH / 2.0f);
    D2D1_ROUNDED_RECT rToast = D2D1::RoundedRect(toastRect, cornerR, cornerR);

    // 1. Ambient soft shadow
    D2D1_ROUNDED_RECT rShadowAmbient = D2D1::RoundedRect(
        D2D1::RectF(toastRect.left - 2.0f, toastRect.top + 3.0f, toastRect.right + 2.0f, toastRect.bottom + 9.0f),
        cornerR, cornerR
    );
    m_d2d.BrushShadowDark->SetOpacity(currentAlpha * 0.38f);
    rt->FillRoundedRectangle(rShadowAmbient, m_d2d.BrushShadowDark);

    // 2. Direct edge shadow
    D2D1_ROUNDED_RECT rShadowEdge = D2D1::RoundedRect(
        D2D1::RectF(toastRect.left, toastRect.top + 1.0f, toastRect.right, toastRect.bottom + 3.0f),
        cornerR, cornerR
    );
    m_d2d.BrushShadowDark->SetOpacity(currentAlpha * 0.22f);
    rt->FillRoundedRectangle(rShadowEdge, m_d2d.BrushShadowDark);

    // 3. Frosted Dark Pill Surface (#18181BEB)
    m_d2d.BrushToolbar->SetOpacity(currentAlpha * 0.96f);
    rt->FillRoundedRectangle(rToast, m_d2d.BrushToolbar);

    // 4. Subtle Border
    m_d2d.BrushBorder->SetOpacity(currentAlpha * 0.85f);
    rt->DrawRoundedRectangle(rToast, m_d2d.BrushBorder, 1.0f);

    // 5. Crisp Text
    m_d2d.BrushText->SetOpacity(currentAlpha);
    rt->DrawText(m_toastMessage.c_str(), (UINT32)m_toastMessage.length(), m_d2d.FontButton, toastRect, m_d2d.BrushText);

    // Restore brush opacities to default
    m_d2d.BrushShadowDark->SetOpacity(0.40f);
    m_d2d.BrushToolbar->SetOpacity(1.0f);
    m_d2d.BrushBorder->SetOpacity(1.0f);
    m_d2d.BrushText->SetOpacity(1.0f);
}

// Update checks are user consent-friendly: at most one automatic network call per 2h,
// timestamp persisted in the registry so restarts do not re-trigger it. A dismissed
// remote version is persisted too, so a dismissed release never nags again (but a
// NEWER release does).
static const wchar_t* REG_KEY_SETTINGS_APP = L"Software\\WinPreview\\Settings";
const wchar_t* AppWindow::REG_VAL_LAST_UPDATE_CHECK = L"LastUpdateCheckMs64";
const wchar_t* AppWindow::REG_VAL_DISMISSED_UPDATE = L"DismissedUpdateVersion";

static bool RegReadU64(const wchar_t* valueName, ULONGLONG& outValue) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_KEY_SETTINGS_APP, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = sizeof(ULONGLONG);
    bool ok = RegQueryValueExW(hKey, valueName, NULL, &type, (LPBYTE)&outValue, &size) == ERROR_SUCCESS &&
              type == REG_QWORD && size == sizeof(ULONGLONG);
    RegCloseKey(hKey);
    return ok;
}

static void RegWriteU64(const wchar_t* valueName, ULONGLONG value) {
    HKEY hKey = NULL;
    DWORD dwDisp = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY_SETTINGS_APP, 0, NULL, 0, KEY_WRITE, NULL, &hKey, &dwDisp) != ERROR_SUCCESS) return;
    RegSetValueExW(hKey, valueName, 0, REG_QWORD, (const BYTE*)&value, sizeof(ULONGLONG));
    RegCloseKey(hKey);
}

static bool RegReadString(const wchar_t* valueName, wchar_t* outValue, DWORD cchMax) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_KEY_SETTINGS_APP, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = cchMax * sizeof(wchar_t);
    bool ok = RegQueryValueExW(hKey, valueName, NULL, &type, (LPBYTE)outValue, &size) == ERROR_SUCCESS &&
              type == REG_SZ && size >= sizeof(wchar_t);
    RegCloseKey(hKey);
    if (ok) outValue[(size / sizeof(wchar_t)) - 1] = L'\0';
    return ok;
}

static void RegWriteString(const wchar_t* valueName, const wchar_t* value) {
    HKEY hKey = NULL;
    DWORD dwDisp = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY_SETTINGS_APP, 0, NULL, 0, KEY_WRITE, NULL, &hKey, &dwDisp) != ERROR_SUCCESS) return;
    RegSetValueExW(hKey, valueName, 0, REG_SZ, (const BYTE*)value, (DWORD)((wcslen(value) + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);
}

// ---------------------------------------------------------------------------
// Persisted UI preferences: media loop and the PDF sidebar default. Stored in
// HKCU\Software\WinPreview\Settings next to the update throttle timestamp.
// ---------------------------------------------------------------------------
const wchar_t* AppWindow::REG_VAL_UI_LOOP        = L"UiLoopEnabled64";
const wchar_t* AppWindow::REG_VAL_UI_PDF_SIDEBAR = L"UiPdfSidebarDefault64";

void AppWindow::LoadPersistedUiState() {
    ULONGLONG v = 0;
    if (RegReadU64(REG_VAL_UI_LOOP, v)) {
        m_isLooping = (v != 0);
    }
    if (RegReadU64(REG_VAL_UI_PDF_SIDEBAR, v)) {
        m_pdfSidebarPref = (v != 0);
        m_hasPdfSidebarPref = true;
        m_showSidebar = m_pdfSidebarPref;
    }
    if (RegReadU64(L"CloseOnFocusLoss", v)) {
        m_closeOnFocusLoss = (v != 0);
    }
    if (RegReadU64(L"KeepInMemory", v)) {
        m_keepInMemory = (v != 0);
    }
    if (RegReadU64(L"AutoCheckUpdates", v)) {
        m_autoCheckUpdates = (v != 0);
    }
    if (RegReadU64(L"AutoDownloadUpdates", v)) {
        m_autoDownloadUpdates = (v != 0);
    }
    if (RegReadU64(L"InstallOnClose", v)) {
        m_installOnClose = (v != 0);
    }
    {
        WCHAR channel[32] = {};
        if (RegReadString(L"UpdateChannel", channel, 32) && channel[0]) {
            m_updater.SetChannel(channel);
        }
    }
    if (RegReadU64(L"ArrowKeyNav", v)) {
        m_arrowKeyNavEnabled = (v != 0);
    }
    if (RegReadU64(L"LoopFolderNav", v)) {
        m_loopFolderNav = (v != 0);
    }
    if (RegReadU64(L"AutoPlayMedia", v)) {
        m_autoPlayMedia = (v != 0);
    }
    if (RegReadU64(L"AutoDetectLog", v)) {
        m_autoDetectLog = (v != 0);
    }
    if (RegReadU64(L"ShowFormatBadge", v)) {
        m_showFormatBadge = (v != 0);
    }
    if (RegReadU64(L"RememberWindowSize", v)) {
        m_rememberWindowSize = (v != 0);
    }
    if (RegReadU64(L"CleanShowcase", v)) {
        m_cleanShowcaseMode = (v != 0);
    }
}

void AppWindow::SaveGeneralSettings() {
    RegWriteU64(L"CloseOnFocusLoss", m_closeOnFocusLoss ? 1 : 0);
    RegWriteU64(L"KeepInMemory", m_keepInMemory ? 1 : 0);
    RegWriteU64(L"AutoCheckUpdates", m_autoCheckUpdates ? 1 : 0);
    RegWriteU64(L"AutoDownloadUpdates", m_autoDownloadUpdates ? 1 : 0);
    RegWriteU64(L"InstallOnClose", m_installOnClose ? 1 : 0);
    RegWriteU64(L"ArrowKeyNav", m_arrowKeyNavEnabled ? 1 : 0);
    RegWriteU64(L"LoopFolderNav", m_loopFolderNav ? 1 : 0);
    RegWriteU64(L"AutoPlayMedia", m_autoPlayMedia ? 1 : 0);
    RegWriteU64(L"AutoDetectLog", m_autoDetectLog ? 1 : 0);
    RegWriteU64(L"ShowFormatBadge", m_showFormatBadge ? 1 : 0);
    RegWriteU64(L"RememberWindowSize", m_rememberWindowSize ? 1 : 0);
    RegWriteU64(L"CleanShowcase", m_cleanShowcaseMode ? 1 : 0);
    SaveLoopPref();
}

void AppWindow::SaveLoopPref() {
    RegWriteU64(REG_VAL_UI_LOOP, m_isLooping ? 1 : 0);
}

void AppWindow::SavePdfSidebarPref() {
    // The pref is a PDF-only default; toggles in other doc types don't save it.
    if (m_docType == DocumentType::Pdf) {
        m_pdfSidebarPref = m_showSidebar;
        m_hasPdfSidebarPref = true;
        RegWriteU64(REG_VAL_UI_PDF_SIDEBAR, m_showSidebar ? 1 : 0);
    }
}

void AppWindow::RegWriteUpdateCheckTick() {
    // Persisted as FILETIME (100ns units since 1601): survives reboots, unlike GetTickCount64.
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    RegWriteU64(REG_VAL_LAST_UPDATE_CHECK, ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime);
}

void AppWindow::DismissUpdateNag() {
    // “Don't ask again for THIS release”: the remote version is persisted alongside the
    // throttle; only a newer release re-arms the popup (see WM_UPDATE_UI_RESULT).
    m_updater.Dismiss();
    RegWriteString(REG_VAL_DISMISSED_UPDATE, m_updater.GetUpdateInfo().remoteVersion.c_str());
}

bool AppWindow::ShouldAutoCheckForUpdates() {
    // Automation, CI and screen recordings drive the UI with synthetic input;
    // a background check that lands mid-run pops a sheet, steals focus and
    // pins the chrome, which reads as a flaky fade. Opt out via the environment.
    WCHAR noCheck[8] = {};
    if (GetEnvironmentVariableW(L"WINPREVIEW_NO_UPDATE_CHECK", noCheck, 8) > 0 &&
        noCheck[0] != L'0') {
        return false;
    }
    if (!m_autoCheckUpdates) return false;
    ULONGLONG lastCheckFileTime = 0;
    if (RegReadU64(REG_VAL_LAST_UPDATE_CHECK, lastCheckFileTime)) {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        ULONGLONG nowFileTime = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
        // 2h in 100ns FILETIME units
        if (nowFileTime > lastCheckFileTime &&
            (nowFileTime - lastCheckFileTime) < (ULONGLONG)UPDATE_CHECK_INTERVAL_MS * 10000ULL) {
            return false;
        }
    }
    return true;
}

void AppWindow::CheckForUpdates(bool isUserInitiated) {
    if (isUserInitiated) {
        ShowToast(L"Checking for updates…");
    }
    // Every network check (auto or user-initiated) fronts the 2h throttle; a manual
    // check must not leave the auto-checker free to run again minutes later.
    RegWriteUpdateCheckTick();
    m_updater.CheckForUpdatesAsync([this, isUserInitiated](const UpdateInfo& info) {
        if (m_hwnd && IsWindow(m_hwnd)) {
            // Marshal to the UI thread: this callback runs on the update worker thread.
            auto* res = new PendingUpdateResult();
            res->userInitiated = isUserInitiated;
            res->available = info.isAvailable;
            res->failed = !info.errorMessage.empty();
            if (info.isAvailable) {
                if (isUserInitiated) {
                    res->message = L"Update available: v" + info.remoteVersion + L"! Click Update in the top-right popup.";
                }
            } else if (isUserInitiated) {
                if (info.errorMessage.empty()) {
                    res->message = L"WinPreview is up to date (v" + info.currentVersion + L")";
                } else {
                    res->message = L"Update check failed: " + info.errorMessage;
                }
            }
            PostMessageW(m_hwnd, WM_UPDATE_UI_RESULT, (WPARAM)res, 0);
        }
    });
}

void AppWindow::RenderUpdateBanner(const D2D1_RECT_F& rect) {
    if (m_showUpdateSheet) return;
    UpdateState state = m_updater.GetState();
    if (state != UpdateState::UpdateAvailable && state != UpdateState::Downloading && state != UpdateState::Downloaded) {
        return;
    }

    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    const UpdateInfo info = m_updater.GetUpdateInfo();

    // Sleek minimal bottom-centered pill dimensions (matches toast styling and responsive layout)
    float clientW = rect.right - rect.left;

    float bannerWDip = 280.0f;
    float clientWDip = clientW;
    if (clientWDip < 340.0f) {
        bannerWDip = 150.0f;
    } else if (clientWDip < 520.0f) {
        bannerWDip = 210.0f;
    }

    float bannerW = bannerWDip;
    float bannerH = 38.0f;
    float cornerR = bannerH / 2.0f; // Pill radius

    float bottomMargin = 24.0f;
    if (m_hudHwnd && IsWindowVisible(m_hudHwnd) && m_docType == DocumentType::Media) {
        bottomMargin = (54.0f + 32.0f);
    }

    float cx = rect.left + clientW / 2.0f;
    float bannerY = rect.bottom - bottomMargin - bannerH / 2.0f;
    m_updateBannerRect = D2D1::RectF(
        cx - bannerW / 2.0f,
        bannerY - bannerH / 2.0f,
        cx + bannerW / 2.0f,
        bannerY + bannerH / 2.0f
    );

    // 1. Layered Ambient Drop Shadow
    D2D1_ROUNDED_RECT rShadow = D2D1::RoundedRect(
        D2D1::RectF(m_updateBannerRect.left - 2.0f, m_updateBannerRect.top + 2.0f,
                    m_updateBannerRect.right + 2.0f, m_updateBannerRect.bottom + 8.0f),
        cornerR, cornerR
    );
    if (m_d2d.BrushShadowDark) {
        m_d2d.BrushShadowDark->SetOpacity(0.38f);
        rt->FillRoundedRectangle(rShadow, m_d2d.BrushShadowDark);
    }

    // 2. Frosted Dark Pill Surface Fill
    D2D1_ROUNDED_RECT rBanner = D2D1::RoundedRect(m_updateBannerRect, cornerR, cornerR);
    ID2D1SolidColorBrush* bgBrush = nullptr;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.09f, 0.09f, 0.12f, 0.96f), &bgBrush);
    if (bgBrush) {
        rt->FillRoundedRectangle(rBanner, bgBrush);
        bgBrush->Release();
    }

    // 3. Subtle Hairline Border
    ID2D1SolidColorBrush* borderBrush = nullptr;
    D2D1_COLOR_F borderColor = (state == UpdateState::Downloaded) 
        ? D2D1::ColorF(0.12f, 0.70f, 0.38f, 0.55f)
        : D2D1::ColorF(0.24f, 0.42f, 0.85f, 0.55f);
    rt->CreateSolidColorBrush(borderColor, &borderBrush);
    if (borderBrush) {
        rt->DrawRoundedRectangle(rBanner, borderBrush, 1.0f);
        borderBrush->Release();
    }

    // 4. Glowing Status Indicator Dot
    D2D1_POINT_2F dotCenter = D2D1::Point2F(m_updateBannerRect.left + 16.0f, m_updateBannerRect.top + bannerH / 2.0f);
    ID2D1SolidColorBrush* dotBrush = nullptr;
    D2D1_COLOR_F dotColor = (state == UpdateState::Downloaded)
        ? D2D1::ColorF(0.12f, 0.85f, 0.45f, 1.0f)
        : ((state == UpdateState::Downloading) ? D2D1::ColorF(0.95f, 0.65f, 0.15f, 1.0f) : D2D1::ColorF(0.25f, 0.65f, 1.0f, 1.0f));
    rt->CreateSolidColorBrush(dotColor, &dotBrush);
    if (dotBrush) {
        rt->FillEllipse(D2D1::Ellipse(dotCenter, 4.0f, 4.0f), dotBrush);
        dotBrush->Release();
    }

    // 5. Content Rendering
    if (state == UpdateState::UpdateAvailable) {
        std::wstring title = L"Update v" + info.remoteVersion;
        D2D1_RECT_F textRect = D2D1::RectF(
            m_updateBannerRect.left + 28.0f,
            m_updateBannerRect.top + 9.0f,
            m_updateBannerRect.right - 96.0f,
            m_updateBannerRect.bottom - 9.0f
        );
        if (m_d2d.BrushText && m_d2d.FontButton) {
            rt->DrawText(title.c_str(), (UINT32)title.length(), m_d2d.FontButton, textRect, m_d2d.BrushText);
        }

        // Action Pill Button: [ Update ]
        m_updateActionBtnRect = D2D1::RectF(
            m_updateBannerRect.right - 92.0f,
            m_updateBannerRect.top + 6.0f,
            m_updateBannerRect.right - 30.0f,
            m_updateBannerRect.bottom - 6.0f
        );
        D2D1_ROUNDED_RECT rBtn = D2D1::RoundedRect(m_updateActionBtnRect, 13.0f, 13.0f);
        ID2D1SolidColorBrush* btnBrush = nullptr;
        D2D1_COLOR_F btnColor = m_updateActionBtnHover ? D2D1::ColorF(0.24f, 0.52f, 0.98f, 1.0f) : D2D1::ColorF(0.14f, 0.40f, 0.90f, 1.0f);
        rt->CreateSolidColorBrush(btnColor, &btnBrush);
        if (btnBrush) {
            rt->FillRoundedRectangle(rBtn, btnBrush);
            btnBrush->Release();
        }

        std::wstring btnLabel = L"Update";
        if (m_d2d.BrushText && m_d2d.FontButton) {
            rt->DrawText(btnLabel.c_str(), (UINT32)btnLabel.length(), m_d2d.FontButton, m_updateActionBtnRect, m_d2d.BrushText);
        }

        // Dismiss Button (Vector Icon)
        m_updateDismissBtnRect = D2D1::RectF(
            m_updateBannerRect.right - 25.0f,
            m_updateBannerRect.top + 7.0f,
            m_updateBannerRect.right - 8.0f,
            m_updateBannerRect.bottom - 7.0f
        );
        float closeCx = m_updateDismissBtnRect.left + (m_updateDismissBtnRect.right - m_updateDismissBtnRect.left) / 2.0f;
        float closeCy = m_updateDismissBtnRect.top + (m_updateDismissBtnRect.bottom - m_updateDismissBtnRect.top) / 2.0f;
        ID2D1SolidColorBrush* closeBrush = nullptr;
        rt->CreateSolidColorBrush(m_updateDismissBtnHover ? D2D1::ColorF(0.95f, 0.95f, 0.95f) : D2D1::ColorF(0.55f, 0.55f, 0.58f), &closeBrush);
        if (closeBrush) {
            m_d2d.DrawIconClose(closeCx, closeCy, 12.0f, closeBrush, rt);
            closeBrush->Release();
        }
    } else if (state == UpdateState::Downloading) {
        int pct = m_updater.GetDownloadProgress();
        std::wstring dlText = L"Downloading... " + std::to_wstring(pct) + L"%";
        D2D1_RECT_F textRect = D2D1::RectF(
            m_updateBannerRect.left + 28.0f,
            m_updateBannerRect.top + 6.0f,
            m_updateBannerRect.right - 18.0f,
            m_updateBannerRect.top + 22.0f
        );
        if (m_d2d.BrushText && m_d2d.FontButton) {
            rt->DrawText(dlText.c_str(), (UINT32)dlText.length(), m_d2d.FontButton, textRect, m_d2d.BrushText);
        }

        // Inset Progress Bar Track
        D2D1_RECT_F trackRect = D2D1::RectF(
            m_updateBannerRect.left + 18.0f,
            m_updateBannerRect.bottom - 9.0f,
            m_updateBannerRect.right - 18.0f,
            m_updateBannerRect.bottom - 6.0f
        );
        D2D1_ROUNDED_RECT rTrack = D2D1::RoundedRect(trackRect, 1.5f, 1.5f);
        ID2D1SolidColorBrush* trackBrush = nullptr;
        rt->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.20f, 0.25f, 1.0f), &trackBrush);
        if (trackBrush) {
            rt->FillRoundedRectangle(rTrack, trackBrush);
            trackBrush->Release();
        }

        float fillW = (trackRect.right - trackRect.left) * (std::max(1, pct) / 100.0f);
        D2D1_RECT_F fillRect = D2D1::RectF(trackRect.left, trackRect.top, trackRect.left + fillW, trackRect.bottom);
        D2D1_ROUNDED_RECT rFill = D2D1::RoundedRect(fillRect, 1.5f, 1.5f);
        ID2D1SolidColorBrush* fillBrush = nullptr;
        rt->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.55f, 0.98f, 1.0f), &fillBrush);
        if (fillBrush) {
            rt->FillRoundedRectangle(rFill, fillBrush);
            fillBrush->Release();
        }
    } else if (state == UpdateState::Downloaded) {
        std::wstring title = L"Update Ready";
        D2D1_RECT_F textRect = D2D1::RectF(
            m_updateBannerRect.left + 28.0f,
            m_updateBannerRect.top + 9.0f,
            m_updateBannerRect.left + 140.0f,
            m_updateBannerRect.bottom - 9.0f
        );
        if (m_d2d.BrushText && m_d2d.FontButton) {
            rt->DrawText(title.c_str(), (UINT32)title.length(), m_d2d.FontButton, textRect, m_d2d.BrushText);
        }

        // Action Pill Button: [ Restart ]
        m_updateActionBtnRect = D2D1::RectF(
            m_updateBannerRect.right - 100.0f,
            m_updateBannerRect.top + 6.0f,
            m_updateBannerRect.right - 14.0f,
            m_updateBannerRect.bottom - 6.0f
        );
        D2D1_ROUNDED_RECT rBtn = D2D1::RoundedRect(m_updateActionBtnRect, 13.0f, 13.0f);
        ID2D1SolidColorBrush* btnBrush = nullptr;
        D2D1_COLOR_F btnColor = m_updateActionBtnHover ? D2D1::ColorF(0.12f, 0.75f, 0.42f, 1.0f) : D2D1::ColorF(0.08f, 0.62f, 0.35f, 1.0f);
        rt->CreateSolidColorBrush(btnColor, &btnBrush);
        if (btnBrush) {
            rt->FillRoundedRectangle(rBtn, btnBrush);
            btnBrush->Release();
        }

        std::wstring btnLabel = L"Restart";
        if (m_d2d.BrushText && m_d2d.FontButton) {
            rt->DrawText(btnLabel.c_str(), (UINT32)btnLabel.length(), m_d2d.FontButton, m_updateActionBtnRect, m_d2d.BrushText);
        }
    }
}

void AppWindow::UpdateWindowTitle() {
    if (!m_hwnd) return;
    std::wstring title;
    if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
        if (m_text.IsModified()) {
            title = L"● " + m_fileName + L" - WinPreview";
        } else {
            title = m_fileName + L" - WinPreview";
        }
    } else if (!m_fileName.empty()) {
        title = m_fileName + L" - WinPreview";
    } else {
        title = L"WinPreview";
    }
    SetWindowTextW(m_hwnd, title.c_str());
    RefreshAccessibility();
}

void AppWindow::RefreshAccessibility() {
    if (!m_hwnd) return;
    std::wstring name = m_fileName.empty() ? L"WinPreview" : m_fileName;
    std::wstring value = m_formatBadgeText;
    std::wstring help =
        L"Preview window. Ctrl+O opens another file. Left and right arrows move between files, "
        L"Page Up and Page Down move through pages or faces, I shows file information, "
        L"Ctrl+comma opens settings, F toggles fullscreen and Escape closes the preview. "
        L"Tab moves focus through the toolbar buttons and Enter presses the focused one.";
    m_a11y.SetIdentity(name, value, help);
}

void AppWindow::SyncAccessibilityValue() {
    std::wstring value = m_formatBadgeText;
    if (m_docType == DocumentType::Pdf && m_totalPages > 1) {
        value += L" • Page " + std::to_wstring(m_currentPage + 1) + L" of " +
                 std::to_wstring(m_totalPages);
    } else if (m_docType == DocumentType::Rtf && m_rtf.GetPageCount() > 1) {
        value += L" • Page " + std::to_wstring(m_rtf.GetPage() + 1) + L" of " +
                 std::to_wstring(m_rtf.GetPageCount());
    } else if (m_docType == DocumentType::Image && m_imagePageCount > 1) {
        value += L" • Page " + std::to_wstring(m_imagePage + 1) + L" of " +
                 std::to_wstring(m_imagePageCount);
    }
    m_a11y.SetValue(value);
}

void AppWindow::WriteDiagnostics(const std::wstring& path) {
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"wb") != 0 || !file) return;

    // UTF-8 badge for humans; tests use the numeric fields.
    std::string badgeUtf8;
    if (!m_formatBadgeText.empty()) {
        int bytes = WideCharToMultiByte(CP_UTF8, 0, m_formatBadgeText.c_str(),
                                        (int)m_formatBadgeText.length(), nullptr, 0,
                                        nullptr, nullptr);
        if (bytes > 0) {
            badgeUtf8.resize((size_t)bytes);
            WideCharToMultiByte(CP_UTF8, 0, m_formatBadgeText.c_str(),
                                (int)m_formatBadgeText.length(), badgeUtf8.data(), bytes,
                                nullptr, nullptr);
        }
    }
    std::string badgeJson;
    for (char ch : badgeUtf8) {
        if (ch == '"' || ch == '\\') badgeJson += '\\';
        if ((unsigned char)ch >= 0x20) badgeJson += ch;
    }

    const int officeKind = (m_docType == DocumentType::OfficeDoc) ? (int)m_office.GetKind() : 0;
    std::fprintf(file,
        "{\n"
        "  \"docType\": %d,\n"
        "  \"unsupportedKind\": %d,\n"
        "  \"imagePageCount\": %d,\n"
        "  \"gifFrameCount\": %d,\n"
        "  \"pdfPageCount\": %d,\n"
        "  \"officeKind\": %d,\n"
        "  \"officeChapters\": %d,\n"
        "  \"officeSlides\": %d,\n"
        "  \"officeSheets\": %d,\n"
        "  \"comicPages\": %d,\n"
        "  \"rtfPages\": %d,\n"
        "  \"fontFaces\": %d,\n"
        "  \"msiFiles\": %d,\n"
        "  \"msiFeatures\": %d,\n"
        "  \"htmlBrowser\": %d,\n"
        "  \"badge\": \"%s\"\n"
        "}\n",
        (int)m_docType,
        (int)m_unsupportedKind,
        m_imagePageCount,
        (int)m_animFrames.size(),
        m_docType == DocumentType::Pdf ? m_totalPages : 0,
        officeKind,
        m_docType == DocumentType::OfficeDoc ? m_office.ChapterCount() : 0,
        m_docType == DocumentType::OfficeDoc ? m_office.SlideCount() : 0,
        m_docType == DocumentType::OfficeDoc ? m_office.SheetCount() : 0,
        m_docType == DocumentType::Comic ? m_comic.PageCount() : 0,
        m_docType == DocumentType::Rtf ? m_rtf.GetPageCount() : 0,
        m_docType == DocumentType::Font ? (int)m_font.GetFaceCount() : 0,
        (m_docType == DocumentType::Binary && m_system.IsMsi()) ? m_system.GetMsiFileCount() : -1,
        (m_docType == DocumentType::Binary && m_system.IsMsi()) ? m_system.GetMsiFeatureCount() : -1,
        (m_docType == DocumentType::Markdown && m_html.IsActive()) ? 1 : 0,
        badgeJson.c_str());
    std::fclose(file);
}

void AppWindow::HandleCanvasChromeClick() {
    // Use the target opacity, not m_guiVisible: the visibility flag can still be
    // true while the chrome is fully faded (auto-hide) or vice versa, which made
    // clicks feel dead after the toolbar disappeared.
    const bool chromeShown = (m_dockTargetOpacity > 0.5f);
    m_lastToggleAgeMs = (float)(GetTickCount64() - m_guiRevealedAt);
    if (!chromeShown) {
        m_lastToggleOutcome = 1;
        SetGuiVisibility(true);
    } else if (!m_guiRevealedByMouseMove || m_lastToggleAgeMs > 450.0f) {
        m_lastToggleOutcome = 2;
        SetGuiVisibility(false);
    } else {
        m_lastToggleOutcome = 3;
    }
}

void AppWindow::EnsureVideoInputOverlay() {
    if (m_videoInputHwnd) return;

    static bool registered = [] {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = VideoInputWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"WinPreviewVideoInput";
        wc.style = CS_DBLCLKS;
        return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }();
    if (!registered) return;

    // A nearly transparent layered child: it takes mouse input on top of the
    // video surface (whose own window may belong to VLC or be replaced by its
    // output), while remaining visually invisible.
    m_videoInputHwnd = CreateWindowExW(
        WS_EX_LAYERED, L"WinPreviewVideoInput", L"",
        WS_CHILD | WS_VISIBLE,
        -10000, -10000, 10, 10, m_hwnd, nullptr, GetModuleHandleW(nullptr), this);
    if (!m_videoInputHwnd) return;
    SetWindowLongPtr(m_videoInputHwnd, GWLP_USERDATA, (LONG_PTR)this);
    SetLayeredWindowAttributes(m_videoInputHwnd, 0, 1, LWA_ALPHA);
}

void AppWindow::PositionVideoInputOverlay(int x, int y, int width, int height) {
    EnsureVideoInputOverlay();
    if (!m_videoInputHwnd) return;
    if (width <= 0 || height <= 0) {
        ShowWindow(m_videoInputHwnd, SW_HIDE);
        return;
    }
    SetWindowPos(m_videoInputHwnd, HWND_TOP, x, y, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowPos(m_media.GetVideoHwnd(), HWND_BOTTOM, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(m_videoInputHwnd, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

LRESULT CALLBACK AppWindow::VideoInputWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* app = (AppWindow*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!app || !app->m_hwnd) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_MOUSEMOVE:
            SendMessageW(app->m_hwnd, WM_APP + 101, wParam, lParam);
            return 0;
        case WM_LBUTTONDOWN:
            SendMessageW(app->m_hwnd, WM_COMMAND, MAKEWPARAM(1003, 0), 0);
            return 0;
        case WM_LBUTTONDBLCLK:
            SendMessageW(app->m_hwnd, WM_COMMAND, MAKEWPARAM(1002, 0), 0);
            return 0;
        case WM_LBUTTONUP:
            return 0;
        case WM_RBUTTONUP:
            SendMessageW(app->m_hwnd, WM_APP + 102, wParam, lParam);
            return 0;
        case WM_MOUSEWHEEL:
            SendMessageW(app->m_hwnd, WM_MOUSEWHEEL, wParam, lParam);
            return 0;
        case WM_SETCURSOR:
            SetCursor(app->IsCursorVisible() ? LoadCursorW(nullptr, IDC_ARROW) : nullptr);
            return TRUE;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK AppWindow::TipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_NCHITTEST:
            return HTTRANSPARENT;      // never steals a click
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void AppWindow::DestroyTooltipOverlay() {
    if (m_tipHwnd) {
        DestroyWindow(m_tipHwnd);
        m_tipHwnd = nullptr;
    }
    m_tipVisible = false;
    m_tipText.clear();
    if (m_tipFactory) {
        m_tipFactory->Release();
        m_tipFactory = nullptr;
    }
}

void AppWindow::UpdateTooltipOverlay() {
    const WCHAR* text = nullptr;
    POINT anchor = {};
    bool above = false;

    // An open menu owns the surface: never park a hover label next to it.
    if (m_tooltipAlpha > 0.05f && !m_showOverflowMenu) {
        const bool isDockBtn =
            (m_hoveredButtonId >= BTN_SIDEBAR && m_hoveredButtonId <= BTN_TOOLBAR_FS) ||
            m_hoveredButtonId == BTN_SEARCH || m_hoveredButtonId == BTN_CROP ||
            m_hoveredButtonId == BTN_INFO || m_hoveredButtonId == BTN_OPEN_WITH ||
            m_hoveredButtonId == BTN_SETTINGS || m_hoveredButtonId == BTN_OVERFLOW_MENU;

        if (m_hoveredButtonId != BTN_NONE && (!isDockBtn || m_dockOpacity > 0.5f)) {
            text = GetButtonTooltip(m_hoveredButtonId);
            D2D1_RECT_F btn = GetButtonRect(m_hoveredButtonId);
            POINT p = { (LONG)((btn.left + btn.right) * 0.5f * m_dpiScale), 0 };
            if (isDockBtn) {
                // Below the floating pill, never over it.
                p.y = (LONG)((m_topDockRect.bottom + 4.0f) * m_dpiScale);
                ClientToScreen(m_hwnd, &p);
                anchor = p;
                above = false;
            } else {
                p.y = (LONG)((btn.bottom + 2.0f) * m_dpiScale);
                ClientToScreen(m_hwnd, &p);
                anchor = p;
                above = true;
            }
        } else if (m_docType == DocumentType::Media && m_hudHoveredButtonId != 0 &&
                   m_hudHwnd && IsWindowVisible(m_hudHwnd)) {
            D2D1_RECT_F btn = {};
            switch (m_hudHoveredButtonId) {
                case BTN_PLAY_PAUSE: btn = m_hudBtnPlayPause; break;
                case BTN_SKIP_BACK: btn = m_hudBtnSkipBack; break;
                case BTN_SKIP_FORWARD: btn = m_hudBtnSkipForward; break;
                case BTN_HUD_LOOP: btn = m_hudBtnLoop; break;
                case BTN_LOG_LUT: btn = m_hudBtnLog; break;
                case BTN_MUTE: btn = m_hudBtnMute; break;
                case BTN_FULLSCREEN: btn = m_hudBtnFullscreen; break;
                case BTN_HUD_MORE: btn = m_hudBtnMore; break;
                default: break;
            }
            switch (m_hudHoveredButtonId) {
                case BTN_PLAY_PAUSE: text = m_media.IsPlaying() ? L"Pause (Space)" : L"Play (Space)"; break;
                case BTN_SKIP_BACK: text = L"Previous file (←)"; break;
                case BTN_SKIP_FORWARD: text = L"Next file (→)"; break;
                case BTN_HUD_LOOP: text = m_isLooping ? L"Loop on" : L"Loop off"; break;
                case BTN_LOG_LUT: text = m_media.IsLogTransformActive() ? L"Rec.709 active (C)" : L"Convert Log to Rec.709 (C)"; break;
                case BTN_MUTE: text = m_media.IsMuted() ? L"Unmute (M)" : L"Mute (M)"; break;
                case BTN_FULLSCREEN: text = m_isFullscreen ? L"Exit fullscreen (Esc)" : L"Fullscreen (F)"; break;
                case BTN_HUD_MORE: text = L"More actions"; break;
                default: break;
            }
            if (text && btn.right > btn.left) {
                RECT hudRc = {};
                if (GetWindowRect(m_hudHwnd, &hudRc)) {
                    anchor.x = hudRc.left + (LONG)((btn.left + btn.right) * 0.5f * m_dpiScale);
                    anchor.y = hudRc.top;
                    above = true;
                } else {
                    text = nullptr;
                }
            }
        }
    }

    if (!text || !*text) {
        if (m_tipHwnd && m_tipVisible) {
            ShowWindow(m_tipHwnd, SW_HIDE);
            m_tipVisible = false;
        }
        return;
    }

    if (!m_tipHwnd) {
        static bool registered = [] {
            WNDCLASSEXW wc = {};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = TipWndProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"WinPreviewTip";
            return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }();
        if (!registered) return;
        m_tipHwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
            L"WinPreviewTip", L"", WS_POPUP, 0, 0, 10, 10,
            m_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!m_tipHwnd) return;
        if (!m_tipFactory) {
            D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_tipFactory);
        }
    }

    if (m_tipVisible && text == m_tipText && anchor.x == m_tipAnchor.x &&
        anchor.y == m_tipAnchor.y && above == m_tipAbove) {
        return;
    }

    IDWriteFactory* dwrite = m_d2d.GetDWriteFactory();
    IDWriteTextFormat* font = m_d2d.FontCaption;
    if (!dwrite || !font || !m_tipFactory) return;

    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dwrite->CreateTextLayout(text, (UINT32)wcslen(text), font, 400.0f, 24.0f, &layout)) || !layout) {
        return;
    }
    DWRITE_TEXT_METRICS tm = {};
    layout->GetMetrics(&tm);
    layout->Release();

    const float padX = 10.0f;
    const float pillH = 24.0f;
    const float shadow = 6.0f;
    float pillW = (std::max)(44.0f, tm.width + padX * 2.0f);
    int pxW = (int)((pillW + shadow * 2.0f) * m_dpiScale + 0.5f);
    int pxH = (int)((pillH + shadow * 2.0f) * m_dpiScale + 0.5f);

    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = pxW;
    bmi.bmiHeader.biHeight = -pxH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(memDc, dib);

    ID2D1DCRenderTarget* rt = nullptr;
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f * m_dpiScale, 96.0f * m_dpiScale);
    if (SUCCEEDED(m_tipFactory->CreateDCRenderTarget(&props, &rt)) && rt) {
        RECT bind = { 0, 0, pxW, pxH };
        rt->BindDC(memDc, &bind);
        rt->BeginDraw();
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));

        ID2D1SolidColorBrush* shadowBrush = nullptr;
        ID2D1SolidColorBrush* bgBrush = nullptr;
        ID2D1SolidColorBrush* borderBrush = nullptr;
        ID2D1SolidColorBrush* textBrush = nullptr;
        rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.38f), &shadowBrush);
        rt->CreateSolidColorBrush(D2D1::ColorF(0.086f, 0.086f, 0.102f, 0.97f), &bgBrush);
        rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.10f), &borderBrush);
        rt->CreateSolidColorBrush(D2D1::ColorF(0.94f, 0.94f, 0.96f, 1.0f), &textBrush);

        D2D1_ROUNDED_RECT sh = D2D1::RoundedRect(
            D2D1::RectF(shadow, shadow + 2.0f, shadow + pillW, shadow + pillH + 3.0f), 7.0f, 7.0f);
        D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
            D2D1::RectF(shadow, shadow, shadow + pillW, shadow + pillH), 7.0f, 7.0f);
        if (shadowBrush) rt->FillRoundedRectangle(sh, shadowBrush);
        if (bgBrush) rt->FillRoundedRectangle(pill, bgBrush);
        if (borderBrush) rt->DrawRoundedRectangle(pill, borderBrush, 1.0f);

        IDWriteTextLayout* tl = nullptr;
        if (SUCCEEDED(dwrite->CreateTextLayout(text, (UINT32)wcslen(text), font,
                                               pillW, pillH, &tl)) && tl) {
            tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            rt->DrawTextLayout(D2D1::Point2F(shadow, shadow), tl, textBrush);
            tl->Release();
        }
        rt->EndDraw();

        if (shadowBrush) shadowBrush->Release();
        if (bgBrush) bgBrush->Release();
        if (borderBrush) borderBrush->Release();
        if (textBrush) textBrush->Release();
        rt->Release();
    }

    int x = anchor.x - pxW / 2;
    int y = above ? (anchor.y - pxH + (int)(shadow * m_dpiScale)) : anchor.y;
    HMONITOR monitor = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(monitor, &mi)) {
        if (x < mi.rcWork.left + 4) x = mi.rcWork.left + 4;
        if (x + pxW > mi.rcWork.right - 4) x = mi.rcWork.right - 4 - pxW;
        if (y + pxH > mi.rcWork.bottom - 4) y = mi.rcWork.bottom - 4 - pxH;
        if (y < mi.rcWork.top + 4) y = mi.rcWork.top + 4;
    }

    POINT dst = { x, y };
    POINT src = { 0, 0 };
    SIZE size = { pxW, pxH };
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(m_tipHwnd, screenDc, &dst, &size, memDc, &src, 0, &blend, ULW_ALPHA);
    ShowWindow(m_tipHwnd, SW_SHOWNOACTIVATE);

    SelectObject(memDc, old);
    DeleteObject(dib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);

    m_tipText = text;
    m_tipAnchor = anchor;
    m_tipAbove = above;
    m_tipVisible = true;
}

void AppWindow::LayoutHtmlView() {
    if (!m_html.IsActive()) return;
    RECT client = {};
    GetClientRect(m_hwnd, &client);
    float width = PxToDip(client.right - client.left);
    float height = PxToDip(client.bottom - client.top);
    if (width < 200.0f || height < 200.0f) return;
    float marginX = width < 640.0f ? 12.0f : 24.0f;
    D2D1_RECT_F bounds = D2D1::RectF(
        marginX, 92.0f, (std::max)(marginX + 80.0f, width - marginX),
        (std::max)(172.0f, height - 20.0f));
    if (fabsf(bounds.left - m_htmlBounds.left) < 1.0f &&
        fabsf(bounds.top - m_htmlBounds.top) < 1.0f &&
        fabsf(bounds.right - m_htmlBounds.right) < 1.0f &&
        fabsf(bounds.bottom - m_htmlBounds.bottom) < 1.0f) {
        return;
    }
    m_htmlBounds = bounds;
    m_html.SetBounds(bounds, m_dpiScale);
}

std::vector<int> AppWindow::VisibleDockButtons() const {
    static const int kCandidates[] = {
        BTN_SIDEBAR, BTN_SEARCH, BTN_PREV_PAGE, BTN_NEXT_PAGE,
        BTN_ZOOM_OUT, BTN_ZOOM_IN, BTN_ZOOM_FIT, BTN_ZOOM_RESET,
        BTN_ROTATE_L, BTN_ROTATE_R, BTN_SAVE_FILE, BTN_UNDO, BTN_REDO,
        BTN_CUT, BTN_COPY_TEXT, BTN_PASTE, BTN_WRAP_TEXT, BTN_TABLE_VIEW,
        BTN_CROP, BTN_INFO, BTN_OPEN_WITH, BTN_SETTINGS, BTN_TOOLBAR_FS,
        BTN_OVERFLOW_MENU
    };
    std::vector<std::pair<float, int>> found;
    for (int id : kCandidates) {
        D2D1_RECT_F rect = GetButtonRect(id);
        if (rect.right > rect.left + 1.0f && rect.bottom > rect.top + 1.0f) {
            found.push_back({ rect.left, id });
        }
    }
    std::sort(found.begin(), found.end(),
              [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
                  return a.first < b.first;
              });
    std::vector<int> ids;
    ids.reserve(found.size());
    for (const auto& entry : found) ids.push_back(entry.second);
    return ids;
}

void AppWindow::CycleDockFocus(bool backwards) {
    std::vector<int> ids = VisibleDockButtons();
    if (ids.empty()) return;
    int index = -1;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] == m_keyboardFocusId) index = (int)i;
    }
    if (index < 0) {
        index = 0;
    } else {
        index = (index + (backwards ? -1 : 1) + (int)ids.size()) % (int)ids.size();
    }
    m_keyboardFocusId = ids[(size_t)index];
    m_dockOpacity = 1.0f;
    m_dockTargetOpacity = 1.0f;
    m_inactivityMs = 0;
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ActivateFocusedDockButton() {
    if (m_keyboardFocusId == 0) return;
    D2D1_RECT_F rect = GetButtonRect(m_keyboardFocusId);
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    int x = (int)((rect.left + rect.right) * 0.5f * m_dpiScale + 0.5f);
    int y = (int)((rect.top + rect.bottom) * 0.5f * m_dpiScale + 0.5f);
    LPARAM position = MAKELPARAM(x, y);
    PostMessage(m_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, position);
    PostMessage(m_hwnd, WM_LBUTTONUP, 0, position);
}

void AppWindow::SyncSpaceSuppression() {
    // The global QuickLook hook must not steal Space while the user is typing in
    // the editor or while a modal owns the keyboard.
    const bool editing = (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) &&
                         m_text.IsLoaded();
    ExplorerHook::SetSuppressSpaceClose(m_showSettings || m_isRecordingKeybind || editing);
}

void AppWindow::SaveCurrentTextFile() {
    if (m_docType != DocumentType::Text && m_docType != DocumentType::Spreadsheet) return;
    if (m_text.IsReadOnly()) {
        ShowToast(L"This file is over 16 MB, so it's read-only.");
        return;
    }
    if (m_text.SaveFile()) {
        ShowToast(L"Saved");
        UpdateWindowTitle();
        InvalidateRect(m_hwnd, NULL, FALSE);
    } else {
        ShowToast(L"Couldn't save the file.");
    }
}

std::vector<AppWindow::OverflowMenuItem> AppWindow::GetContextMenuItems() const {
    std::vector<OverflowMenuItem> items;
    const bool editing = (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet);

    if (m_docType == DocumentType::Model) {
        items.push_back({ BTN_MODEL_RESET, ICON_ZOOM_FIT, L"Reset view", L"R", false, false, true });
        items.push_back({ BTN_MODEL_WIREFRAME, ICON_CROP, L"Wireframe", L"W", false, m_modelWireframe, true });
        items.push_back({ BTN_MODEL_SMOOTH, ICON_INFO, m_modelSmooth ? L"Smooth shading" : L"Flat shading",
                          L"S", false, m_modelSmooth, true });
        items.push_back({ BTN_MODEL_GRID, ICON_TABLE, L"Ground grid", L"G", false, m_modelGrid, true });
        items.push_back({ BTN_MODEL_STUDIO, ICON_FULLSCREEN, L"Studio background", L"", false,
                          m_modelStudio, true });
        items.push_back({ BTN_MODEL_AUTOROTATE, ICON_ROTATE_RIGHT, L"Auto-rotate", L"A", false,
                          m_modelAutoRotate, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ BTN_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ BTN_OPEN_WITH, ICON_OPEN_WITH, L"Open with default app", L"Enter", false, false, true });
        items.push_back({ BTN_UNSUPPORTED_REVEAL, ICON_FOLDER, L"Show in folder", L"Ctrl+Shift+R", false,
                          false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ BTN_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
        items.push_back({ BTN_TOOLBAR_FS, ICON_FULLSCREEN,
                          m_isFullscreen ? L"Exit fullscreen" : L"Fullscreen", L"F", false, false, true });
        return items;
    }

    if (editing) {
        items.push_back({ IDM_CTX_UNDO, ICON_UNDO, L"Undo", L"Ctrl+Z", false, false, m_text.CanUndo() });
        items.push_back({ IDM_CTX_REDO, ICON_REDO, L"Redo", L"Ctrl+Y", false, false, m_text.CanRedo() });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ IDM_CTX_CUT, ICON_CUT, L"Cut", L"Ctrl+X", false, false, m_text.HasSelection() });
        items.push_back({ IDM_CTX_COPY, ICON_COPY, L"Copy", L"Ctrl+C", false, false,
                          m_text.HasSelection() || !m_text.GetAllText().empty() });
        items.push_back({ IDM_CTX_PASTE, ICON_PASTE, L"Paste", L"Ctrl+V", false, false,
                          IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ IDM_CTX_SELECT_ALL, ICON_SEARCH, L"Select all", L"Ctrl+A", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ IDM_CTX_SAVE, ICON_SAVE, m_text.IsModified() ? L"Save*" : L"Save", L"Ctrl+S", false, false, true });
        items.push_back({ IDM_CTX_WORD_WRAP, ICON_WRAP, L"Word wrap", L"Alt+Z", false, m_text.IsWordWrap(), true });
        if (m_docType == DocumentType::Spreadsheet) {
            items.push_back({ IDM_CTX_TABLE_VIEW, ICON_TABLE, L"Table view", L"T", false, m_text.IsTableView(), true });
        }
    } else if (m_docType == DocumentType::Image || m_docType == DocumentType::Pdf) {
        items.push_back({ IDM_CTX_ZOOM_IN, ICON_ZOOM_IN, L"Zoom in", L"+", false, false, true });
        items.push_back({ IDM_CTX_ZOOM_OUT, ICON_ZOOM_OUT, L"Zoom out", L"-", false, false, true });
        items.push_back({ IDM_CTX_ZOOM_RESET, ICON_ZOOM_FIT, L"Actual size 100%", L"0", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ IDM_CTX_ROTATE_LEFT, ICON_ROTATE_LEFT, L"Rotate left", L"Ctrl+L", false, false, true });
        items.push_back({ IDM_CTX_ROTATE_RIGHT, ICON_ROTATE_RIGHT, L"Rotate right", L"Ctrl+R", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ IDM_CTX_FULLSCREEN, ICON_FULLSCREEN, L"Fullscreen", L"F11", false, m_isFullscreen, true });
        items.push_back({ IDM_CTX_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ IDM_CTX_OPEN_WITH, ICON_OPEN_WITH, L"Open with...", L"", false, false, true });
        items.push_back({ IDM_CTX_REVEAL, ICON_FOLDER, L"Show in folder", L"Ctrl+Shift+R", false, false, true });
        items.push_back({ IDM_CTX_COPY_PATH, ICON_COPY, L"Copy path", L"Ctrl+C", false, false, true });
    } else {
        if (m_docType == DocumentType::Media) {
            items.push_back({ IDM_CTX_PLAY_PAUSE, m_media.IsPlaying() ? ICON_PAUSE : ICON_PLAY,
                              m_media.IsPlaying() ? L"Pause" : L"Play", L"Space", false, false, true });
            items.push_back({ IDM_CTX_LOOP, ICON_LOOP, L"Loop", L"", false, m_isLooping, true });
            items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        }
        items.push_back({ IDM_CTX_INFO, ICON_INFO, L"File info", L"I", false, false, true });
        items.push_back({ IDM_CTX_FULLSCREEN, ICON_FULLSCREEN, L"Fullscreen", L"F11", false, m_isFullscreen, true });
        items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
        items.push_back({ IDM_CTX_OPEN_WITH, ICON_OPEN_WITH, L"Open with...", L"", false, false, true });
        items.push_back({ IDM_CTX_REVEAL, ICON_FOLDER, L"Show in folder", L"Ctrl+Shift+R", false, false, true });
        items.push_back({ IDM_CTX_COPY_PATH, ICON_COPY, L"Copy path", L"Ctrl+C", false, false, true });
    }

    items.push_back({ 0, ICON_MORE, L"", L"", true, false, false });
    items.push_back({ IDM_CTX_SETTINGS, ICON_SETTINGS, L"Settings", L"Ctrl+,", false, false, true });
    items.push_back({ IDM_CTX_CHECK_UPDATES, ICON_ZOOM_FIT, L"Check for updates", L"Ctrl+U", false, false, true });
    items.push_back({ IDM_CTX_SIMULATE_UPDATE, ICON_INFO, L"Simulate update prompt", L"Ctrl+Shift+U", false, false, true });
    return items;
}

void AppWindow::ExecuteContextCommand(int commandId) {
    CloseThemedMenu();

    switch (commandId) {
        case BTN_MODEL_RESET: ResetModelView(); return;
        case BTN_MODEL_WIREFRAME:
            m_modelWireframe = !m_modelWireframe;
            ShowToast(m_modelWireframe ? L"Wireframe on" : L"Wireframe off");
            InvalidateModelFrame();
            return;
        case BTN_MODEL_SMOOTH:
            m_modelSmooth = !m_modelSmooth;
            ShowToast(m_modelSmooth ? L"Smooth shading" : L"Flat shading");
            InvalidateModelFrame();
            return;
        case BTN_MODEL_GRID:
            m_modelGrid = !m_modelGrid;
            ShowToast(m_modelGrid ? L"Grid on" : L"Grid off");
            InvalidateModelFrame();
            return;
        case BTN_MODEL_STUDIO:
            m_modelStudio = !m_modelStudio;
            ShowToast(m_modelStudio ? L"Studio background" : L"Transparent background");
            InvalidateModelFrame();
            return;
        case BTN_MODEL_AUTOROTATE:
            m_modelAutoRotate = !m_modelAutoRotate;
            ShowToast(m_modelAutoRotate ? L"Auto-rotate on" : L"Auto-rotate off");
            InvalidateModelFrame();
            return;
        default: break;
    }
    if (commandId == 0) return;

    switch (commandId) {
        case IDM_CTX_UNDO:
            if (m_text.Undo()) { UpdateWindowTitle(); InvalidateRect(m_hwnd, NULL, FALSE); }
            break;
        case IDM_CTX_REDO:
            if (m_text.Redo()) { UpdateWindowTitle(); InvalidateRect(m_hwnd, NULL, FALSE); }
            break;
        case IDM_CTX_CUT:
            if (m_text.Cut(m_hwnd)) { UpdateWindowTitle(); ShowToast(L"Cut to clipboard"); InvalidateRect(m_hwnd, NULL, FALSE); }
            break;
        case IDM_CTX_COPY:
            if (m_docType == DocumentType::Spreadsheet && m_text.IsTableView()) {
                CopyTextToClipboard(m_hwnd, m_text.GetAllText());
                ShowToast(L"Table copied");
            } else if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                if (m_text.Copy(m_hwnd)) {
                    ShowToast(m_text.HasSelection() ? L"Copied selection" : L"Copied line");
                }
            }
            break;
        case IDM_CTX_PASTE:
            if (m_text.Paste(m_hwnd)) { UpdateWindowTitle(); ShowToast(L"Pasted"); InvalidateRect(m_hwnd, NULL, FALSE); }
            break;
        case IDM_CTX_SELECT_ALL:
            m_text.SelectAll();
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case IDM_CTX_SAVE:
            SaveCurrentTextFile();
            break;
        case IDM_CTX_WORD_WRAP:
            m_text.ToggleWordWrap();
            ShowToast(m_text.IsWordWrap() ? L"Word wrap on" : L"Word wrap off");
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case IDM_CTX_TABLE_VIEW:
            m_text.ToggleTableView();
            ShowToast(m_text.IsTableView() ? L"Table view" : L"Text view");
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case IDM_CTX_ZOOM_IN:
            ZoomIn();
            break;
        case IDM_CTX_ZOOM_OUT:
            ZoomOut();
            break;
        case IDM_CTX_ZOOM_RESET:
            ResetZoom();
            break;
        case IDM_CTX_ROTATE_LEFT:
            Rotate(-90);
            break;
        case IDM_CTX_ROTATE_RIGHT:
            Rotate(90);
            break;
        case IDM_CTX_FULLSCREEN:
            ToggleFullscreen();
            break;
        case IDM_CTX_INFO:
            ToggleInspector();
            break;
        case IDM_CTX_SETTINGS:
            ToggleSettings();
            break;
        case IDM_CTX_OPEN_WITH:
            OpenCurrentFileInDefaultApp();
            break;
        case IDM_CTX_REVEAL: {
            std::wstring params = L"/select,\"" + m_currentFilePath + L"\"";
            ShellExecuteW(NULL, L"open", L"explorer.exe", params.c_str(), NULL, SW_SHOWNORMAL);
            break;
        }
        case IDM_CTX_COPY_PATH:
            CopyTextToClipboard(m_hwnd, m_currentFilePath);
            ShowToast(L"Copied file path");
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case IDM_CTX_PLAY_PAUSE:
            m_media.TogglePlayPause();
            EnsureAnimTimer();
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case IDM_CTX_LOOP:
            m_isLooping = !m_isLooping;
            SaveLoopPref();
            ShowToast(m_isLooping ? L"Loop on" : L"Loop off");
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
        case IDM_CTX_CHECK_UPDATES:
            CheckForUpdates(true);
            break;
        case IDM_CTX_SIMULATE_UPDATE:
            m_updater.SimulateUpdateForTesting();
            ShowToast(L"Test update v1.1.0 is ready");
            InvalidateRect(m_hwnd, NULL, FALSE);
            break;
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ShowContextMenu(int screenX, int screenY) {
    if (m_docType == DocumentType::None) return;
    ++m_contextMenuCount;

    POINT ptScreen = { screenX, screenY };
    POINT ptClient = ptScreen;
    ScreenToClient(m_hwnd, &ptClient);
    D2D1_POINT_2F pt = ClientToDip(ptClient);

    if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
        D2D1_RECT_F canvasRect = GetCanvasRectDip();

        // Right-clicking outside the selection repositions the caret first, so
        // Cut/Copy act on what the pointer is over.
        if (m_docType == DocumentType::Text || !m_text.IsTableView()) {
            TextPos clickPos = m_text.PointToPosition(pt.x, pt.y, canvasRect, m_dpiScale);
            bool clickInSel = false;
            if (m_text.HasSelection()) {
                TextPos selS = m_text.GetSelectionStart();
                TextPos selE = m_text.GetSelectionEnd();
                if (clickPos >= selS && clickPos <= selE) {
                    clickInSel = true;
                }
            }
            if (!clickInSel && pt.y >= m_text.GetHeaderTopPadding(m_dpiScale)) {
                m_text.HandleClick(pt.x, pt.y, canvasRect, false, m_dpiScale);
                InvalidateRect(m_hwnd, NULL, FALSE);
            }
        }
    }

    // The same themed menu component as the dock overflow and the HUD "More"
    // menu: no native Win32 popup anywhere on the preview surface.
    OpenThemedMenu(GetContextMenuItems(),
                   D2D1::RectF(pt.x, pt.y, pt.x + 1.0f, pt.y), false, true);
}

bool AppWindow::LoadModel(const std::wstring& path) {
    CloseModel();
    if (!m_model.Open(path)) return false;

    m_docType = DocumentType::Model;
    m_showSidebar = false;
    if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
    m_model.FitCamera(m_modelCam);
    m_modelDirty = true;

    const ModelInfo& info = m_model.Info();
    WCHAR badge[160];
    const wchar_t* tris = L"triangles";
    if (info.triangles == 1) tris = L"triangle";
    if (info.isPointCloud) {
        swprintf_s(badge, L"%s  %llu POINTS", info.formatName.c_str(),
                   (unsigned long long)info.vertices);
    } else {
        swprintf_s(badge, L"%s  %llu %s", info.formatName.c_str(),
                   (unsigned long long)info.triangles, tris);
    }
    m_formatBadgeText = badge;
    m_isFitMode = true;

    float dx = info.maxX - info.minX, dy = info.maxY - info.minY, dz = info.maxZ - info.minZ;
    int w = 900, h = 680;
    if (dx > 0 && dy > 0 && dz > 0) {
        float aspect = dx / (std::max)(dy, 1e-3f);
        w = 900;
        h = (int)std::clamp(900.0f / (std::max)(aspect, 0.55f), 520.0f, 980.0f);
    }
    AdaptWindowToMedia(w, h);
    InvalidateRect(m_hwnd, NULL, FALSE);
    return true;
}

void AppWindow::CloseModel() {
    m_model.Close();
    SafeRelease(m_modelBitmap);
    m_modelBitmapW = 0;
    m_modelBitmapH = 0;
    m_modelDirty = true;
}

void AppWindow::ResetModelView() {
    if (m_docType != DocumentType::Model) return;
    m_model.FitCamera(m_modelCam);
    InvalidateModelFrame();
    ShowToast(L"View reset");
}

void AppWindow::InvalidateModelFrame() {
    m_modelDirty = true;
    m_modelLastInteraction = GetTickCount64();
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::RenderModelFrame(int pixelW, int pixelH, bool interactive) {
    if (!m_model.IsLoaded() || pixelW <= 0 || pixelH <= 0) return;
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    ModelRenderOptions opts;
    opts.width = pixelW;
    opts.height = pixelH;
    opts.supersample = interactive ? 1 : 2;
    opts.smoothShading = m_modelSmooth && !(m_model.Info().formatName == L"STL");
    if (!m_modelSmooth) opts.smoothShading = false;
    opts.wireframe = m_modelWireframe;
    opts.grid = m_modelGrid;
    opts.studioBackground = m_modelStudio;

    std::vector<uint32_t> pixels;
    if (!m_model.Render(m_modelCam, opts, pixels)) return;

    SafeRelease(m_modelBitmap);
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f * m_dpiScale, 96.0f * m_dpiScale);
    rt->CreateBitmap(D2D1::SizeU((UINT32)pixelW, (UINT32)pixelH), pixels.data(),
                     (UINT32)pixelW * 4, props, &m_modelBitmap);
    m_modelBitmapW = pixelW;
    m_modelBitmapH = pixelH;
    m_modelDirty = false;
}

void AppWindow::RenderModel(const D2D1_RECT_F& rect) {
    if (!m_model.IsLoaded()) return;
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    const float availW = (std::max)(64.0f, rect.right - rect.left - 48.0f);
    const float availH = (std::max)(64.0f, rect.bottom - rect.top - 48.0f);

    // Interactive frames trade resolution for latency; the idle frame is crisp.
    const ULONGLONG idleMs = GetTickCount64() - m_modelLastInteraction;
    const bool interactive = m_modelDragging || m_modelPanning || idleMs < 140;

    uint64_t tris = (std::max)(m_model.TriangleCount(), (uint64_t)1);
    float budget = interactive ? 320000.0f : 900000.0f;   // shaded-ish pixels
    float scale = std::sqrt(budget / (float)tris);
    scale = std::clamp(scale, 0.45f, 1.0f);
    if (interactive) scale = (std::min)(scale, 0.85f);

    int pixelW = (int)std::clamp(availW * m_dpiScale * scale, 320.0f, 1600.0f);
    int pixelH = (int)std::clamp(availH * m_dpiScale * scale, 240.0f, 1200.0f);

    if (m_modelDirty || pixelW != m_modelBitmapW || pixelH != m_modelBitmapH || !m_modelBitmap) {
        RenderModelFrame(pixelW, pixelH, interactive);
    }
    if (!m_modelBitmap) return;

    // Always fill the available area: a lower render resolution changes the
    // bitmap size, never the framing (otherwise the viewport shrinks while the
    // camera is unchanged).
    float drawW = availW;
    float drawH = availH;
    float left = rect.left + (rect.right - rect.left) * 0.5f - drawW * 0.5f;
    float top = rect.top + (rect.bottom - rect.top) * 0.5f - drawH * 0.5f;
    D2D1_RECT_F dest = D2D1::RectF(left, top, left + drawW, top + drawH);

    if (!m_modelStudio) {
        D2D1_ROUNDED_RECT plate = D2D1::RoundedRect(
            D2D1::RectF(dest.left - 1, dest.top - 1, dest.right + 1, dest.bottom + 1), 6.0f, 6.0f);
        rt->DrawRoundedRectangle(plate, m_d2d.BrushBorderSubtle, 1.0f);
    }
    rt->DrawBitmap(m_modelBitmap, dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

    // A peek at what the model is while the chrome is hidden.
    if (m_showSidebar && false) { /* sidebar for models comes later */ }
}

void AppWindow::RenderCanvas(const D2D1_RECT_F& rect) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();

    // 0. HTML in a WebView2 child: nothing for Direct2D to paint in that area.
    if (m_docType == DocumentType::Markdown && m_html.IsActive()) {
        LayoutHtmlView();
        return;
    }

    // 0. 3D model: draws the cached rasterised frame
    if (m_docType == DocumentType::Model) {
        RenderModel(rect);
        return;
    }

    // 0. Formatted Rich Text
    if (m_docType == DocumentType::Rtf) {
        m_rtf.Render(rt, m_d2d, rect, m_dpiScale);
        std::wstring badge = m_rtf.GetFormatBadge();
        if (m_formatBadgeText != badge) m_formatBadgeText = badge;
        return;
    }

    // 1. Text & Code Documents
    if (m_docType == DocumentType::Text) {
        m_text.RenderText(rt, m_d2d, rect, m_dpiScale);
        return;
    }

    // 2. Tabular Spreadsheets (CSV / TSV)
    if (m_docType == DocumentType::Spreadsheet) {
        if (m_text.IsTableView()) {
            m_text.RenderSpreadsheet(rt, m_d2d, rect, m_dpiScale);
        } else {
            m_text.RenderText(rt, m_d2d, rect, m_dpiScale);
        }
        return;
    }

    // 3. Audio & Video
    if (m_docType == DocumentType::Media) {
        if (!m_isAudioOnly) {
            return; // Child HWND handles video surface
        }

        // --- High-Fidelity Single-Dock Audio Player Showcase ---
        float clientW = rect.right - rect.left;
        float clientH = rect.bottom - rect.top;
        float cx = rect.left + clientW / 2.0f;

        // Reserve space for the floating bottom player dock (88px)
        float dockClearance = 88.0f;
        float stageH = (std::max)(300.0f, clientH - dockClearance);
        float cy = rect.top + stageH / 2.0f;

        bool isPlaying = m_media.IsPlaying();

        // Smooth physical slide transition for vinyl disc (buttery smooth 60fps frame lerp)
        float targetSlide = isPlaying ? 58.0f : 20.0f;
        if (std::abs(targetSlide - m_audioVinylSlide) > 0.05f) {
            m_audioVinylSlide += (targetSlide - m_audioVinylSlide) * 0.16f;
        } else {
            m_audioVinylSlide = targetSlide;
        }

        // 1. Responsive Visual Sizing (Minimal, zero hard background circles)
        float artSize = std::clamp(stageH * 0.36f, 140.0f, 200.0f);
        float mediaY = cy - 80.0f;

        if (m_audioAlbumArt) {
            // Dual Composition: Album jacket on left, vinyl disc sliding out on right
            float jacketX = cx - (m_audioVinylSlide * 0.5f);
            float vinylX = jacketX + m_audioVinylSlide;
            float vinylR = artSize * 0.48f;

            // --- A. Sliding Vinyl LP Disc (behind jacket) ---
            {
                D2D1::Matrix3x2F oldXform;
                rt->GetTransform(&oldXform);
                rt->SetTransform(D2D1::Matrix3x2F::Rotation(m_audioDiscAngle, D2D1::Point2F(vinylX, mediaY)) * oldXform);

                // Vinyl outer body (#0C0C0F deep vinyl)
                D2D1_ELLIPSE discOuter = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), vinylR, vinylR);
                rt->FillEllipse(discOuter, m_d2d.BrushBg);
                rt->DrawEllipse(discOuter, m_d2d.BrushBorder, 1.2f);

                // Concentric micro-grooves
                for (float r = vinylR * 0.40f; r < vinylR - 5.0f; r += (vinylR * 0.11f)) {
                    D2D1_ELLIPSE discGroove = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), r, r);
                    rt->DrawEllipse(discGroove, m_d2d.BrushBorderSubtle, 0.6f);
                }

                // Dynamic light reflections (specular sheens at 45 deg and 225 deg)
                m_d2d.BrushActive->SetOpacity(0.06f);
                rt->DrawLine(
                    D2D1::Point2F(vinylX - vinylR * 0.85f, mediaY - vinylR * 0.85f),
                    D2D1::Point2F(vinylX + vinylR * 0.85f, mediaY + vinylR * 0.85f),
                    m_d2d.BrushActive,
                    vinylR * 0.28f
                );
                m_d2d.BrushActive->SetOpacity(0.14f);

                // Center vinyl label
                float labelR = vinylR * 0.32f;
                D2D1_ELLIPSE discLabel = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), labelR, labelR);
                rt->FillEllipse(discLabel, m_d2d.BrushCard);
                rt->DrawEllipse(discLabel, m_d2d.BrushAccent, 1.0f);

                // Brass spindle center hole
                D2D1_ELLIPSE spindle = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), 3.0f, 3.0f);
                rt->FillEllipse(spindle, m_d2d.BrushBorder);

                rt->SetTransform(oldXform);
            }

            // --- B. Front Album Jacket / Sleeve ---
            D2D1_RECT_F artRect = D2D1::RectF(
                jacketX - artSize / 2.0f,
                mediaY - artSize / 2.0f,
                jacketX + artSize / 2.0f,
                mediaY + artSize / 2.0f
            );
            D2D1_ROUNDED_RECT rArt = D2D1::RoundedRect(artRect, 14.0f, 14.0f);

            // Ambient soft diffusion shadow
            D2D1_ROUNDED_RECT artShadow = D2D1::RoundedRect(
                D2D1::RectF(artRect.left - 4.0f, artRect.top + 4.0f, artRect.right + 4.0f, artRect.bottom + 16.0f),
                16.0f, 16.0f
            );
            rt->FillRoundedRectangle(artShadow, m_d2d.BrushShadowDark);

            // Draw Album Art with rounded clip (Zero-allocation cached ID2D1BitmapBrush)
            if (!m_audioAlbumBrush && rt && m_audioAlbumArt) {
                D2D1_BITMAP_BRUSH_PROPERTIES brushProps = D2D1::BitmapBrushProperties(
                    D2D1_EXTEND_MODE_CLAMP,
                    D2D1_EXTEND_MODE_CLAMP,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
                );
                rt->CreateBitmapBrush(m_audioAlbumArt, brushProps, &m_audioAlbumBrush);
            }
            if (m_audioAlbumBrush && m_audioAlbumArt) {
                D2D1_SIZE_F bmpSize = m_audioAlbumArt->GetSize();
                if (bmpSize.width > 0.0f && bmpSize.height > 0.0f) {
                    float sx = (artRect.right - artRect.left) / bmpSize.width;
                    float sy = (artRect.bottom - artRect.top) / bmpSize.height;
                    m_audioAlbumBrush->SetTransform(
                        D2D1::Matrix3x2F::Scale(sx, sy) *
                        D2D1::Matrix3x2F::Translation(artRect.left, artRect.top)
                    );
                    rt->FillRoundedRectangle(rArt, m_audioAlbumBrush);
                }
            } else {
                rt->FillRoundedRectangle(rArt, m_d2d.BrushCard);
            }
            rt->DrawRoundedRectangle(rArt, m_d2d.BrushBorderSubtle, 1.2f);

            // Album jacket thumb notch on right edge
            D2D1_ELLIPSE thumbNotch = D2D1::Ellipse(D2D1::Point2F(artRect.right, mediaY), 7.0f, 16.0f);
            rt->DrawEllipse(thumbNotch, m_d2d.BrushBorderSubtle, 0.8f);

            m_audioArtworkRect = D2D1::RectF(artRect.left, artRect.top, vinylX + vinylR, artRect.bottom);
        } else {
            // High-Craft Minimalist 180g Vinyl Turntable
            float discR = (std::clamp)(stageH * 0.23f, 75.0f, 105.0f);
            float vinylX = cx;

            // Soft drop shadow under the vinyl disc
            D2D1_ELLIPSE discShadow = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY + 5.0f), discR + 3.0f, discR + 3.0f);
            rt->FillEllipse(discShadow, m_d2d.BrushShadowDark);

            D2D1::Matrix3x2F oldXform;
            rt->GetTransform(&oldXform);
            rt->SetTransform(D2D1::Matrix3x2F::Rotation(m_audioDiscAngle, D2D1::Point2F(vinylX, mediaY)) * oldXform);

            // Vinyl outer body (Deep Obsidian #0F0F14)
            D2D1_ELLIPSE discOuter = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), discR, discR);
            rt->FillEllipse(discOuter, m_d2d.BrushBg);
            rt->DrawEllipse(discOuter, m_d2d.BrushBorder, 1.2f);

            // Concentric precision micro-grooves
            for (float r = discR * 0.40f; r < discR - 6.0f; r += (discR * 0.09f)) {
                D2D1_ELLIPSE discGroove = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), r, r);
                rt->DrawEllipse(discGroove, m_d2d.BrushBorderSubtle, 0.6f);
            }

            // Dual specular sheen light sweeps (45 deg and 225 deg)
            m_d2d.BrushActive->SetOpacity(0.06f);
            rt->DrawLine(
                D2D1::Point2F(vinylX - discR * 0.85f, mediaY - discR * 0.85f),
                D2D1::Point2F(vinylX + discR * 0.85f, mediaY + discR * 0.85f),
                m_d2d.BrushActive,
                discR * 0.26f
            );
            rt->DrawLine(
                D2D1::Point2F(vinylX - discR * 0.70f, mediaY + discR * 0.70f),
                D2D1::Point2F(vinylX + discR * 0.70f, mediaY - discR * 0.70f),
                m_d2d.BrushActive,
                discR * 0.14f
            );
            m_d2d.BrushActive->SetOpacity(0.14f);

            // Center record label core
            float coreR = discR * 0.36f;
            D2D1_ELLIPSE discCenter = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), coreR, coreR);
            rt->FillEllipse(discCenter, m_d2d.BrushCard);
            rt->DrawEllipse(discCenter, m_d2d.BrushAccent, 1.2f);

            // Subtle inner concentric groove in label
            D2D1_ELLIPSE discInnerRing = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), coreR * 0.85f, coreR * 0.85f);
            rt->DrawEllipse(discInnerRing, m_d2d.BrushBorderSubtle, 0.8f);

            // Center vector music emblem (crisp Direct2D vector drawing)
            m_d2d.DrawIconMusic(vinylX, mediaY, coreR * 0.92f, m_d2d.BrushText);

            // Spindle chrome micro-ring
            D2D1_ELLIPSE spindle = D2D1::Ellipse(D2D1::Point2F(vinylX, mediaY), 2.2f, 2.2f);
            rt->DrawEllipse(spindle, m_d2d.BrushBorder, 0.8f);

            rt->SetTransform(oldXform);

            m_audioArtworkRect = D2D1::RectF(vinylX - discR, mediaY - discR, vinylX + discR, mediaY + discR);
        }

        // 2. Track Title & Artist Subtitle (Refined Typographic Hierarchy & Spacing)
        float discVisualR = m_audioAlbumArt ? (artSize / 2.0f) : ((std::clamp)(stageH * 0.23f, 75.0f, 105.0f));
        float titleY = mediaY + discVisualR + 24.0f; // Generous 24px clearance below disc
        float titleH = 34.0f;
        float textW = (std::min)(clientW - 64.0f, 540.0f);
        float textX = cx - textW / 2.0f;

        std::wstring displayTitle = m_fileName;
        size_t dotPos = displayTitle.rfind(L'.');
        if (dotPos != std::wstring::npos && dotPos > 0) {
            displayTitle = displayTitle.substr(0, dotPos);
        }
        // Strip leading track numbering and delimiters ("01_", "01 - ", "01 ", "01. ", etc.)
        size_t numIdx = 0;
        while (numIdx < displayTitle.length() && iswdigit(displayTitle[numIdx])) numIdx++;
        if (numIdx > 0 && numIdx < displayTitle.length()) {
            while (numIdx < displayTitle.length() && (displayTitle[numIdx] == L' ' || displayTitle[numIdx] == L'_' || displayTitle[numIdx] == L'-' || displayTitle[numIdx] == L'.')) {
                numIdx++;
            }
            if (numIdx < displayTitle.length()) {
                displayTitle = displayTitle.substr(numIdx);
            }
        }
        // Convert remaining underscores to spaces
        for (auto& ch : displayTitle) {
            if (ch == L'_') ch = L' ';
        }

        IDWriteTextLayout* titleLayout = nullptr;
        m_d2d.GetDWriteFactory()->CreateTextLayout(displayTitle.c_str(), (UINT32)displayTitle.length(),
            m_d2d.FontHero ? m_d2d.FontHero : m_d2d.FontTitle, textW, titleH, &titleLayout);
        if (titleLayout) {
            titleLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            titleLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            rt->DrawTextLayout(D2D1::Point2F(textX, titleY), titleLayout, m_d2d.BrushText);
            titleLayout->Release();
        }

        std::wstring artistLine = m_audioArtist;
        if (!m_audioAlbum.empty()) {
            if (!artistLine.empty()) artistLine += L" • ";
            artistLine += m_audioAlbum;
        }

        float nextY = titleY + titleH;

        // Only draw subtitle if actual artist / album metadata exists (no dummy text)
        if (!artistLine.empty()) {
            float subY = nextY + 8.0f;
            float subH = 20.0f;
            IDWriteTextLayout* artistLayout = nullptr;
            m_d2d.GetDWriteFactory()->CreateTextLayout(artistLine.c_str(), (UINT32)artistLine.length(),
                m_d2d.FontBody ? m_d2d.FontBody : m_d2d.FontCaption, textW, subH, &artistLayout);
            if (artistLayout) {
                artistLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                artistLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                rt->DrawTextLayout(D2D1::Point2F(textX, subY), artistLayout, 
                    m_d2d.BrushAudioSubtitle ? m_d2d.BrushAudioSubtitle : m_d2d.BrushTextMuted);
                artistLayout->Release();
            }
            nextY = subY + subH;
        }

        // 3. Precision Quality Pill Badge (Clean 16px gap below subtitle/title)
        float badgeY = nextY + 16.0f;
        std::wstring badgeText = m_formatBadgeText.empty() ? L"MP3 • AUDIO" : m_formatBadgeText;
        float badgeW = (std::clamp)(34.0f + (float)badgeText.length() * 6.8f, 108.0f, 160.0f);
        float badgeH = 22.0f;
        D2D1_RECT_F badgeRect = D2D1::RectF(cx - badgeW / 2.0f, badgeY, cx + badgeW / 2.0f, badgeY + badgeH);
        D2D1_ROUNDED_RECT rBadge = D2D1::RoundedRect(badgeRect, 11.0f, 11.0f);
        rt->FillRoundedRectangle(rBadge, m_d2d.BrushCard);
        rt->DrawRoundedRectangle(rBadge, m_d2d.BrushBorder, 1.0f);

        // Status glowing dot inside badge
        float dotCenterX = badgeRect.left + 12.0f;
        float dotCenterY = badgeY + badgeH / 2.0f;
        if (isPlaying) {
            D2D1_ELLIPSE halo = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY), 4.5f, 4.5f);
            rt->FillEllipse(halo, m_d2d.BrushAccentGlow);
            D2D1_ELLIPSE core = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY), 2.5f, 2.5f);
            rt->FillEllipse(core, m_d2d.BrushAccent);
        } else {
            D2D1_ELLIPSE dot = D2D1::Ellipse(D2D1::Point2F(dotCenterX, dotCenterY), 2.2f, 2.2f);
            rt->FillEllipse(dot, m_d2d.BrushBorder);
        }

        // Badge text
        D2D1_RECT_F badgeTextR = D2D1::RectF(badgeRect.left + 20.0f, badgeY, badgeRect.right - 8.0f, badgeY + badgeH);
        rt->DrawText(badgeText.c_str(), (UINT32)badgeText.length(), m_d2d.FontBadge, badgeTextR, 
            m_d2d.BrushAudioSubtitle ? m_d2d.BrushAudioSubtitle : m_d2d.BrushTextMuted);

        // 4. Studio Dynamic Spectrum Waveform Engine (64-Bar Multi-Band Acoustic Simulation)
        int barCount = 64;
        float barW = 2.4f;
        float barGap = 2.2f;
        float totalEqW = barCount * barW + (barCount - 1) * barGap;
        float startX = cx - totalEqW / 2.0f;
        // Guaranteed 34px clearance below badge (at least 10px-20px above tallest peak!)
        float eqBaseY = badgeY + badgeH + 34.0f;

        m_audioWaveformRect = D2D1::RectF(startX - 10.0f, eqBaseY - 26.0f, startX + totalEqW + 10.0f, eqBaseY + 22.0f);

        float pos = m_media.GetPosition();
        float curPlayedFrac = (std::clamp)(pos, 0.0f, 1.0f);
        float t = m_audioAnimTime;

        for (int i = 0; i < barCount; ++i) {
            float phase = (float)i / (float)(barCount - 1);

            // A. Deterministic Mastered Track Terrain (Peaks & Valleys)
            float terrain = 0.36f 
                + 0.24f * sinf(phase * 6.28318f * 1.5f + 0.85f) 
                + 0.16f * cosf(phase * 6.28318f * 3.4f - 1.15f)
                + 0.12f * sinf(phase * 6.28318f * 6.2f + 2.10f);
            float barNoise = (float)(((i * 37 + 17) % 23) - 11) / 46.0f;
            float baseProfile = (std::clamp)(terrain + barNoise, 0.22f, 0.95f);

            // B. Multi-Band Energetic Audio Simulation
            // Bass Kick / Sub (bars 0..14)
            float kick = powf((std::max)(0.0f, sinf(t * 4.4f)), 3.0f);
            float subBass = sinf(t * 2.2f + phase * 5.0f) * 0.35f;
            float bassEnergy = (kick * 0.75f + subBass + 0.65f);

            // Mids / Melodic Chords (bars 15..45)
            float v1 = sinf(t * 5.8f - phase * 14.0f) * 0.36f;
            float v2 = cosf(t * 3.6f + phase * 9.5f) * 0.28f;
            float v3 = sinf(t * 8.6f - phase * 20.0f) * 0.18f;
            float midEnergy = (v1 + v2 + v3 + 0.70f);

            // Treble / Transients / Hi-Hats (bars 46..63)
            float hi1 = sinf(t * 14.2f + phase * 26.0f) * 0.38f;
            float hi2 = cosf(t * 8.2f - phase * 16.0f) * 0.26f;
            float hiEnergy = (hi1 + hi2 + 0.65f);

            // Seamless crossfade across the spectrum
            float dynamicMod = 0.0f;
            if (phase < 0.22f) {
                float w = phase / 0.22f;
                dynamicMod = bassEnergy * (1.0f - w) + midEnergy * w;
            } else if (phase < 0.70f) {
                float w = (phase - 0.22f) / 0.48f;
                dynamicMod = midEnergy * (1.0f - w) + hiEnergy * w;
            } else {
                float w = (phase - 0.70f) / 0.30f;
                dynamicMod = hiEnergy * (1.0f - w) + (hiEnergy * 0.8f + subBass * 0.2f) * w;
            }
            dynamicMod = (std::clamp)(dynamicMod, 0.15f, 1.45f);

            // C. Studio Positive Crest & Softer Negative Reflection
            float activeTop = 4.0f + baseProfile * dynamicMod * 20.0f;
            float targetTop = isPlaying ? activeTop : (2.5f + baseProfile * 8.5f);
            float targetBottom = isPlaying ? (activeTop * 0.62f) : (targetTop * 0.55f);

            // D. Ballistic Spring Physics (Punchy attack, smooth analog decay)
            float attackDecayTop = (targetTop > m_audioVisualizerBars[i]) ? 0.44f : 0.18f;
            m_audioVisualizerBars[i] += (targetTop - m_audioVisualizerBars[i]) * attackDecayTop;

            float attackDecayBottom = (targetBottom > m_audioVisualizerBottom[i]) ? 0.42f : 0.16f;
            m_audioVisualizerBottom[i] += (targetBottom - m_audioVisualizerBottom[i]) * attackDecayBottom;

            float bx = startX + (float)i * (barW + barGap);
            float topH = m_audioVisualizerBars[i];
            float botH = m_audioVisualizerBottom[i];

            D2D1_ROUNDED_RECT barR = D2D1::RoundedRect(
                D2D1::RectF(bx, eqBaseY - topH, bx + barW, eqBaseY + botH),
                1.2f, 1.2f
            );

            float barFrac = (float)i / (float)(barCount - 1);
            bool isPlayed = (barFrac <= curPlayedFrac);
            bool isPlayhead = (std::abs(barFrac - curPlayedFrac) <= (1.2f / (float)barCount));
            bool isHovered = (m_audioHoverFrac >= 0.0f && barFrac <= m_audioHoverFrac && !isPlayed);

            ID2D1Brush* barBrush = nullptr;
            if (isPlayhead) {
                barBrush = m_d2d.BrushAudioWavePlayhead ? (ID2D1Brush*)m_d2d.BrushAudioWavePlayhead : (ID2D1Brush*)m_d2d.BrushAccent;
            } else if (isPlayed) {
                barBrush = m_d2d.BrushAudioWavePlayed ? (ID2D1Brush*)m_d2d.BrushAudioWavePlayed : (ID2D1Brush*)m_d2d.BrushAccent;
            } else if (isHovered) {
                barBrush = m_d2d.BrushAccentGlow ? (ID2D1Brush*)m_d2d.BrushAccentGlow : (ID2D1Brush*)m_d2d.BrushActive;
            } else {
                barBrush = m_d2d.BrushAudioWaveUnplayed ? (ID2D1Brush*)m_d2d.BrushAudioWaveUnplayed : (ID2D1Brush*)m_d2d.BrushBorderSubtle;
            }

            rt->FillRoundedRectangle(barR, barBrush);
        }

        return;
    }

    // 4. Vector Graphics (.svg)
    if (m_docType == DocumentType::Svg) {
        m_svg.Render(rt, rect, m_zoom, m_panX, m_panY);
        return;
    }

    // 5. Typographic Fonts (.ttf, .otf, .woff, .woff2)
    if (m_docType == DocumentType::Font) {
        m_font.Render(rt, m_d2d, rect, m_dpiScale);
        return;
    }

    // 6. Folders / Directories
    if (m_docType == DocumentType::Folder) {
        m_folder.Render(rt, m_d2d, rect, m_dpiScale);
        return;
    }

    // 6.4 Comic pages
    if (m_docType == DocumentType::Comic) {
        m_comic.Render(rt, m_d2d, rect, m_dpiScale);
        return;
    }

    // 6.5 Office / OpenDocument text
    if (m_docType == DocumentType::OfficeDoc) {
        m_office.Render(rt, m_d2d, rect, m_dpiScale);
        return;
    }

    // 7. Markdown Documents & Jupyter Notebooks (.md, .ipynb)
    if (m_docType == DocumentType::Markdown || m_docType == DocumentType::Notebook) {
        m_md.Render(rt, m_d2d, rect, m_dpiScale);
        return;
    }

    // 8. System Binaries, Shortcuts & Certificates
    if (m_docType == DocumentType::Binary || m_docType == DocumentType::Shortcut || m_docType == DocumentType::Certificate) {
        int hoveredId = 0;
        if (m_hoveredButtonId == BTN_SYSTEM_PRIMARY) hoveredId = 1001;
        else if (m_hoveredButtonId == BTN_SYSTEM_SECONDARY) hoveredId = 1002;
        m_system.Render(rt, m_d2d, rect, m_dpiScale, hoveredId);
        return;
    }

    ID2D1Bitmap* bitmap = (m_docType == DocumentType::Image) ? m_imageBitmap : ((m_docType == DocumentType::Pdf) ? m_pdfPageBitmap : m_officeBitmap);
    if (!bitmap) return;

    bool useContentTrim = (m_docType == DocumentType::Image && m_hasDetectedContentBounds && m_trimBlackBars);
    float docW = 0.0f, docH = 0.0f;
    if (useContentTrim) {
        docW = m_contentBounds.right - m_contentBounds.left;
        docH = m_contentBounds.bottom - m_contentBounds.top;
    } else if (m_docType == DocumentType::Image) {
        docW = (float)m_imageWidth;
        docH = (float)m_imageHeight;
    } else if (m_docType == DocumentType::Office) {
        docW = (float)m_officeWidth;
        docH = (float)m_officeHeight;
    } else {
        docW = m_pdfPageWidth;
        docH = m_pdfPageHeight;
    }

    float targetW = docW * m_zoom;
    float targetH = docH * m_zoom;

    float canvasCenterX = rect.left + (rect.right - rect.left) / 2.0f;
    float canvasCenterY = rect.top + (rect.bottom - rect.top) / 2.0f;

    float destLeft = canvasCenterX - (targetW / 2.0f) + m_panX;
    float destTop = canvasCenterY - (targetH / 2.0f) + m_panY;
    D2D1_RECT_F destRect = D2D1::RectF(destLeft, destTop, destLeft + targetW, destTop + targetH);

    // Apply rotation around center of document
    D2D1_POINT_2F rotCenter = D2D1::Point2F(destLeft + targetW / 2.0f, destTop + targetH / 2.0f);
    D2D1::Matrix3x2F rotMatrix = D2D1::Matrix3x2F::Rotation((float)m_rotation, rotCenter);
    rt->SetTransform(rotMatrix);

    // Drop shadow: paper shadow for PDF, subtle shadow for floating/panned images
    if (m_docType == DocumentType::Pdf) {
        D2D1_ROUNDED_RECT ambShadow = D2D1::RoundedRect(
            D2D1::RectF(destRect.left - 6.0f, destRect.top + 2.0f, destRect.right + 6.0f, destRect.bottom + 14.0f), 6.0f, 6.0f);
        rt->FillRoundedRectangle(ambShadow, m_d2d.BrushShadowSoft);

        D2D1_ROUNDED_RECT conShadow = D2D1::RoundedRect(
            D2D1::RectF(destRect.left - 2.0f, destRect.top, destRect.right + 2.0f, destRect.bottom + 5.0f), 4.0f, 4.0f);
        rt->FillRoundedRectangle(conShadow, m_d2d.BrushShadowDark);
    } else if (destRect.left > rect.left + 4.0f || destRect.top > rect.top + 4.0f) {
        D2D1_ROUNDED_RECT ambShadow = D2D1::RoundedRect(
            D2D1::RectF(destRect.left - 4.0f, destRect.top + 2.0f, destRect.right + 4.0f, destRect.bottom + 8.0f), 4.0f, 4.0f);
        rt->FillRoundedRectangle(ambShadow, m_d2d.BrushShadowSoft);
    }

    // Draw the image / page
    if (useContentTrim) {
        rt->DrawBitmap(bitmap, destRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &m_contentBounds);
    } else {
        rt->DrawBitmap(bitmap, destRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }

    // 1px crisp outline border only for PDF or floating image
    if (m_docType == DocumentType::Pdf || destRect.left > rect.left + 4.0f || destRect.top > rect.top + 4.0f) {
        rt->DrawRectangle(destRect, m_d2d.BrushBorderSubtle, 1.0f);
    }

    // PDF Text Selection
    if (m_docType == DocumentType::Pdf && m_selStartIndex >= 0 && m_selEndIndex >= 0 && m_selStartIndex != m_selEndIndex) {
        std::vector<D2D1_RECT_F> selRects = m_pdf.GetSelectionRects(m_selStartIndex, m_selEndIndex);
        for (const auto& r : selRects) {
            float sLeft = destLeft + (r.left / m_pdfPageWidth) * targetW;
            float sRight = destLeft + (r.right / m_pdfPageWidth) * targetW;
            float sTop = destTop + (1.0f - r.top / m_pdfPageHeight) * targetH;
            float sBottom = destTop + (1.0f - r.bottom / m_pdfPageHeight) * targetH;
            rt->FillRectangle(D2D1::RectF(sLeft, sTop, sRight, sBottom), m_d2d.BrushSelection);
        }
    }

    // In-Document Search Highlights
    if (m_docType == DocumentType::Pdf && !m_searchMatches.empty()) {
        for (size_t mi = 0; mi < m_searchMatches.size(); mi++) {
            const auto& sm = m_searchMatches[mi];
            if (sm.pageIndex == m_currentPage) {
                bool isActive = ((int)mi == m_currentMatchIndex);
                for (const auto& r : sm.rects) {
                    float sLeft = destLeft + (r.left / m_pdfPageWidth) * targetW;
                    float sRight = destLeft + (r.right / m_pdfPageWidth) * targetW;
                    float sTop = destTop + (1.0f - r.top / m_pdfPageHeight) * targetH;
                    float sBottom = destTop + (1.0f - r.bottom / m_pdfPageHeight) * targetH;
                    D2D1_RECT_F mBox = D2D1::RectF(sLeft, sTop, sRight, sBottom);
                    if (isActive) {
                        rt->FillRectangle(mBox, m_d2d.BrushActiveMatch);
                        rt->DrawRectangle(mBox, m_d2d.BrushAccent, 1.2f);
                    } else {
                        rt->FillRectangle(mBox, m_d2d.BrushHighlight);
                    }
                }
            }
        }
    }

    // Reset transform
    rt->SetTransform(D2D1::Matrix3x2F::Identity());

    // Screen-space HUD overlays
    if (m_isCropActive) {
        RenderCropOverlay(rect);
    }
}

void AppWindow::RenderSearchBar(const D2D1_RECT_F& canvasRect) {
    if (!m_showSearch || m_docType != DocumentType::Pdf) {
        m_searchBarRect = {};
        m_searchPrevBtn = {};
        m_searchNextBtn = {};
        m_searchCloseBtn = {};
        return;
    }
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    float availW = canvasRect.right - canvasRect.left;
    float barW = (std::min)(340.0f, availW - 24.0f);
    float barH = 38.0f;
    float barX = canvasRect.right - barW - 14.0f;
    if (barX < canvasRect.left + 12.0f) barX = canvasRect.left + 12.0f;

    // Anchor cleanly below the top dock pill
    float dockBottom = (m_topDockRect.bottom > 0.0f) ? m_topDockRect.bottom : 0.0f;
    float barY = (std::max)(dockBottom + 10.0f, canvasRect.top + 14.0f);

    m_searchBarRect = D2D1::RectF(barX, barY, barX + barW, barY + barH);
    D2D1_ROUNDED_RECT barR = D2D1::RoundedRect(m_searchBarRect, 8.0f, 8.0f);

    // Drop shadow
    D2D1_ROUNDED_RECT shadowR = D2D1::RoundedRect(
        D2D1::RectF(barX - 4.0f, barY + 2.0f, barX + barW + 4.0f, barY + barH + 8.0f), 10.0f, 10.0f);
    rt->FillRoundedRectangle(shadowR, m_d2d.BrushShadowSoft);

    // Surface & Border
    rt->FillRoundedRectangle(barR, m_d2d.BrushCard);
    rt->DrawRoundedRectangle(barR, m_d2d.BrushAccentGlow, 1.2f);

    // Search Icon
    float iconCx = barX + 20.0f;
    float iconCy = barY + barH / 2.0f;
    m_d2d.DrawIconSearch(iconCx, iconCy, 14.0f, m_d2d.BrushAccent);

    // Query text / placeholder
    float textX = barX + 36.0f;
    float textW = (std::max)(60.0f, barW - 190.0f);
    D2D1_RECT_F textR = D2D1::RectF(textX, barY + 9.0f, textX + textW, barY + barH);

    if (m_searchQuery.empty()) {
        const WCHAR* placeholder = L"Find in document...";
        rt->DrawText(placeholder, (UINT32)wcslen(placeholder), m_d2d.FontCaption, textR, m_d2d.BrushTextMuted);
    } else {
        rt->DrawText(m_searchQuery.c_str(), (UINT32)m_searchQuery.length(), m_d2d.FontBody, textR, m_d2d.BrushText);
    }

    // Match count pill: e.g. "2 of 9" or "0 found"
    float pillX = textX + textW + 4.0f;
    float pillW = 68.0f;
    float pillH = 22.0f;
    float pillY = barY + (barH - pillH) / 2.0f;

    if (!m_searchQuery.empty()) {
        D2D1_ROUNDED_RECT pillR = D2D1::RoundedRect(D2D1::RectF(pillX, pillY, pillX + pillW, pillY + pillH), 4.0f, 4.0f);
        WCHAR countBuf[32];
        if (m_searchMatches.empty()) {
            wcscpy_s(countBuf, L"0 found");
            rt->FillRoundedRectangle(pillR, m_d2d.BrushBorderSubtle);
            D2D1_RECT_F pTextR = D2D1::RectF(pillX, pillY + 3.0f, pillX + pillW, pillY + pillH);
            rt->DrawText(countBuf, (UINT32)wcslen(countBuf), m_d2d.FontBadge, pTextR, m_d2d.BrushTextMuted);
        } else {
            swprintf_s(countBuf, L"%d of %d", m_currentMatchIndex + 1, (int)m_searchMatches.size());
            rt->FillRoundedRectangle(pillR, m_d2d.BrushCardSelected);
            rt->DrawRoundedRectangle(pillR, m_d2d.BrushAccent, 1.0f);
            D2D1_RECT_F pTextR = D2D1::RectF(pillX, pillY + 3.0f, pillX + pillW, pillY + pillH);
            rt->DrawText(countBuf, (UINT32)wcslen(countBuf), m_d2d.FontBadge, pTextR, m_d2d.BrushAccent);
        }
    }

    // Prev / Next Chevron buttons and Close button
    float btnSize = 24.0f;
    float btnY = barY + (barH - btnSize) / 2.0f;

    float prevX = barX + barW - 74.0f;
    m_searchPrevBtn = D2D1::RectF(prevX, btnY, prevX + 22.0f, btnY + btnSize);
    DrawIconButton(m_searchPrevBtn, ICON_CHEVRON_LEFT, BTN_SEARCH_PREV, !m_searchMatches.empty());

    float nextX = prevX + 24.0f;
    m_searchNextBtn = D2D1::RectF(nextX, btnY, nextX + 22.0f, btnY + btnSize);
    DrawIconButton(m_searchNextBtn, ICON_CHEVRON_RIGHT, BTN_SEARCH_NEXT, !m_searchMatches.empty());

    float closeX = nextX + 24.0f;
    m_searchCloseBtn = D2D1::RectF(closeX, btnY, closeX + 22.0f, btnY + btnSize);
    if (m_hoveredButtonId == BTN_SEARCH_CLOSE) {
        D2D1_ROUNDED_RECT clR = D2D1::RoundedRect(m_searchCloseBtn, 4.0f, 4.0f);
        rt->FillRoundedRectangle(clR, m_d2d.BrushHover);
    }
    float cx = m_searchCloseBtn.left + 11.0f;
    float cy = m_searchCloseBtn.top + 12.0f;
    m_d2d.DrawIconClose(cx, cy, 12.0f, m_d2d.BrushTextMuted);

    if (!m_showSearch) {
        m_searchBarRect = {};
        m_searchPrevBtn = {};
        m_searchNextBtn = {};
        m_searchCloseBtn = {};
    }
}

void AppWindow::RenderCropOverlay(const D2D1_RECT_F& canvasRect) {
    if (!m_isCropActive || m_docType != DocumentType::Image || m_imageWidth == 0 || m_imageHeight == 0) return;
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    float targetW = (float)m_imageWidth * m_zoom;
    float targetH = (float)m_imageHeight * m_zoom;
    float canvasCenterX = canvasRect.left + (canvasRect.right - canvasRect.left) / 2.0f;
    float canvasCenterY = canvasRect.top + (canvasRect.bottom - canvasRect.top) / 2.0f;
    float destLeft = canvasCenterX - (targetW / 2.0f) + m_panX;
    float destTop = canvasCenterY - (targetH / 2.0f) + m_panY;
    float destRight = destLeft + targetW;
    float destBottom = destTop + targetH;

    // Map m_cropRect (image space) to screen coordinates
    float cLeft = destLeft + (m_cropRect.left / (float)m_imageWidth) * targetW;
    float cTop = destTop + (m_cropRect.top / (float)m_imageHeight) * targetH;
    float cRight = destLeft + (m_cropRect.right / (float)m_imageWidth) * targetW;
    float cBottom = destTop + (m_cropRect.bottom / (float)m_imageHeight) * targetH;

    // Clamp
    cLeft = (std::max)(cLeft, destLeft);
    cTop = (std::max)(cTop, destTop);
    cRight = (std::min)(cRight, destRight);
    cBottom = (std::min)(cBottom, destBottom);

    // 1. Dim 4 outer regions
    rt->FillRectangle(D2D1::RectF(destLeft, destTop, destRight, cTop), m_d2d.BrushCropOverlay);
    rt->FillRectangle(D2D1::RectF(destLeft, cBottom, destRight, destBottom), m_d2d.BrushCropOverlay);
    rt->FillRectangle(D2D1::RectF(destLeft, cTop, cLeft, cBottom), m_d2d.BrushCropOverlay);
    rt->FillRectangle(D2D1::RectF(cRight, cTop, destRight, cBottom), m_d2d.BrushCropOverlay);

    // 2. Crop border
    D2D1_RECT_F cropBox = D2D1::RectF(cLeft, cTop, cRight, cBottom);
    rt->DrawRectangle(cropBox, m_d2d.BrushText, 1.5f);

    // 3. Rule of Thirds grid lines
    float w = cRight - cLeft;
    float h = cBottom - cTop;
    if (w > 30.0f && h > 30.0f) {
        float x1 = cLeft + w / 3.0f;
        float x2 = cLeft + 2.0f * w / 3.0f;
        float y1 = cTop + h / 3.0f;
        float y2 = cTop + 2.0f * h / 3.0f;

        rt->DrawLine(D2D1::Point2F(x1, cTop), D2D1::Point2F(x1, cBottom), m_d2d.BrushBorderSubtle, 1.0f);
        rt->DrawLine(D2D1::Point2F(x2, cTop), D2D1::Point2F(x2, cBottom), m_d2d.BrushBorderSubtle, 1.0f);
        rt->DrawLine(D2D1::Point2F(cLeft, y1), D2D1::Point2F(cRight, y1), m_d2d.BrushBorderSubtle, 1.0f);
        rt->DrawLine(D2D1::Point2F(cLeft, y2), D2D1::Point2F(cRight, y2), m_d2d.BrushBorderSubtle, 1.0f);
    }

    // 4. Corner Handles (10x10 white square pills)
    float hs = 10.0f;
    auto drawHandle = [&](float x, float y) {
        D2D1_RECT_F hr = D2D1::RectF(x - hs/2, y - hs/2, x + hs/2, y + hs/2);
        rt->FillRectangle(hr, m_d2d.BrushText);
        rt->DrawRectangle(hr, m_d2d.BrushBg, 1.0f);
    };
    drawHandle(cLeft, cTop);         // 1: LT
    drawHandle(cRight, cTop);        // 2: RT
    drawHandle(cRight, cBottom);     // 3: RB
    drawHandle(cLeft, cBottom);      // 4: LB

    // 5. Dimension & Action pill floating below crop box
    WCHAR dimBuf[64];
    int curW = (int)std::abs(m_cropRect.right - m_cropRect.left);
    int curH = (int)std::abs(m_cropRect.bottom - m_cropRect.top);
    swprintf_s(dimBuf, L"%d × %d px   •   Enter to Save   •   Esc to Cancel", curW, curH);

    float pillW = (std::min)(340.0f, canvasRect.right - canvasRect.left - 20.0f);
    float pillH = 30.0f;
    float pillX = cLeft + (w - pillW) / 2.0f;
    if (pillX < canvasRect.left + 10.0f) pillX = canvasRect.left + 10.0f;
    if (pillX + pillW > canvasRect.right - 10.0f) pillX = canvasRect.right - pillW - 10.0f;
    float pillY = cBottom + 12.0f;
    if (pillY + pillH > canvasRect.bottom - 10.0f) {
        pillY = cTop - pillH - 12.0f;
    }

    D2D1_ROUNDED_RECT pillR = D2D1::RoundedRect(D2D1::RectF(pillX, pillY, pillX + pillW, pillY + pillH), 15.0f, 15.0f);
    rt->FillRoundedRectangle(pillR, m_d2d.BrushCard);
    rt->DrawRoundedRectangle(pillR, m_d2d.BrushBorder, 1.0f);
    D2D1_RECT_F textR = D2D1::RectF(pillX, pillY + 6.0f, pillX + pillW, pillY + pillH);
    rt->DrawText(dimBuf, (UINT32)wcslen(dimBuf), m_d2d.FontCaption, textR, m_d2d.BrushText);
}

// ---------------------------------------------------------------------------
// Update sheet: what's new, download consent and install-on-close.
// ---------------------------------------------------------------------------

void AppWindow::SetShowUpdateSheet(bool show) {
    m_showUpdateSheet = show;
    m_updateNotesScroll = 0.0f;
    if (show) {
        EnsureAnimTimer();
        m_showSettings = false;          // never stack modals
        m_settingsAnim = 0.0f;
        CloseThemedMenu();
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::StartUpdateDownload() {
    if (m_updater.GetState() != UpdateState::UpdateAvailable) return;
    m_updater.DownloadUpdateAsync(
        [this](int pct) {
            PostMessageW(m_hwnd, WM_UPDATE_DL_PROGRESS, 0, (LPARAM)pct);
        },
        [this](bool ok, const std::wstring&) {
            PostMessageW(m_hwnd, WM_UPDATE_DL_DONE, ok ? 1 : 0, 0);
        });
}

void AppWindow::SetInstallOnClose(bool enable) {
    m_installOnClose = enable;
    SaveGeneralSettings();
    if (enable) {
        ShowToast(L"WinPreview will install the update when you exit.");
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::RenderUpdateSheet(const D2D1_RECT_F& canvasRect) {
    if (!m_showUpdateSheet && m_updateSheetAnim <= 0.005f) {
        m_updateSheetRect = {};
        m_updateSheetPrimary = {};
        m_updateSheetSecondary = {};
        m_updateSheetTertiary = {};
        m_updateSheetClose = {};
        return;
    }
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    const float anim = (std::clamp)(m_updateSheetAnim, 0.0f, 1.0f);
    if (!m_showUpdateSheet) {
        m_updateSheetPrimary = {};
        m_updateSheetSecondary = {};
        m_updateSheetTertiary = {};
        m_updateSheetClose = {};
    }

    // Backdrop
    m_d2d.BrushShadowDark->SetOpacity(0.62f * anim);
    rt->FillRectangle(canvasRect, m_d2d.BrushShadowDark);
    m_d2d.BrushShadowDark->SetOpacity(0.40f);

    const float availW = canvasRect.right - canvasRect.left;
    const float availH = canvasRect.bottom - canvasRect.top;
    const float w = std::floor((std::min)(560.0f, availW - 40.0f) + 0.5f);
    const float h = std::floor((std::min)(430.0f, availH - 80.0f) + 0.5f);
    const float x = std::floor(canvasRect.left + (availW - w) / 2.0f + 0.5f);
    const float y = std::floor(canvasRect.top + (availH - h) / 2.0f + (1.0f - anim) * 10.0f + 0.5f);
    m_updateSheetRect = D2D1::RectF(x, y, x + w, y + h);

    D2D1_ROUNDED_RECT card = D2D1::RoundedRect(m_updateSheetRect, 16.0f, 16.0f);
    m_d2d.BrushCard->SetOpacity(anim);
    rt->FillRoundedRectangle(card, m_d2d.BrushCard);
    m_d2d.BrushCard->SetOpacity(1.0f);
    if (m_d2d.BrushBorderSubtle) {
        rt->DrawRoundedRectangle(card, m_d2d.BrushBorderSubtle, 1.0f);
    }

    const UpdateInfo info = m_updater.GetUpdateInfo();
    const UpdateState state = m_updater.GetState();

    // Title + meta
    std::wstring title = L"WinPreview " + info.remoteVersion;
    rt->DrawText(title.c_str(), (UINT32)title.length(),
                 m_d2d.FontTitle ? m_d2d.FontTitle : m_d2d.FontButton,
                 D2D1::RectF(x + 24.0f, y + 20.0f, x + w - 56.0f, y + 48.0f), m_d2d.BrushText);

    double mb = (double)info.installerSize / (1024.0 * 1024.0);
    WCHAR meta[192];
    swprintf_s(meta, L"%.1f MB  ·  %s  ·  %s channel%s",
               mb,
               info.releaseDate.empty() ? L"new release" : info.releaseDate.c_str(),
               info.channel.c_str(),
               m_isPortable ? L"  ·  portable copy" : L"");
    rt->DrawText(meta, (UINT32)wcslen(meta),
                 m_d2d.FontCaption ? m_d2d.FontCaption : m_d2d.FontButton,
                 D2D1::RectF(x + 24.0f, y + 48.0f, x + w - 24.0f, y + 68.0f),
                 m_d2d.BrushTextMuted);

    // Close
    m_updateSheetClose = D2D1::RectF(x + w - 40.0f, y + 12.0f, x + w - 12.0f, y + 40.0f);
    if (m_hoveredButtonId == BTN_UPDATE_CLOSE) {
        D2D1_ROUNDED_RECT closeR = D2D1::RoundedRect(m_updateSheetClose, 6.0f, 6.0f);
        rt->FillRoundedRectangle(closeR, m_d2d.BrushHover);
    }
    m_d2d.DrawIconClose(m_updateSheetClose.left + 14.0f, m_updateSheetClose.top + 14.0f, 12.0f,
        (m_hoveredButtonId == BTN_UPDATE_CLOSE) ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted);

    // Footer buttons (layout first so the notes know how much room they get).
    const float btnH = 40.0f;
    const float btnY = y + h - 32.0f - btnH / 2.0f;
    struct Action { std::wstring label; D2D1_RECT_F rect; int id; bool primary; bool enabled; };
    std::vector<Action> actions;
    if (state == UpdateState::Downloading) {
        actions.push_back({ L"Cancel", {}, BTN_UPDATE_SECONDARY, false, true });
    } else if (state == UpdateState::Downloaded) {
        actions.push_back({ L"Restart now", {}, BTN_UPDATE_PRIMARY, true, true });
        actions.push_back({ L"Install when I exit", {}, BTN_UPDATE_SECONDARY, false, true });
        actions.push_back({ L"Later", {}, BTN_UPDATE_TERTIARY, false, true });
    } else if (state == UpdateState::Failed) {
        actions.push_back({ L"Try again", {}, BTN_UPDATE_PRIMARY, true, true });
        actions.push_back({ L"Later", {}, BTN_UPDATE_SECONDARY, false, true });
    } else if (m_isPortable) {
        actions.push_back({ L"Download portable build", {}, BTN_UPDATE_PRIMARY, true, true });
        actions.push_back({ L"Later", {}, BTN_UPDATE_SECONDARY, false, true });
        actions.push_back({ L"Skip this version", {}, BTN_UPDATE_TERTIARY, false, true });
    } else {
        actions.push_back({ L"Update now", {}, BTN_UPDATE_PRIMARY, true, true });
        actions.push_back({ L"Later", {}, BTN_UPDATE_SECONDARY, false, true });
        actions.push_back({ L"Skip this version", {}, BTN_UPDATE_TERTIARY, false, true });
    }

    // Buttons grow with their label so longer actions ("Download portable build")
    // are never clipped inside the pill.
    auto actionWidth = [](const Action& a) {
        float base = a.primary ? 150.0f : 140.0f;
        float needed = 28.0f + (float)a.label.length() * 8.0f;
        return (std::max)(base, needed);
    };
    float totalW = 0.0f;
    for (size_t i = 0; i < actions.size(); ++i) {
        totalW += (i > 0 ? 10.0f : 0.0f) + actionWidth(actions[i]);
    }

    // Narrow windows stack the actions instead of letting them overflow the card.
    const bool stacked = (totalW > w - 32.0f);
    float stackY = y + h - 24.0f - (float)actions.size() * btnH - (float)(actions.size() - 1) * 8.0f;

    // Notes body: the release notes are plain text; the server sends Markdown
    // and the first screenful is displayed with wrapping.
    std::wstring notes = info.notes.empty() ? info.changelog : info.notes;
    if (notes.empty()) notes = L"A new version of WinPreview is ready to install.";
    float notesBottom = stacked ? (stackY - 16.0f) : (y + h - 92.0f);
    D2D1_RECT_F notesRect = D2D1::RectF(x + 24.0f, y + 80.0f, x + w - 24.0f, notesBottom);
    m_updateSheetNotes = notesRect;
    if (notesRect.bottom > notesRect.top + 24.0f) {
        // Rough line estimate is enough to bound the wheel; DrawText handles the
        // real wrapping. The text is drawn into an upward-shifted rect and clipped
        // to the viewport so long notes scroll instead of hiding.
        const float viewH = notesRect.bottom - notesRect.top;
        const float approxLineH = 22.0f;
        const float charsPerLine = std::max(16.0f, (notesRect.right - notesRect.left) / 7.2f);
        const float approxLines = std::ceil((float)notes.size() / charsPerLine);
        m_updateNotesMaxScroll = std::max(0.0f, approxLines * approxLineH - viewH);
        m_updateNotesScroll = (std::clamp)(m_updateNotesScroll, 0.0f, m_updateNotesMaxScroll);

        rt->PushAxisAlignedClip(notesRect, D2D1_ANTIALIAS_MODE_ALIASED);
        D2D1_RECT_F drawRect = D2D1::RectF(notesRect.left, notesRect.top - m_updateNotesScroll,
                                           notesRect.right, notesRect.top - m_updateNotesScroll + approxLines * approxLineH + 40.0f);
        rt->DrawText(notes.c_str(), (UINT32)notes.length(),
                     m_d2d.FontBody ? m_d2d.FontBody : m_d2d.FontCaption,
                     drawRect, m_d2d.BrushText);
        rt->PopAxisAlignedClip();

        if (m_updateNotesMaxScroll > 1.0f) {
            // Hairline track + thumb on the right edge of the viewport.
            const float trackW = 3.0f;
            const float trackX = notesRect.right + 6.0f;
            D2D1_RECT_F track = D2D1::RectF(trackX, notesRect.top, trackX + trackW, notesRect.bottom);
            if (m_d2d.BrushBorderSubtle) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(track, 1.5f, 1.5f), m_d2d.BrushBorderSubtle);
            }
            float frac = viewH / (viewH + m_updateNotesMaxScroll);
            float thumbH = std::max(24.0f, viewH * frac);
            float thumbY = notesRect.top + (viewH - thumbH) * (m_updateNotesScroll / m_updateNotesMaxScroll);
            D2D1_RECT_F thumb = D2D1::RectF(trackX, thumbY, trackX + trackW, thumbY + thumbH);
            if (m_d2d.BrushTextMuted) {
                rt->FillRoundedRectangle(D2D1::RoundedRect(thumb, 1.5f, 1.5f), m_d2d.BrushTextMuted);
            }
        }
    }

    float curX = stacked ? (x + 24.0f) : std::floor(x + (w - totalW) / 2.0f + 0.5f);
    D2D1_RECT_F* slots[3] = { &m_updateSheetPrimary, &m_updateSheetSecondary, &m_updateSheetTertiary };
    for (size_t i = 0; i < actions.size(); ++i) {
        float bw = stacked ? (w - 48.0f) : actionWidth(actions[i]);
        float ry = stacked ? (stackY + (float)i * (btnH + 8.0f)) : btnY;
        D2D1_RECT_F r = D2D1::RectF(curX, ry, curX + bw, ry + btnH);
        *slots[i] = r;
        if (!stacked) curX += bw + 10.0f;

        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 20.0f, 20.0f);
        const bool hovered = (m_hoveredButtonId == (i == 0 ? BTN_UPDATE_PRIMARY : (i == 1 ? BTN_UPDATE_SECONDARY : BTN_UPDATE_TERTIARY)));
        if (actions[i].primary) {
            rt->FillRoundedRectangle(rr, m_d2d.BrushAccent);
            if (hovered) rt->DrawRoundedRectangle(rr, m_d2d.BrushText, 1.2f);
        } else {
            rt->FillRoundedRectangle(rr, m_d2d.BrushChipBg ? m_d2d.BrushChipBg : m_d2d.BrushCard);
            if (m_d2d.BrushChipBorder) rt->DrawRoundedRectangle(rr, m_d2d.BrushChipBorder, 1.0f);
            if (hovered) rt->DrawRoundedRectangle(rr, m_d2d.BrushTextMuted, 1.0f);
        }
        IDWriteTextFormat* btnFont = m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption;
        rt->DrawText(actions[i].label.c_str(), (UINT32)actions[i].label.length(), btnFont, r,
                     m_d2d.BrushText);
    }
    if (actions.size() < 3) {
        if (actions.size() < 1) m_updateSheetPrimary = {};
        if (actions.size() < 2) m_updateSheetSecondary = {};
        m_updateSheetTertiary = {};
    }

    // Download progress inside the sheet.
    if (state == UpdateState::Downloading) {
        float pct = (float)m_updater.GetDownloadProgress() / 100.0f;
        float barY = stacked ? (stackY - 40.0f) : (y + h - 108.0f);
        D2D1_RECT_F bar = D2D1::RectF(x + 24.0f, barY, x + w - 24.0f, barY + 8.0f);
        D2D1_ROUNDED_RECT track = D2D1::RoundedRect(bar, 4.0f, 4.0f);
        if (m_d2d.BrushBorderSubtle) rt->FillRoundedRectangle(track, m_d2d.BrushBorderSubtle);
        if (pct > 0.0f) {
            D2D1_RECT_F fill = D2D1::RectF(bar.left, bar.top, bar.left + (bar.right - bar.left) * pct, bar.bottom);
            rt->FillRoundedRectangle(D2D1::RoundedRect(fill, 4.0f, 4.0f), m_d2d.BrushAccent);
        }
        WCHAR pctText[64];
        swprintf_s(pctText, L"Downloading %d%%", m_updater.GetDownloadProgress());
        rt->DrawText(pctText, (UINT32)wcslen(pctText),
                     m_d2d.FontCaption ? m_d2d.FontCaption : m_d2d.FontButton,
                     D2D1::RectF(x + 24.0f, barY + 8.0f, x + w - 24.0f, barY + 24.0f),
                     m_d2d.BrushTextMuted);
    }
}

void AppWindow::RenderInspector(const D2D1_RECT_F& canvasRect) {
    if (m_inspectorAnim <= 0.005f && !m_showInspector) {
        m_inspectorRect = {};
        m_inspectorCloseRect = {};
        m_inspectorCopyRect = {};
        return;
    }
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    float availW = canvasRect.right - canvasRect.left;
    float cardW = std::floor((std::min)(310.0f, availW - 24.0f) + 0.5f);
    float cardX = std::floor(canvasRect.right - cardW - 14.0f + 0.5f);
    if (cardX < canvasRect.left + 10.0f) cardX = canvasRect.left + 10.0f;

    // Anchor below search bar if active, otherwise below top dock pill
    float dockBottom = (m_topDockRect.bottom > 0.0f) ? m_topDockRect.bottom : 0.0f;
    float cardY = (m_showSearch && m_searchBarRect.bottom > 0.0f)
        ? (m_searchBarRect.bottom + 10.0f)
        : ((dockBottom > 0.0f) ? (dockBottom + 10.0f) : (canvasRect.top + 14.0f));

    // Optical entrance slide (-8px to 0px)
    float slideY = (1.0f - m_inspectorAnim) * -8.0f;
    cardY = std::floor(cardY + slideY + 0.5f);

    float maxH = canvasRect.bottom - cardY - 14.0f;
    float cardH = std::floor((std::min)(420.0f, (std::max)(180.0f, maxH)) + 0.5f);

    m_inspectorRect = D2D1::RectF(cardX, cardY, cardX + cardW, cardY + cardH);

    bool pushLayer = (m_inspectorAnim < 0.995f);
    if (pushLayer) {
        if (!m_inspectorLayer) rt->CreateLayer(NULL, &m_inspectorLayer);
        if (m_inspectorLayer) {
            rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), NULL, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), m_inspectorAnim), m_inspectorLayer);
        }
    }

    D2D1_ROUNDED_RECT cardR = D2D1::RoundedRect(m_inspectorRect, 12.0f, 12.0f);

    // Drop shadow
    D2D1_ROUNDED_RECT shadowR = D2D1::RoundedRect(
        D2D1::RectF(cardX - 6.0f, cardY + 4.0f, cardX + cardW + 6.0f, cardY + cardH + 16.0f), 16.0f, 16.0f);
    rt->FillRoundedRectangle(shadowR, m_d2d.BrushShadowSoft);

    // Body & border
    rt->FillRoundedRectangle(cardR, m_d2d.BrushCard);
    rt->DrawRoundedRectangle(cardR, m_d2d.BrushBorder, 1.2f);
    if (m_d2d.BrushBorderHighlight) {
        rt->DrawLine(D2D1::Point2F(cardX + 14.0f, cardY), D2D1::Point2F(cardX + cardW - 14.0f, cardY), m_d2d.BrushBorderHighlight, 1.0f);
    }

    // Header bar (Zen Editorial Tech title with Amber accent dot)
    D2D1_RECT_F headerR = D2D1::RectF(cardX + 16.0f, cardY + 12.0f, cardX + cardW - 44.0f, cardY + 36.0f);
    rt->DrawText(L"FILE INFO", (UINT32)wcslen(L"FILE INFO"), m_d2d.FontUtilityMono ? m_d2d.FontUtilityMono : (m_d2d.FontTitle ? m_d2d.FontTitle : m_d2d.FontBody), headerR, m_d2d.BrushText);

    // Close button (24x24 hit area, optical center)
    float closeX = cardX + cardW - 24.0f;
    float closeY = cardY + 24.0f;
    m_inspectorCloseRect = D2D1::RectF(closeX - 12.0f, closeY - 12.0f, closeX + 12.0f, closeY + 12.0f);
    D2D1_ROUNDED_RECT closeR = D2D1::RoundedRect(m_inspectorCloseRect, 6.0f, 6.0f);

    if (m_pressedButtonId == BTN_INSPECTOR_CLOSE) {
        rt->FillRoundedRectangle(closeR, m_d2d.BrushActive);
        closeY += 0.5f;
    } else if (m_hoveredButtonId == BTN_INSPECTOR_CLOSE) {
        rt->FillRoundedRectangle(closeR, m_d2d.BrushHover);
    }
    ID2D1Brush* closeBrush = (m_hoveredButtonId == BTN_INSPECTOR_CLOSE || m_pressedButtonId == BTN_INSPECTOR_CLOSE) ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted;
    m_d2d.DrawIconClose(closeX, closeY, 13.0f, closeBrush);

    // Divider line
    rt->DrawLine(D2D1::Point2F(cardX + 16.0f, cardY + 44.0f), D2D1::Point2F(cardX + cardW - 16.0f, cardY + 44.0f), m_d2d.BrushBorderSubtle, 1.0f);

    // Action button at bottom: Copy Metadata (Refined Chip Style)
    float copyBtnH = 28.0f;
    float copyBtnY = cardY + cardH - copyBtnH - 12.0f;
    m_inspectorCopyRect = D2D1::RectF(cardX + 16.0f, copyBtnY, cardX + cardW - 16.0f, copyBtnY + copyBtnH);
    D2D1_ROUNDED_RECT copyR = D2D1::RoundedRect(m_inspectorCopyRect, 7.0f, 7.0f);

    if (m_pressedButtonId == BTN_INSPECTOR_COPY) {
        rt->FillRoundedRectangle(copyR, m_d2d.BrushActive);
    } else if (m_hoveredButtonId == BTN_INSPECTOR_COPY) {
        rt->FillRoundedRectangle(copyR, m_d2d.BrushHover);
        rt->DrawRoundedRectangle(copyR, m_d2d.BrushAccent, 1.0f);
    } else {
        rt->FillRoundedRectangle(copyR, m_d2d.BrushChipBg ? m_d2d.BrushChipBg : m_d2d.BrushCard);
        rt->DrawRoundedRectangle(copyR, m_d2d.BrushChipBorder ? m_d2d.BrushChipBorder : m_d2d.BrushBorderSubtle, 1.0f);
    }
    const WCHAR* copyLabel = L"COPY DETAILS";
    IDWriteTextFormat* copyFont = m_d2d.FontUtilityMonoCenter ? m_d2d.FontUtilityMonoCenter : (m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption);
    rt->DrawText(copyLabel, (UINT32)wcslen(copyLabel), copyFont, m_inspectorCopyRect, m_d2d.BrushText);

    // Rows rendering
    float rowY = cardY + 52.0f;
    float rowH = 24.0f;
    float labelW = 95.0f;
    float valX = cardX + 16.0f + labelW;
    float valW = cardW - 32.0f - labelW;

    // Middle-elide long paths: keep the drive and the deepest components, collapse the
    // middle with an ellipsis. DirectWrite has no middle-ellipsis trim, so we cut the
    // string ourselves to a char budget measured from the value-cell width.
    auto MiddleElidePath = [](const std::wstring& path, float cellW) {
        // ~6.2 dip per glyph at the caption size; leaves room before the cell edge.
        int maxChars = (int)((cellW - 8.0f) / 6.2f);
        if (maxChars < 8) maxChars = 8;
        if ((int)path.length() <= maxChars) return path;

        // Head: drive root ("C:\\") or first component. Tail: deepest two components.
        std::wstring head = path.substr(0, path.find_first_of(L"\\/") + 1);
        size_t lastSep = path.find_last_of(L"\\/");
        size_t prevSep = (lastSep != std::wstring::npos) ? path.find_last_of(L"\\/", lastSep - 1) : std::wstring::npos;
        std::wstring tail = path;
        if (prevSep != std::wstring::npos) tail = path.substr(prevSep + 1);

        std::wstring result = head + L"..." + tail;
        // Grow the tail (walk up components) while it still fits the char budget.
        while ((int)(head.length() + tail.length() + 3) < maxChars && prevSep != std::wstring::npos) {
            prevSep = (prevSep > 0) ? path.find_last_of(L"\\/", prevSep - 1) : std::wstring::npos;
            tail = (prevSep != std::wstring::npos) ? path.substr(prevSep + 1) : path;
            result = head + L"..." + tail;
        }
        return result;
    };

    auto drawRow = [&](const WCHAR* label, const std::wstring& val) {
        if (val.empty() || rowY + rowH > copyBtnY - 4.0f) return;
        D2D1_RECT_F lblR = D2D1::RectF(cardX + 16.0f, rowY, cardX + 16.0f + labelW, rowY + rowH);
        D2D1_RECT_F vR = D2D1::RectF(valX, rowY, valX + valW, rowY + rowH);
        ID2D1Brush* lblBrush = m_d2d.BrushTextDim ? (ID2D1Brush*)m_d2d.BrushTextDim : (ID2D1Brush*)m_d2d.BrushTextMuted;
        rt->DrawText(label, (UINT32)wcslen(label), m_d2d.FontCaption, lblR, lblBrush);
        rt->DrawText(val.c_str(), (UINT32)val.length(), m_d2d.FontCaption, vR, m_d2d.BrushText);
        rowY += rowH;
    };

    drawRow(L"File Name", m_fileName);

    // Location directory — middle-elided so it never hard-clips mid-word.
    if (!m_currentFilePath.empty()) {
        size_t slash = m_currentFilePath.find_last_of(L"\\/");
        std::wstring dirPath = (slash != std::wstring::npos) ? m_currentFilePath.substr(0, slash) : L"";
        if (!dirPath.empty()) {
            drawRow(L"Location", MiddleElidePath(dirPath, valW));
        }
    }

    // File Size for all document types
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(m_currentFilePath.c_str(), GetFileExInfoStandard, &fad)) {
        ULONGLONG sizeBytes = ((ULONGLONG)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
        WCHAR szBuf[64];
        if (sizeBytes < 1024) {
            swprintf_s(szBuf, L"%lld bytes", (long long)sizeBytes);
        } else if (sizeBytes < 1024 * 1024) {
            swprintf_s(szBuf, L"%.1f KB (%lld bytes)", (float)sizeBytes / 1024.0f, (long long)sizeBytes);
        } else if (sizeBytes < 1024 * 1024 * 1024) {
            swprintf_s(szBuf, L"%.2f MB (%lld bytes)", (float)sizeBytes / (1024.0f * 1024.0f), (long long)sizeBytes);
        } else {
            swprintf_s(szBuf, L"%.2f GB", (float)sizeBytes / (1024.0f * 1024.0f * 1024.0f));
        }
        drawRow(L"File Size", szBuf);
    }

    if (m_docType == DocumentType::Image) {
        WCHAR dimBuf[64];
        swprintf_s(dimBuf, L"%u × %u px", m_imageWidth, m_imageHeight);
        drawRow(L"Dimensions", dimBuf);

        if (m_imageMeta.dpiX > 0.0f) {
            WCHAR dpiBuf[32];
            swprintf_s(dpiBuf, L"%.0f × %.0f DPI", m_imageMeta.dpiX, m_imageMeta.dpiY);
            drawRow(L"Resolution", dpiBuf);
        }
        if (!m_imageMeta.cameraMake.empty() || !m_imageMeta.cameraModel.empty()) {
            std::wstring cam = m_imageMeta.cameraMake + L" " + m_imageMeta.cameraModel;
            drawRow(L"Device", cam);
        }
        if (!m_imageMeta.exposureTime.empty()) {
            drawRow(L"Exposure", m_imageMeta.exposureTime);
        }
        if (!m_imageMeta.fNumber.empty()) {
            drawRow(L"Aperture", m_imageMeta.fNumber);
        }
        if (!m_imageMeta.isoSpeed.empty()) {
            drawRow(L"ISO", m_imageMeta.isoSpeed);
        }
        if (!m_imageMeta.focalLength.empty()) {
            drawRow(L"Focal Length", m_imageMeta.focalLength);
        }
        if (!m_imageMeta.dateTaken.empty()) {
            drawRow(L"Date Taken", m_imageMeta.dateTaken);
        }
    } else if (m_docType == DocumentType::Pdf) {
        WCHAR pageBuf[32];
        swprintf_s(pageBuf, L"%d pages", m_totalPages);
        drawRow(L"Total Pages", pageBuf);

        WCHAR curPageBuf[32];
        swprintf_s(curPageBuf, L"Page %d", m_currentPage + 1);
        drawRow(L"Current Page", curPageBuf);

        WCHAR sizeBuf[64];
        swprintf_s(sizeBuf, L"%.0f × %.0f pt", m_pdfPageWidth, m_pdfPageHeight);
        drawRow(L"Page Size", sizeBuf);
    } else if (m_docType == DocumentType::Media) {
        drawRow(L"Media Type", m_isAudioOnly ? L"Audio Stream" : L"Video Stream");

        if (!m_isAudioOnly && m_videoWidth > 0 && m_videoHeight > 0) {
            WCHAR resBuf[64];
            swprintf_s(resBuf, L"%d × %d px", m_videoWidth, m_videoHeight);
            drawRow(L"Resolution", resBuf);

            int gcdW = m_videoWidth, gcdH = m_videoHeight;
            while (gcdH != 0) { int t = gcdH; gcdH = gcdW % gcdH; gcdW = t; }
            if (gcdW > 0 && m_videoWidth / gcdW <= 21 && m_videoHeight / gcdW <= 9) {
                WCHAR arBuf[32];
                swprintf_s(arBuf, L"%d:%d", m_videoWidth / gcdW, m_videoHeight / gcdW);
                drawRow(L"Aspect Ratio", arBuf);
            }
        }

        libvlc_time_t totalLen = m_media.GetLength();
        if (totalLen > 0) {
            std::wstring dur = m_media.FormatTime(totalLen);
            drawRow(L"Duration", dur);
        }

        WCHAR volBuf[32];
        swprintf_s(volBuf, L"%d%% %s", m_media.GetVolume(), m_media.IsMuted() ? L"(Muted)" : L"");
        drawRow(L"Volume", volBuf);

        drawRow(L"Looping", m_isLooping ? L"Enabled" : L"Disabled");
        if (!m_isAudioOnly) {
            drawRow(L"Tone Mapping", m_media.GetLogProfileName(m_media.GetLogTransform()));
        }
    } else if (m_docType == DocumentType::Text) {
        drawRow(L"File Format", m_text.GetLanguageName());
        drawRow(L"Total Lines", std::to_wstring(m_text.GetLineCount()));
        drawRow(L"Encoding", m_text.GetEncodingName());
        drawRow(L"Word Wrap", m_text.IsWordWrap() ? L"Enabled" : L"Disabled");
    } else if (m_docType == DocumentType::Spreadsheet) {
        drawRow(L"Format", L"Delimited Spreadsheet");
        drawRow(L"Columns", std::to_wstring(m_text.GetColumnCount()));
        drawRow(L"Rows", std::to_wstring(m_text.GetRowCount()));
        drawRow(L"View Mode", m_text.IsTableView() ? L"Tabular Grid" : L"Raw Delimited");
    } else if (m_docType == DocumentType::Office) {
        drawRow(L"Format", m_formatBadgeText);
        WCHAR dimBuf[64];
        swprintf_s(dimBuf, L"%u × %u px", m_officeWidth, m_officeHeight);
        drawRow(L"Slide Preview", dimBuf);
    }

    drawRow(L"Folder Nav", L"Arrow keys (← / →)");

    if (pushLayer && m_inspectorLayer) {
        rt->PopLayer();
    }
    if (!m_showInspector) {
        m_inspectorRect = {};
        m_inspectorCloseRect = {};
        m_inspectorCopyRect = {};
    }
}

void AppWindow::CopyInspectorMetadata() {
    std::wstring text;
    text += L"File Name: " + m_fileName + L"\r\n";
    if (!m_currentFilePath.empty()) {
        text += L"Path: " + m_currentFilePath + L"\r\n";
    }

    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(m_currentFilePath.c_str(), GetFileExInfoStandard, &fad)) {
        ULONGLONG sizeBytes = ((ULONGLONG)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
        WCHAR szBuf[64];
        if (sizeBytes < 1024) swprintf_s(szBuf, L"%lld bytes", (long long)sizeBytes);
        else if (sizeBytes < 1024 * 1024) swprintf_s(szBuf, L"%.1f KB (%lld bytes)", (float)sizeBytes / 1024.0f, (long long)sizeBytes);
        else swprintf_s(szBuf, L"%.2f MB (%lld bytes)", (float)sizeBytes / (1024.0f * 1024.0f), (long long)sizeBytes);
        text += L"File Size: ";
        text += szBuf;
        text += L"\r\n";
    }

    if (m_docType == DocumentType::Image) {
        WCHAR dimBuf[64];
        swprintf_s(dimBuf, L"%u x %u px", m_imageWidth, m_imageHeight);
        text += L"Dimensions: "; text += dimBuf; text += L"\r\n";
        if (m_imageMeta.dpiX > 0.0f) {
            WCHAR dpiBuf[32];
            swprintf_s(dpiBuf, L"%.0f x %.0f DPI", m_imageMeta.dpiX, m_imageMeta.dpiY);
            text += L"Resolution: "; text += dpiBuf; text += L"\r\n";
        }
        if (!m_imageMeta.cameraMake.empty() || !m_imageMeta.cameraModel.empty()) {
            text += L"Device: " + m_imageMeta.cameraMake + L" " + m_imageMeta.cameraModel + L"\r\n";
        }
        if (!m_imageMeta.dateTaken.empty()) {
            text += L"Date Taken: " + m_imageMeta.dateTaken + L"\r\n";
        }
    } else if (m_docType == DocumentType::Pdf) {
        text += L"Total Pages: " + std::to_wstring(m_totalPages) + L"\r\n";
        text += L"Current Page: " + std::to_wstring(m_currentPage + 1) + L"\r\n";
        WCHAR sizeBuf[64];
        swprintf_s(sizeBuf, L"%.0f x %.0f pt", m_pdfPageWidth, m_pdfPageHeight);
        text += L"Page Size: "; text += sizeBuf; text += L"\r\n";
    } else if (m_docType == DocumentType::Media) {
        text += L"Media Type: "; text += m_isAudioOnly ? L"Audio" : L"Video"; text += L"\r\n";
        if (!m_isAudioOnly && m_videoWidth > 0 && m_videoHeight > 0) {
            WCHAR resBuf[64];
            swprintf_s(resBuf, L"%d x %d px", m_videoWidth, m_videoHeight);
            text += L"Resolution: "; text += resBuf; text += L"\r\n";
        }
        libvlc_time_t totalLen = m_media.GetLength();
        if (totalLen > 0) {
            text += L"Duration: " + m_media.FormatTime(totalLen) + L"\r\n";
        }
        if (!m_isAudioOnly) {
            text += L"Tone Mapping: ";
            text += m_media.GetLogProfileName(m_media.GetLogTransform());
            text += L"\r\n";
        }
    } else if (m_docType == DocumentType::Text) {
        text += L"Format: " + m_text.GetLanguageName() + L"\r\n";
        text += L"Lines: " + std::to_wstring(m_text.GetLineCount()) + L"\r\n";
        text += L"Encoding: " + m_text.GetEncodingName() + L"\r\n";
    } else if (m_docType == DocumentType::Spreadsheet) {
        text += L"Columns: " + std::to_wstring(m_text.GetColumnCount()) + L"\r\n";
        text += L"Rows: " + std::to_wstring(m_text.GetRowCount()) + L"\r\n";
    }

    CopyTextToClipboard(m_hwnd, text);
    ShowToast(L"Metadata copied to clipboard");
}

void AppWindow::CopySelectedText() {
    if (m_docType != DocumentType::Pdf || m_selStartIndex < 0 || m_selEndIndex < 0 || m_selStartIndex == m_selEndIndex) return;

    std::wstring text = m_pdf.GetSelectedText(m_selStartIndex, m_selEndIndex);
    if (text.empty()) return;

    if (OpenClipboard(m_hwnd)) {
        EmptyClipboard();
        size_t bytes = (text.length() + 1) * sizeof(WCHAR);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            memcpy(GlobalLock(hMem), text.c_str(), bytes);
            GlobalUnlock(hMem);
            SetClipboardData(CF_UNICODETEXT, hMem);
        }
        CloseClipboard();
    }
}

void AppWindow::ToggleSearch() {
    if (m_docType != DocumentType::Pdf) return;
    m_showSearch = !m_showSearch;
    EnsureAnimTimer();
    if (m_showSearch) {
        m_searchMatches.clear();
        m_currentMatchIndex = -1;
    } else {
        KillTimer(m_hwnd, TIMER_SEARCH_DEBOUNCE);
        m_searchBarRect = {};
        m_searchPrevBtn = {};
        m_searchNextBtn = {};
        m_searchCloseBtn = {};
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ExecuteSearch() {
    if (m_docType != DocumentType::Pdf) return;
    if (m_searchQuery.empty()) {
        m_searchMatches.clear();
        m_currentMatchIndex = -1;
        InvalidateRect(m_hwnd, NULL, FALSE);
        return;
    }

    m_searchMatches = m_pdf.Search(m_searchQuery, false, false);
    if (!m_searchMatches.empty()) {
        m_currentMatchIndex = 0;
        for (size_t i = 0; i < m_searchMatches.size(); i++) {
            if (m_searchMatches[i].pageIndex >= m_currentPage) {
                m_currentMatchIndex = (int)i;
                break;
            }
        }
        if (m_searchMatches[m_currentMatchIndex].pageIndex != m_currentPage) {
            SetPage(m_searchMatches[m_currentMatchIndex].pageIndex);
        }
    } else {
        m_currentMatchIndex = -1;
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::NextSearchMatch() {
    if (m_searchMatches.empty()) return;
    m_currentMatchIndex = (m_currentMatchIndex + 1) % (int)m_searchMatches.size();
    if (m_searchMatches[m_currentMatchIndex].pageIndex != m_currentPage) {
        SetPage(m_searchMatches[m_currentMatchIndex].pageIndex);
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::PrevSearchMatch() {
    if (m_searchMatches.empty()) return;
    m_currentMatchIndex = (m_currentMatchIndex - 1 + (int)m_searchMatches.size()) % (int)m_searchMatches.size();
    if (m_searchMatches[m_currentMatchIndex].pageIndex != m_currentPage) {
        SetPage(m_searchMatches[m_currentMatchIndex].pageIndex);
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ToggleCrop() {
    if (m_docType != DocumentType::Image || m_imageWidth == 0 || m_imageHeight == 0) return;
    m_isCropActive = !m_isCropActive;
    if (m_isCropActive) {
        float padX = (float)m_imageWidth * 0.1f;
        float padY = (float)m_imageHeight * 0.1f;
        m_cropRect = D2D1::RectF(padX, padY, (float)m_imageWidth - padX, (float)m_imageHeight - padY);
    }
    m_cropDragHandle = 0;
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::CancelCrop() {
    m_isCropActive = false;
    m_cropDragHandle = 0;
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ApplyCrop() {
    if (!m_isCropActive || m_docType != DocumentType::Image) return;
    SaveImageFile(true);
}

void AppWindow::SaveImageFile(bool promptSaveAs) {
    if (m_docType != DocumentType::Image || m_currentFilePath.empty()) return;

    WCHAR szFile[MAX_PATH] = {};
    if (promptSaveAs) {
        std::wstring defaultName = m_fileName;
        size_t dot = defaultName.find_last_of(L'.');
        if (m_isCropActive) {
            if (dot != std::wstring::npos) {
                defaultName = defaultName.substr(0, dot) + L"-cropped" + defaultName.substr(dot);
            } else {
                defaultName += L"-cropped.png";
            }
        }
        wcsncpy_s(szFile, defaultName.c_str(), MAX_PATH - 1);

        OPENFILENAMEW ofn{};

        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = m_hwnd;
        ofn.lpstrFilter = L"PNG Image (*.png)\0*.png\0JPEG Image (*.jpg;*.jpeg)\0*.jpg;*.jpeg\0Bitmap (*.bmp)\0*.bmp\0TIFF Image (*.tif;*.tiff)\0*.tif;*.tiff\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = szFile;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        ofn.lpstrDefExt = L"png";

        m_modalDialogOpen = true;
        BOOL picked = GetSaveFileNameW(&ofn);
        m_modalDialogOpen = false;
        if (!picked) return;
    } else {
        wcsncpy_s(szFile, m_currentFilePath.c_str(), MAX_PATH - 1);
    }

    std::wstring destPath = szFile;
    GUID container = GUID_ContainerFormatPng;
    std::wstring destExt;
    size_t dDot = destPath.find_last_of(L'.');
    if (dDot != std::wstring::npos) {
        destExt = destPath.substr(dDot);
        std::transform(destExt.begin(), destExt.end(), destExt.begin(), ::towlower);
    }
    if (destExt == L".jpg" || destExt == L".jpeg") container = GUID_ContainerFormatJpeg;
    else if (destExt == L".bmp") container = GUID_ContainerFormatBmp;
    else if (destExt == L".tif" || destExt == L".tiff") container = GUID_ContainerFormatTiff;

    bool saved = WicDecoder::SaveImage(
        m_d2d.GetWICFactory(),
        m_currentFilePath,
        destPath,
        m_isCropActive ? &m_cropRect : nullptr,
        m_rotation,
        m_flipH,
        m_flipV,
        0.92f
    );
    if (saved) {
        m_isCropActive = false;
        m_cropDragHandle = 0;
        OpenFile(destPath);
        ShowToast(L"Image saved");
    } else {
        ShowToast(L"Could not save image — the original file was left untouched.");
    }
}

void AppWindow::ToggleInspector() {
    m_showInspector = !m_showInspector;
    EnsureAnimTimer();
    if (!m_showInspector) {
        m_inspectorRect = {};
        m_inspectorCloseRect = {};
        m_inspectorCopyRect = {};
    } else {
        WakeAllUiAndCursor("ToggleInspector");
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::StartUpdateCheckForTesting() {
    CheckForUpdates(false);
}

void AppWindow::DownloadUpdateForTesting() {
    m_testAutoDownload = true;
    if (m_updater.GetState() == UpdateState::UpdateAvailable) {
        m_testAutoDownload = false;
        m_updater.DownloadUpdateAsync(
            [this](int) { EnsureAnimTimer(); },
            [this](bool ok, const std::wstring&) {
                if (!ok) ShowToast(L"Update download failed.");
                EnsureAnimTimer();
                InvalidateRect(m_hwnd, NULL, FALSE);
            });
    }
}

void AppWindow::NotifyUpdateApplied() {
    ShowToast(L"Updated to v" WINPREVIEW_VERSION_WSTR ". Open Settings for what's new.");
    EnsureAnimTimer();
}

void AppWindow::SaveBookProgress() {
    if (m_docType != DocumentType::OfficeDoc || m_office.GetKind() != OfficeKind::Book) return;
    if (m_currentFilePath.empty()) return;
    std::wstring value = m_currentFilePath + L"|" + std::to_wstring(m_office.ActiveChapter());
    HKEY hKey = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\WinPreview\\Settings", 0, NULL, 0,
                        KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(hKey, L"BookProgress", 0, REG_SZ, (const BYTE*)value.c_str(),
                       (DWORD)((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(hKey);
    }
}

void AppWindow::SaveBookFontSize() {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\WinPreview\\Settings", 0, NULL, 0,
                        KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        DWORD value = (DWORD)m_office.GetBookFontSize();
        RegSetValueExW(hKey, L"BookFontSize", 0, REG_DWORD, (const BYTE*)&value, sizeof(value));
        RegCloseKey(hKey);
    }
}

void AppWindow::RestoreBookFontSize() {
    DWORD value = 1, size = sizeof(value), type = 0;
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\WinPreview\\Settings", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return;
    }
    const bool found = RegQueryValueExW(hKey, L"BookFontSize", NULL, &type, (LPBYTE)&value, &size) == ERROR_SUCCESS;
    RegCloseKey(hKey);
    if (found) m_office.SetBookFontSize((int)value);
}

void AppWindow::RestoreBookProgress(const std::wstring& filePath) {
    WCHAR buffer[4096] = {};
    DWORD size = sizeof(buffer);
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\WinPreview\\Settings", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return;
    }
    DWORD type = 0;
    const bool found = RegQueryValueExW(hKey, L"BookProgress", NULL, &type, (LPBYTE)buffer, &size) == ERROR_SUCCESS;
    RegCloseKey(hKey);
    if (!found) return;

    std::wstring saved(buffer);
    size_t bar = saved.find_last_of(L'|');
    if (bar == std::wstring::npos) return;
    std::wstring path = saved.substr(0, bar);
    if (_wcsicmp(path.c_str(), filePath.c_str()) != 0) return;

    int chapter = _wtoi(saved.c_str() + bar + 1);
    if (chapter > 0 && chapter < m_office.ChapterCount()) {
        m_office.GoToChapter(chapter);
    }
}

void AppWindow::NotifyRolledBack() {
    ShowToast(L"Restored the previous version. This update won't be offered again.");
    EnsureAnimTimer();
}

void AppWindow::NotifyUpdateFailed(const std::wstring& code) {
    ShowToast(L"The update couldn't be installed (code " + code + L"). Try again from Settings.");
    EnsureAnimTimer();
}

void AppWindow::ToggleSettings() {
    m_showSettings = !m_showSettings;
    EnsureAnimTimer();
    m_isRecordingKeybind = false;
    SyncSpaceSuppression();
    if (m_showSettings) {
        RECT rc = {};
        GetWindowRect(m_hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        int minW = (int)(680.0f * m_dpiScale + 0.5f);
        int minH = (int)(560.0f * m_dpiScale + 0.5f);
        if (w < minW || h < minH) {
            int newW = (std::max)(w, minW);
            int newH = (std::max)(h, minH);
            int newX = rc.left - (newW - w) / 2;
            int newY = rc.top - (newH - h) / 2;
            if (newX < 10) newX = 10;
            if (newY < 10) newY = 10;
            SetWindowPos(m_hwnd, NULL, newX, newY, newW, newH, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    } else {
        m_settingsModalRect = {};
        if (m_currentFilePath.empty()) {
            HideMainWindow();
            return;
        }
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::TogglePreviewFromHook() {
    PostMessageW(m_hwnd, ExplorerHook::WM_WINPREVIEW_EXPLORER_SPACE, 0, 0);
}

void AppWindow::DrawToggleSwitch(const D2D1_RECT_F& rect, bool isOn, int buttonId) {
    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    float swH = rect.bottom - rect.top;
    float r = swH * 0.5f;

    D2D1_ROUNDED_RECT trackR = D2D1::RoundedRect(rect, r, r);
    bool isHovered = (m_hoveredButtonId == buttonId);
    bool isPressed = (m_pressedButtonId == buttonId);

    if (isOn) {
        rt->FillRoundedRectangle(trackR, m_d2d.BrushAccent);
        if (isHovered) {
            rt->DrawRoundedRectangle(trackR, m_d2d.BrushText, 1.0f);
        }
        float knobR = r - 2.5f;
        if (isPressed) knobR -= 0.5f;
        float kcx = rect.right - r;
        float kcy = rect.top + r;
        D2D1_ELLIPSE knob = D2D1::Ellipse(D2D1::Point2F(kcx, kcy), knobR, knobR);
        rt->FillEllipse(knob, m_d2d.BrushText);
    } else {
        rt->FillRoundedRectangle(trackR, m_d2d.BrushSidebar);
        rt->DrawRoundedRectangle(trackR, m_d2d.BrushBorder, 1.0f);
        if (isHovered) {
            rt->DrawRoundedRectangle(trackR, m_d2d.BrushBorderSubtle, 1.2f);
        }
        float knobR = r - 2.5f;
        if (isPressed) knobR -= 0.5f;
        float kcx = rect.left + r;
        float kcy = rect.top + r;
        D2D1_ELLIPSE knob = D2D1::Ellipse(D2D1::Point2F(kcx, kcy), knobR, knobR);
        rt->FillEllipse(knob, m_d2d.BrushTextMuted);
    }
}

void AppWindow::RenderSettingsModal(const D2D1_RECT_F& canvasRect) {
    auto clearHitboxes = [&]() {
        m_settingsModalRect = {};
        m_settingsCloseBtn = {};
        m_settingsRecordBtn = {};
        m_settingsResetBtn = {};
        m_settingsDoneBtn = {};
        m_settingsAutostartBtn = {};
        for (int i = 0; i < 5; ++i) m_settingsPresetRects[i] = {};
        for (int i = 0; i < 4; ++i) m_settingsTabRects[i] = {};
        m_settingsToggleFocusLossRect = {};
        m_settingsToggleKeepMemoryRect = {};
        m_settingsToggleUpdateCheckRect = {};
        m_settingsToggleAutoDownloadRect = {};
        m_settingsToggleInstallOnCloseRect = {};
        m_settingsToggleArrowNavRect = {};
        m_settingsToggleLoopFolderRect = {};
        m_settingsToggleAutoplayRect = {};
        m_settingsToggleLoopMediaRect = {};
        m_settingsToggleLogDetectRect = {};
        m_settingsToggleFormatBadgeRect = {};
        m_settingsToggleRememberSizeRect = {};
        m_settingsToggleCleanShowcaseRect = {};
        m_settingsAboutUpdateBtn = {};
        m_settingsAboutGithubBtn = {};
    };

    if (m_settingsAnim <= 0.005f && !m_showSettings) {
        clearHitboxes();
        return;
    }

    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
    if (!rt) return;

    // 1. Full-screen backdrop tint (#000000 at 68% * m_settingsAnim)
    m_d2d.BrushShadowDark->SetOpacity(0.68f * m_settingsAnim);
    rt->FillRectangle(canvasRect, m_d2d.BrushShadowDark);
    m_d2d.BrushShadowDark->SetOpacity(0.40f);

    float availW = canvasRect.right - canvasRect.left;
    float availH = canvasRect.bottom - canvasRect.top;
    float modalW = std::floor((std::min)(660.0f, availW - 32.0f) + 0.5f);
    float modalH = std::floor((std::min)(530.0f, availH - 32.0f) + 0.5f);
    float cx = std::floor(canvasRect.left + availW / 2.0f + 0.5f);
    float cy = std::floor(canvasRect.top + availH / 2.0f + 0.5f);

    float curModalW = modalW * (0.97f + 0.03f * m_settingsAnim);
    float curModalH = modalH * (0.97f + 0.03f * m_settingsAnim);

    m_settingsModalRect = D2D1::RectF(cx - curModalW / 2.0f, cy - curModalH / 2.0f, cx + curModalW / 2.0f, cy + curModalH / 2.0f);

    bool pushLayer = (m_settingsAnim < 0.995f);
    if (pushLayer) {
        if (!m_settingsLayer) rt->CreateLayer(NULL, &m_settingsLayer);
        if (m_settingsLayer) {
            rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), NULL, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), m_settingsAnim), m_settingsLayer);
        }
    }

    // 2. Card Drop Shadow
    D2D1_ROUNDED_RECT shadowR = D2D1::RoundedRect(
        D2D1::RectF(m_settingsModalRect.left - 8.0f, m_settingsModalRect.top + 6.0f, m_settingsModalRect.right + 8.0f, m_settingsModalRect.bottom + 16.0f),
        18.0f, 18.0f
    );
    rt->FillRoundedRectangle(shadowR, m_d2d.BrushShadowSoft);

    // 3. Card Surface & Border (Obsidian Minimalist Surface)
    D2D1_ROUNDED_RECT cardR = D2D1::RoundedRect(m_settingsModalRect, 16.0f, 16.0f);
    m_d2d.BrushCard->SetOpacity(1.0f);
    rt->FillRoundedRectangle(cardR, m_d2d.BrushCard);
    m_d2d.BrushCard->SetOpacity(1.0f);
    rt->DrawRoundedRectangle(cardR, m_d2d.BrushBorder, 1.2f);
    if (m_d2d.BrushBorderHighlight) {
        rt->DrawLine(D2D1::Point2F(m_settingsModalRect.left + 16.0f, m_settingsModalRect.top), D2D1::Point2F(m_settingsModalRect.right - 16.0f, m_settingsModalRect.top), m_d2d.BrushBorderHighlight, 1.0f);
    }

    // 4. Header Bar
    float curY = m_settingsModalRect.top + 18.0f;
    float padX = 24.0f;
    float iconCx = m_settingsModalRect.left + padX + 12.0f;
    float iconCy = curY + 12.0f;
    m_d2d.DrawIconSettings(iconCx, iconCy, 18.0f, m_d2d.BrushAccent);

    // Title & Subtitle (Monospace Section Header)
    D2D1_RECT_F titleR = D2D1::RectF(iconCx + 18.0f, curY, m_settingsModalRect.right - 60.0f, curY + 22.0f);
    const WCHAR* titleText = L"SETTINGS";
    rt->DrawText(titleText, (UINT32)wcslen(titleText), m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption, titleR, m_d2d.BrushText);

    D2D1_RECT_F subR = D2D1::RectF(iconCx + 18.0f, curY + 22.0f, m_settingsModalRect.right - 60.0f, curY + 38.0f);
    const WCHAR* subText = L"Keys, Explorer behavior, viewer defaults and updates";
    rt->DrawText(subText, (UINT32)wcslen(subText), m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaption, subR, m_d2d.BrushTextMuted);

    // Close button (X)
    m_settingsCloseBtn = D2D1::RectF(m_settingsModalRect.right - 44.0f, curY - 2.0f, m_settingsModalRect.right - 18.0f, curY + 24.0f);
    float closeCx = m_settingsCloseBtn.left + 13.0f;
    float closeCy = m_settingsCloseBtn.top + 13.0f;
    if (m_pressedButtonId == BTN_SETTINGS_CLOSE) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(m_settingsCloseBtn.left + 0.5f, m_settingsCloseBtn.top + 0.5f, m_settingsCloseBtn.right - 0.5f, m_settingsCloseBtn.bottom - 0.5f), 5.5f, 5.5f), m_d2d.BrushActive);
        closeCy += 0.5f;
    } else if (m_hoveredButtonId == BTN_SETTINGS_CLOSE) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(m_settingsCloseBtn, 6.0f, 6.0f), m_d2d.BrushHover);
    }
    m_d2d.DrawIconClose(closeCx, closeCy, 13.0f, m_d2d.BrushTextMuted);

    curY += 46.0f;

    // 5. Segmented Navigation Tab Bar (Zen Editorial Tech Monospace Chips)
    float tabW = modalW - padX * 2.0f;
    float tabH = 34.0f;
    D2D1_RECT_F tabContainerR = D2D1::RectF(m_settingsModalRect.left + padX, curY, m_settingsModalRect.left + padX + tabW, curY + tabH);
    rt->FillRoundedRectangle(D2D1::RoundedRect(tabContainerR, 8.0f, 8.0f), m_d2d.BrushSidebar);
    rt->DrawRoundedRectangle(D2D1::RoundedRect(tabContainerR, 8.0f, 8.0f), m_d2d.BrushBorderSubtle, 1.0f);

    const wchar_t* tabTitles[4] = { L"GENERAL", L"KEYS", L"VIEWER", L"ABOUT" };
    float chipW = tabW / 4.0f;
    IDWriteTextFormat* btnCenterFont = m_d2d.FontUtilityMonoCenter ? m_d2d.FontUtilityMonoCenter : (m_d2d.FontCaptionCenter ? m_d2d.FontCaptionCenter : m_d2d.FontCaption);

    for (int i = 0; i < 4; ++i) {
        float tx = tabContainerR.left + i * chipW;
        m_settingsTabRects[i] = D2D1::RectF(tx + 2.0f, curY + 2.0f, tx + chipW - 2.0f, curY + tabH - 2.0f);
        D2D1_ROUNDED_RECT chipR = D2D1::RoundedRect(m_settingsTabRects[i], 6.0f, 6.0f);
        bool isActiveTab = (m_settingsActiveTab == i);

        if (isActiveTab) {
            rt->FillRoundedRectangle(chipR, m_d2d.BrushCardSelected);
            rt->DrawRoundedRectangle(chipR, m_d2d.BrushAccent, 1.2f);
        } else if (m_hoveredButtonId == (BTN_SETTINGS_TAB_0 + i)) {
            rt->FillRoundedRectangle(chipR, m_d2d.BrushHover);
        }

        ID2D1Brush* tabBrush = isActiveTab ? (ID2D1Brush*)m_d2d.BrushText : (ID2D1Brush*)m_d2d.BrushTextMuted;
        const float textW = (float)wcslen(tabTitles[i]) * 6.9f;
        const float groupW = 14.0f + 6.0f + textW;
        const float groupLeft = (m_settingsTabRects[i].left + m_settingsTabRects[i].right) / 2.0f - groupW / 2.0f;
        float iconX = groupLeft + 7.0f;
        switch (i) {
            case 0: m_d2d.DrawIconSliders(iconX, curY + tabH / 2.0f, 14.0f, tabBrush); break;
            case 1: m_d2d.DrawIconKeyboard(iconX, curY + tabH / 2.0f, 14.0f, tabBrush); break;
            case 2: m_d2d.DrawIconMonitor(iconX, curY + tabH / 2.0f, 14.0f, tabBrush); break;
            default: m_d2d.DrawIconInfo(iconX, curY + tabH / 2.0f, 14.0f, tabBrush); break;
        }
        D2D1_RECT_F labelRect = D2D1::RectF(groupLeft + 20.0f, m_settingsTabRects[i].top,
                                            groupLeft + 20.0f + textW + 4.0f, m_settingsTabRects[i].bottom);
        rt->DrawText(tabTitles[i], (UINT32)wcslen(tabTitles[i]), btnCenterFont, labelRect, tabBrush);
    }

    curY += tabH + 16.0f;

    // Helper to draw a unified settings row with title, description, and interactive toggle switch
    auto drawSettingRow = [&](float rowX, float rowY, float rowW, float rowH,
                              const wchar_t* title, const wchar_t* desc,
                              bool isOn, int buttonId, D2D1_RECT_F& outHitRect, bool isLast) {
        outHitRect = D2D1::RectF(rowX, rowY, rowX + rowW, rowY + rowH);
        bool isHovered = (m_hoveredButtonId == buttonId);
        if (isHovered) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(outHitRect, 6.0f, 6.0f), m_d2d.BrushHover);
        }

        D2D1_RECT_F tR = D2D1::RectF(rowX + 16.0f, rowY + 8.0f, rowX + rowW - 68.0f, rowY + 28.0f);
        IDWriteTextFormat* rowTitleFont = m_d2d.FontTitle ? m_d2d.FontTitle : (m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption);
        rt->DrawText(title, (UINT32)wcslen(title), rowTitleFont, tR, m_d2d.BrushText);

        D2D1_RECT_F dR = D2D1::RectF(rowX + 16.0f, rowY + 27.0f, rowX + rowW - 68.0f, rowY + rowH - 2.0f);
        IDWriteTextFormat* rowDescFont = m_d2d.FontCaption ? m_d2d.FontCaption : m_d2d.FontBadge;
        rt->DrawText(desc, (UINT32)wcslen(desc), rowDescFont, dR, m_d2d.BrushTextMuted);

        float swH = 22.0f;
        float swW = 42.0f;
        float swX = rowX + rowW - swW - 16.0f;
        float swY = rowY + (rowH - swH) / 2.0f;
        DrawToggleSwitch(D2D1::RectF(swX, swY, swX + swW, swY + swH), isOn, buttonId);

        if (!isLast) {
            rt->DrawLine(D2D1::Point2F(rowX + 16.0f, rowY + rowH), D2D1::Point2F(rowX + rowW - 16.0f, rowY + rowH), m_d2d.BrushBorderSubtle, 1.0f);
        }
    };

    float contentX = m_settingsModalRect.left + padX;
    float contentW = modalW - padX * 2.0f;

    // TAB 0: GENERAL
    if (m_settingsActiveTab == 0) {
        // Four rows at the fixed pitch can graze the Done footer on short
        // windows; compress the pitch until the card clears the footer line.
        const int kGeneralRows = 6;
        float contentLimitGen = m_settingsModalRect.bottom - 56.0f;
        float rH = 58.0f;
        float cardH = kGeneralRows * rH;
        if (curY + cardH > contentLimitGen && contentLimitGen - curY > 160.0f) {
            rH = (contentLimitGen - curY) / (float)kGeneralRows;
            cardH = kGeneralRows * rH;
        }
        drawSettingRow(contentX, curY + 0 * rH, contentW, rH,
                       L"Start with Windows", L"Launch minimized at sign-in so previews are ready.",
                       IsAutoStartEnabled(), BTN_SETTINGS_AUTOSTART, m_settingsAutostartBtn, false);

        drawSettingRow(contentX, curY + 1 * rH, contentW, rH,
                       L"Hide when focus moves away", L"Dismiss the preview when you click another window.",
                       m_closeOnFocusLoss, BTN_SETTINGS_TOGGLE_FOCUS_LOSS, m_settingsToggleFocusLossRect, false);

        drawSettingRow(contentX, curY + 2 * rH, contentW, rH,
                       L"Stay in the background", L"Closing the window keeps WinPreview one keystroke away.",
                       m_keepInMemory, BTN_SETTINGS_TOGGLE_KEEP_MEMORY, m_settingsToggleKeepMemoryRect, false);

        drawSettingRow(contentX, curY + 3 * rH, contentW, rH,
                       L"Check for updates automatically", L"Look for a new version in the background every two hours.",
                       m_autoCheckUpdates, BTN_SETTINGS_TOGGLE_UPDATE_CHECK, m_settingsToggleUpdateCheckRect, false);

        drawSettingRow(contentX, curY + 4 * rH, contentW, rH,
                       L"Download updates in the background", L"Fetch the installer quietly so only Restart is left.",
                       m_autoDownloadUpdates, BTN_SETTINGS_TOGGLE_AUTO_DOWNLOAD, m_settingsToggleAutoDownloadRect, false);

        drawSettingRow(contentX, curY + 5 * rH, contentW, rH,
                       L"Install updates when I exit", L"Apply a downloaded update the next time WinPreview closes.",
                       m_installOnClose, BTN_SETTINGS_TOGGLE_INSTALL_ON_CLOSE, m_settingsToggleInstallOnCloseRect, true);
    }
    // TAB 1: HOTKEYS & NAV
    else if (m_settingsActiveTab == 1) {
        float keyCardH = 70.0f;
        D2D1_RECT_F keyCardRect = D2D1::RectF(contentX, curY, contentX + contentW, curY + keyCardH);
        rt->FillRoundedRectangle(D2D1::RoundedRect(keyCardRect, 8.0f, 8.0f), m_d2d.BrushSidebar);
        if (m_isRecordingKeybind) {
            rt->DrawRoundedRectangle(D2D1::RoundedRect(keyCardRect, 8.0f, 8.0f), m_d2d.BrushAccent, 1.6f);
        } else {
            rt->DrawRoundedRectangle(D2D1::RoundedRect(keyCardRect, 8.0f, 8.0f), m_d2d.BrushBorderSubtle, 1.0f);
        }

        HotkeyConfig curCfg = ExplorerHook::GetHotkeyConfig();

        // Keybind Pill
        float badgeH = 38.0f;
        float badgeY = curY + (keyCardH - badgeH) / 2.0f;
        float badgeX = contentX + 16.0f;
        float badgeW = 200.0f;
        D2D1_RECT_F badgeRect = D2D1::RectF(badgeX, badgeY, badgeX + badgeW, badgeY + badgeH);
        D2D1_ROUNDED_RECT badgeR = D2D1::RoundedRect(badgeRect, 6.0f, 6.0f);

        if (m_isRecordingKeybind) {
            m_d2d.BrushActiveMatch->SetOpacity(0.30f);
            rt->FillRoundedRectangle(badgeR, m_d2d.BrushActiveMatch);
            m_d2d.BrushActiveMatch->SetOpacity(1.0f);
            rt->DrawRoundedRectangle(badgeR, m_d2d.BrushAccent, 1.5f);
            const WCHAR* recText = L"Press a key or combo";
            rt->DrawText(recText, (UINT32)wcslen(recText), btnCenterFont, badgeRect, m_d2d.BrushAccent);
        } else {
            rt->FillRoundedRectangle(badgeR, m_d2d.BrushCard);
            rt->DrawRoundedRectangle(badgeR, m_d2d.BrushBorder, 1.0f);
            std::wstring keyStr = L"[  " + curCfg.name + L"  ]";
            rt->DrawText(keyStr.c_str(), (UINT32)keyStr.length(), btnCenterFont, badgeRect, m_d2d.BrushText);
        }

        // Action Buttons on right
        float recBtnW = 130.0f;
        float rstBtnW = 110.0f;
        float btnH = 34.0f;
        float btnY = curY + (keyCardH - btnH) / 2.0f;

        m_settingsResetBtn = D2D1::RectF(contentX + contentW - rstBtnW - 14.0f, btnY, contentX + contentW - 14.0f, btnY + btnH);
        m_settingsRecordBtn = D2D1::RectF(m_settingsResetBtn.left - recBtnW - 10.0f, btnY, m_settingsResetBtn.left - 10.0f, btnY + btnH);

        // Record Button
        D2D1_ROUNDED_RECT recR = D2D1::RoundedRect(m_settingsRecordBtn, 6.0f, 6.0f);
        if (m_isRecordingKeybind) {
            rt->FillRoundedRectangle(recR, m_d2d.BrushActive);
            rt->DrawRoundedRectangle(recR, m_d2d.BrushBorder, 1.0f);
            const WCHAR* txt = L"Cancel";
            rt->DrawText(txt, (UINT32)wcslen(txt), btnCenterFont, m_settingsRecordBtn, m_d2d.BrushText);
        } else {
            if (m_hoveredButtonId == BTN_SETTINGS_RECORD) rt->FillRoundedRectangle(recR, m_d2d.BrushHover);
            else rt->FillRoundedRectangle(recR, m_d2d.BrushCard);
            rt->DrawRoundedRectangle(recR, m_d2d.BrushBorder, 1.0f);
            const WCHAR* txt = L"Record shortcut";
            rt->DrawText(txt, (UINT32)wcslen(txt), btnCenterFont, m_settingsRecordBtn, m_d2d.BrushText);
        }

        // Reset Button
        D2D1_ROUNDED_RECT rstR = D2D1::RoundedRect(m_settingsResetBtn, 6.0f, 6.0f);
        if (m_hoveredButtonId == BTN_SETTINGS_RESET) rt->FillRoundedRectangle(rstR, m_d2d.BrushHover);
        else rt->FillRoundedRectangle(rstR, m_d2d.BrushCard);
        rt->DrawRoundedRectangle(rstR, m_d2d.BrushBorder, 1.0f);
        const WCHAR* rstTxt = L"Reset to Space";
        rt->DrawText(rstTxt, (UINT32)wcslen(rstTxt), btnCenterFont, m_settingsResetBtn, m_d2d.BrushTextMuted);

        float presetY = curY + keyCardH + 14.0f;
        D2D1_RECT_F preLabelR = D2D1::RectF(contentX, presetY, contentX + contentW, presetY + 16.0f);
        const WCHAR* preLabel = L"QUICK PRESETS";
        rt->DrawText(preLabel, (UINT32)wcslen(preLabel), m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaption, preLabelR, m_d2d.BrushTextMuted);

        presetY += 20.0f;
        const wchar_t* presetNames[5] = { L"Space", L"Ctrl + Space", L"Alt + Space", L"Shift + Space", L"F4" };
        float pGap = 8.0f;
        float pW = (contentW - pGap * 4.0f) / 5.0f;
        float pH = 30.0f;

        for (int i = 0; i < 5; ++i) {
            float px = contentX + i * (pW + pGap);
            m_settingsPresetRects[i] = D2D1::RectF(px, presetY, px + pW, presetY + pH);
            D2D1_ROUNDED_RECT chipR = D2D1::RoundedRect(m_settingsPresetRects[i], 6.0f, 6.0f);

            bool isCurrent = false;
            if (i == 0 && curCfg.vkCode == VK_SPACE && !curCfg.ctrl && !curCfg.alt && !curCfg.shift && !curCfg.win) isCurrent = true;
            else if (i == 1 && curCfg.vkCode == VK_SPACE && curCfg.ctrl && !curCfg.alt && !curCfg.shift && !curCfg.win) isCurrent = true;
            else if (i == 2 && curCfg.vkCode == VK_SPACE && !curCfg.ctrl && curCfg.alt && !curCfg.shift && !curCfg.win) isCurrent = true;
            else if (i == 3 && curCfg.vkCode == VK_SPACE && !curCfg.ctrl && !curCfg.alt && curCfg.shift && !curCfg.win) isCurrent = true;
            else if (i == 4 && curCfg.vkCode == VK_F4 && !curCfg.ctrl && !curCfg.alt && !curCfg.shift && !curCfg.win) isCurrent = true;

            if (isCurrent) {
                rt->FillRoundedRectangle(chipR, m_d2d.BrushCardSelected);
                rt->DrawRoundedRectangle(chipR, m_d2d.BrushAccent, 1.2f);
            } else if (m_hoveredButtonId == (BTN_SETTINGS_PRESET_1 + i)) {
                rt->FillRoundedRectangle(chipR, m_d2d.BrushHover);
                rt->DrawRoundedRectangle(chipR, m_d2d.BrushBorder, 1.0f);
            } else {
                rt->FillRoundedRectangle(chipR, m_d2d.BrushCard);
                rt->DrawRoundedRectangle(chipR, m_d2d.BrushBorderSubtle, 1.0f);
            }

            rt->DrawText(presetNames[i], (UINT32)wcslen(presetNames[i]), btnCenterFont, m_settingsPresetRects[i],
                         isCurrent ? (ID2D1Brush*)m_d2d.BrushAccent : (ID2D1Brush*)m_d2d.BrushText);
        }

        // Navigation Grouped Card — keep the bottom row clear of the Done footer
        // on short windows by trimming the card first, then the row pitch.
        float contentLimitNav = m_settingsModalRect.bottom - 56.0f;
        float navCardY = presetY + pH + 16.0f;
        float navCardH = 124.0f;
        if (navCardY + navCardH > contentLimitNav && contentLimitNav - navCardY > 70.0f) {
            navCardH = contentLimitNav - navCardY;
        }
        D2D1_RECT_F navCard = D2D1::RectF(contentX, navCardY, contentX + contentW, navCardY + navCardH);
        rt->FillRoundedRectangle(D2D1::RoundedRect(navCard, 8.0f, 8.0f), m_d2d.BrushSidebar);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(navCard, 8.0f, 8.0f), m_d2d.BrushBorderSubtle, 1.0f);

        float rH = std::min(62.0f, navCardH * 0.5f);
        drawSettingRow(contentX, navCardY + 0 * rH, contentW, rH,
                       L"Arrow keys browse files", L"Use ← and → to preview the next file in the folder.",
                       m_arrowKeyNavEnabled, BTN_SETTINGS_TOGGLE_ARROW_NAV, m_settingsToggleArrowNavRect, false);

        drawSettingRow(contentX, navCardY + 1 * rH, contentW, rH,
                       L"Wrap around at folder ends", L"Continue from the first file after the last.",
                       m_loopFolderNav, BTN_SETTINGS_TOGGLE_LOOP_FOLDER, m_settingsToggleLoopFolderRect, true);
    }
    // TAB 2: VIEWER & MEDIA
    else if (m_settingsActiveTab == 2) {
        // Six rows at the fixed pitch can overlap the Done footer on short
        // windows; compress the row pitch until the card clears the footer line.
        float contentLimit = m_settingsModalRect.bottom - 56.0f;
        float rH = 50.0f;
        float maxCardH = contentLimit - curY;
        if (6 * rH > maxCardH && maxCardH > 240.0f) rH = maxCardH / 6.0f;
        float cardH = 6 * rH;
        D2D1_RECT_F groupCard = D2D1::RectF(contentX, curY, contentX + contentW, curY + cardH);
        rt->FillRoundedRectangle(D2D1::RoundedRect(groupCard, 8.0f, 8.0f), m_d2d.BrushSidebar);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(groupCard, 8.0f, 8.0f), m_d2d.BrushBorderSubtle, 1.0f);

        drawSettingRow(contentX, curY + 0 * rH, contentW, rH,
                       L"Hide controls while viewing", L"Controls fade after a moment. Click the canvas to bring them back.",
                       m_cleanShowcaseMode, BTN_SETTINGS_TOGGLE_CLEAN_SHOWCASE, m_settingsToggleCleanShowcaseRect, false);

        drawSettingRow(contentX, curY + 1 * rH, contentW, rH,
                       L"Autoplay media", L"Start playing video and audio as soon as they open.",
                       m_autoPlayMedia, BTN_SETTINGS_TOGGLE_AUTOPLAY, m_settingsToggleAutoplayRect, false);

        drawSettingRow(contentX, curY + 2 * rH, contentW, rH,
                       L"Loop media", L"Repeat video and audio when they reach the end.",
                       m_isLooping, BTN_SETTINGS_TOGGLE_LOOP_MEDIA, m_settingsToggleLoopMediaRect, false);

        drawSettingRow(contentX, curY + 3 * rH, contentW, rH,
                       L"Detect cinema log footage", L"Apply a Rec.709 look to Log video automatically.",
                       m_autoDetectLog, BTN_SETTINGS_TOGGLE_LOG_DETECT, m_settingsToggleLogDetectRect, false);

        drawSettingRow(contentX, curY + 4 * rH, contentW, rH,
                       L"Show format badge", L"Display resolution, page count or codec in the header.",
                       m_showFormatBadge, BTN_SETTINGS_TOGGLE_FORMAT_BADGE, m_settingsToggleFormatBadgeRect, false);

        drawSettingRow(contentX, curY + 5 * rH, contentW, rH,
                       L"Keep window size", L"Don't resize the window to match each file.",
                       m_rememberWindowSize, BTN_SETTINGS_TOGGLE_REMEMBER_SIZE, m_settingsToggleRememberSizeRect, true);
    }
    // TAB 3: ABOUT & SYSTEM
    else if (m_settingsActiveTab == 3) {
        float cardH = 285.0f;
        D2D1_RECT_F groupCard = D2D1::RectF(contentX, curY, contentX + contentW, curY + cardH);
        rt->FillRoundedRectangle(D2D1::RoundedRect(groupCard, 8.0f, 8.0f), m_d2d.BrushSidebar);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(groupCard, 8.0f, 8.0f), m_d2d.BrushBorderSubtle, 1.0f);

        // App Branding Header
        float brandY = curY + 18.0f;
        float brandIconCx = contentX + 32.0f;
        float brandIconCy = brandY + 16.0f;
        m_d2d.DrawIconSettings(brandIconCx, brandIconCy, 24.0f, m_d2d.BrushAccent);

        D2D1_RECT_F bTitleR = D2D1::RectF(contentX + 56.0f, brandY, contentX + contentW - 20.0f, brandY + 20.0f);
        const WCHAR* bTitle = L"WinPreview " WINPREVIEW_VERSION_WSTR;
        rt->DrawText(bTitle, (UINT32)wcslen(bTitle), m_d2d.FontTitle ? m_d2d.FontTitle : (m_d2d.FontButton ? m_d2d.FontButton : m_d2d.FontCaption), bTitleR, m_d2d.BrushText);

        D2D1_RECT_F bSubR = D2D1::RectF(contentX + 56.0f, brandY + 20.0f, contentX + contentW - 20.0f, brandY + 36.0f);
        const WCHAR* bSub = L"Windows 10 & 11 · No telemetry · Quiet when idle";
        rt->DrawText(bSub, (UINT32)wcslen(bSub), m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaption, bSubR, m_d2d.BrushTextMuted);

        float divY = brandY + 46.0f;
        rt->DrawLine(D2D1::Point2F(contentX + 16.0f, divY), D2D1::Point2F(contentX + contentW - 16.0f, divY), m_d2d.BrushBorderSubtle, 1.0f);

        // Diagnostic rows
        auto drawDiagRow = [&](float y, const wchar_t* label, const wchar_t* val, bool isGreen) {
            D2D1_RECT_F lR = D2D1::RectF(contentX + 20.0f, y, contentX + 220.0f, y + 18.0f);
            rt->DrawText(label, (UINT32)wcslen(label), m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaption, lR, m_d2d.BrushTextMuted);

            D2D1_RECT_F vR = D2D1::RectF(contentX + 220.0f, y, contentX + contentW - 20.0f, y + 18.0f);
            rt->DrawText(val, (UINT32)wcslen(val), m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaption, vR,
                         isGreen ? (m_d2d.BrushGreen ? (ID2D1Brush*)m_d2d.BrushGreen : (ID2D1Brush*)m_d2d.BrushAccent) : (ID2D1Brush*)m_d2d.BrushText);
        };

        float rowY = divY + 14.0f;
        bool hookOk = ExplorerHook::IsHookInstalled();
        drawDiagRow(rowY, L"Spacebar preview",
                    hookOk ? L"Active in Explorer" : L"Inactive · restart WinPreview",
                    hookOk);
        rowY += 24.0f;
        drawDiagRow(rowY, L"Rendering", L"Direct2D · hardware accelerated", false);
        rowY += 24.0f;
        bool vlcOk = m_media.IsAvailable() || m_media.Initialize(m_hwnd);
        drawDiagRow(rowY, L"Media playback",
                    vlcOk ? L"VLC detected" : L"Install VLC to play video",
                    false);

        float div2Y = rowY + 32.0f;
        rt->DrawLine(D2D1::Point2F(contentX + 16.0f, div2Y), D2D1::Point2F(contentX + contentW - 16.0f, div2Y), m_d2d.BrushBorderSubtle, 1.0f);

        // Action buttons (Zen Editorial Tech Monospace Chips)
        float actBtnY = div2Y + 12.0f;
        float actBtnW = 180.0f;
        float actBtnH = 32.0f;

        m_settingsAboutUpdateBtn = D2D1::RectF(contentX + 16.0f, actBtnY, contentX + 16.0f + actBtnW, actBtnY + actBtnH);
        D2D1_ROUNDED_RECT upR = D2D1::RoundedRect(m_settingsAboutUpdateBtn, 6.0f, 6.0f);
        if (m_hoveredButtonId == BTN_SETTINGS_ABOUT_UPDATE_NOW) rt->FillRoundedRectangle(upR, m_d2d.BrushHover);
        else rt->FillRoundedRectangle(upR, m_d2d.BrushChipBg ? m_d2d.BrushChipBg : m_d2d.BrushCard);
        rt->DrawRoundedRectangle(upR, m_d2d.BrushChipBorder ? m_d2d.BrushChipBorder : m_d2d.BrushBorder, 1.0f);
        const WCHAR* upTxt = L"Check for updates";
        rt->DrawText(upTxt, (UINT32)wcslen(upTxt), btnCenterFont, m_settingsAboutUpdateBtn, m_d2d.BrushText);

        m_settingsAboutGithubBtn = D2D1::RectF(m_settingsAboutUpdateBtn.right + 12.0f, actBtnY, m_settingsAboutUpdateBtn.right + 12.0f + 160.0f, actBtnY + actBtnH);
        D2D1_ROUNDED_RECT ghR = D2D1::RoundedRect(m_settingsAboutGithubBtn, 6.0f, 6.0f);
        if (m_hoveredButtonId == BTN_SETTINGS_ABOUT_GITHUB) rt->FillRoundedRectangle(ghR, m_d2d.BrushHover);
        else rt->FillRoundedRectangle(ghR, m_d2d.BrushChipBg ? m_d2d.BrushChipBg : m_d2d.BrushCard);
        rt->DrawRoundedRectangle(ghR, m_d2d.BrushChipBorder ? m_d2d.BrushChipBorder : m_d2d.BrushBorder, 1.0f);
        const WCHAR* ghTxt = L"View on GitHub";
        rt->DrawText(ghTxt, (UINT32)wcslen(ghTxt), btnCenterFont, m_settingsAboutGithubBtn, m_d2d.BrushTextMuted);
    }

    // 8. Bottom Footer with Status indicator and Done button
    float footY = m_settingsModalRect.bottom - 46.0f;
    rt->DrawLine(D2D1::Point2F(m_settingsModalRect.left + padX, footY), D2D1::Point2F(m_settingsModalRect.right - padX, footY), m_d2d.BrushBorderSubtle, 1.0f);

    float footContentY = footY + 8.0f;

    // Status Indicator Dot (Emerald Green - One color, one meaning)
    float dotX = m_settingsModalRect.left + padX + 8.0f;
    float dotY = footContentY + 14.0f;
    D2D1_ELLIPSE statusDot = D2D1::Ellipse(D2D1::Point2F(dotX, dotY), 4.0f, 4.0f);
    rt->FillEllipse(statusDot, m_d2d.BrushGreen ? (ID2D1Brush*)m_d2d.BrushGreen : (ID2D1Brush*)m_d2d.BrushAccent);

    HotkeyConfig curCfg = ExplorerHook::GetHotkeyConfig();
    std::wstring statusMsg = (curCfg.name == L"Space") ? L"Spacebar preview is on"
                                                       : (curCfg.name + L" preview is on");
    D2D1_RECT_F statusTextR = D2D1::RectF(dotX + 10.0f, footContentY + 6.0f, dotX + 350.0f, footContentY + 24.0f);
    rt->DrawText(statusMsg.c_str(), (UINT32)statusMsg.length(), m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaption, statusTextR,
                 m_d2d.BrushGreen ? (ID2D1Brush*)m_d2d.BrushGreen : (ID2D1Brush*)m_d2d.BrushAccent);

    // Done button
    float doneW = 100.0f;
    float doneH = 32.0f;
    float doneX = m_settingsModalRect.right - padX - doneW;
    m_settingsDoneBtn = D2D1::RectF(doneX, footContentY, doneX + doneW, footContentY + doneH);
    D2D1_ROUNDED_RECT doneR = D2D1::RoundedRect(m_settingsDoneBtn, 6.0f, 6.0f);

    if (m_pressedButtonId == BTN_SETTINGS_DONE) {
        float halfW = doneW * 0.5f;
        float halfH = doneH * 0.5f;
        float dcx = doneX + halfW;
        float dcy = footContentY + halfH;
        D2D1_ROUNDED_RECT insetR = D2D1::RoundedRect(D2D1::RectF(dcx - halfW * 0.96f, dcy - halfH * 0.96f + 0.5f, dcx + halfW * 0.96f, dcy + halfH * 0.96f + 0.5f), 5.5f, 5.5f);
        rt->FillRoundedRectangle(insetR, m_d2d.BrushAccent);
    } else if (m_hoveredButtonId == BTN_SETTINGS_DONE) {
        rt->FillRoundedRectangle(doneR, m_d2d.BrushAccent);
        rt->DrawRoundedRectangle(doneR, m_d2d.BrushText, 1.2f);
    } else {
        rt->FillRoundedRectangle(doneR, m_d2d.BrushAccent);
    }
    const WCHAR* doneText = L"Done";
    rt->DrawText(doneText, (UINT32)wcslen(doneText), btnCenterFont, m_settingsDoneBtn, m_d2d.BrushText);

    if (pushLayer && m_settingsLayer) {
        rt->PopLayer();
    }
    if (!m_showSettings) {
        clearHitboxes();
    }
}

bool AppWindow::CreateHudWindow() {
    if (m_hudHwnd) return true;

    WNDCLASSEXW wc{};

    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = HudWndProc;
    wc.hInstance = m_hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"WinPreviewMediaHud";
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);

    int hudW = (int)(660.0f * m_dpiScale + 0.5f);
    int hudH = (int)(54.0f * m_dpiScale + 0.5f);
    int cornerR = (int)(26.0f * m_dpiScale + 0.5f);

    m_hudHwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"WinPreviewMediaHud",
        L"",
        WS_POPUP,
        -9999, -9999, hudW, hudH,
        m_hwnd,
        NULL,
        m_hInstance,
        this
    );

    if (!m_hudHwnd) return false;
    SetWindowLongPtr(m_hudHwnd, GWLP_USERDATA, (LONG_PTR)this);
    ShowWindow(m_hudHwnd, SW_HIDE);

    HRGN hRgn = CreateRoundRectRgn(0, 0, hudW + 1, hudH + 1, cornerR, cornerR);
    SetWindowRgn(m_hudHwnd, hRgn, TRUE);

    SetLayeredWindowAttributes(m_hudHwnd, 0, 0, LWA_ALPHA);

    // Create D2D Render Target for HUD
    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f * m_dpiScale, 96.0f * m_dpiScale
    );
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        m_hudHwnd, D2D1::SizeU((UINT32)hudW, (UINT32)hudH), D2D1_PRESENT_OPTIONS_RETAIN_CONTENTS
    );

    HRESULT hr = m_d2d.GetD2DFactory()->CreateHwndRenderTarget(rtProps, hwndProps, &m_hudRenderTarget);
    if (FAILED(hr)) return false;

    m_hudRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    m_hudRenderTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);

    // Create HUD solid color brushes (Obsidian & Zen Editorial Tech Dark Palette)
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.047f, 0.047f, 0.059f, 0.96f), &m_hudBrushBg);             // Deep Obsidian (#0C0C0F)
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.133f, 0.133f, 0.157f, 1.0f), &m_hudBrushBorder);         // Precision Border (#222228)
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.973f, 0.973f, 0.980f, 1.0f), &m_hudBrushText);           // Pure text (#F8F8FA)
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.520f, 0.520f, 0.560f, 1.0f), &m_hudBrushTextMuted);      // Muted text (#85858F)
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.039f, 0.518f, 1.000f, 1.0f), &m_hudBrushAccent);         // Electric Cyan / Apple Blue (#0A84FF)
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.039f, 0.518f, 1.000f, 0.35f), &m_hudBrushAccentGlow);    // Accent Glow
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f), &m_hudBrushHover);               // Hover overlay
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f), &m_hudBrushActive);              // Active overlay
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.118f, 0.118f, 0.133f, 1.0f), &m_hudBrushTrack);          // Unfilled Track (#1E1E22)
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.035f, 0.035f, 0.043f, 0.96f), &m_hudBrushTooltipBg);      // Tooltip Surface (#09090B)
    m_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.149f, 0.149f, 0.184f, 1.0f), &m_hudBrushTooltipBorder);  // Tooltip Border (#26262F)

    return true;
}

void AppWindow::DestroyHudWindow() {
    SafeRelease(m_hudBrushBg);
    SafeRelease(m_hudBrushBorder);
    SafeRelease(m_hudBrushText);
    SafeRelease(m_hudBrushTextMuted);
    SafeRelease(m_hudBrushAccent);
    SafeRelease(m_hudBrushAccentGlow);
    SafeRelease(m_hudBrushHover);
    SafeRelease(m_hudBrushActive);
    SafeRelease(m_hudBrushTrack);
    SafeRelease(m_hudBrushTooltipBg);
    SafeRelease(m_hudBrushTooltipBorder);
    SafeRelease(m_hudRenderTarget);
    if (m_hudHwnd) {
        DestroyWindow(m_hudHwnd);
        m_hudHwnd = nullptr;
    }
}

void AppWindow::UpdateHudPosition() {
    if (!m_hudHwnd || m_docType != DocumentType::Media || !IsWindowVisible(m_hwnd) || IsIconic(m_hwnd)) {
        if (m_hudHwnd && IsWindowVisible(m_hudHwnd)) ShowWindow(m_hudHwnd, SW_HIDE);
        return;
    }
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int clientW = rc.right - rc.left;
    int clientH = rc.bottom - rc.top;

    float maxHudWDip = 660.0f;
    float clientWDip = PxToDip(clientW);
    float hudWDip = (std::min)(maxHudWDip, clientWDip - 24.0f);
    if (hudWDip < 320.0f) hudWDip = (std::max)(280.0f, clientWDip - 12.0f);
    float hudHDip = 54.0f;

    int hudW = (int)(hudWDip * m_dpiScale + 0.5f);
    int hudH = (int)(hudHDip * m_dpiScale + 0.5f);

    POINT pt = { (clientW - hudW) / 2, clientH - hudH - (int)(24.0f * m_dpiScale + 0.5f) };
    ClientToScreen(m_hwnd, &pt);

    RECT currentHudRc;
    GetWindowRect(m_hudHwnd, &currentHudRc);
    int curW = currentHudRc.right - currentHudRc.left;
    int curH = currentHudRc.bottom - currentHudRc.top;

    int cornerR = (int)(26.0f * m_dpiScale + 0.5f);
    if (curW != hudW || curH != hudH) {
        SetWindowPos(m_hudHwnd, HWND_TOP, pt.x, pt.y, hudW, hudH, SWP_NOACTIVATE);
        HRGN hRgn = CreateRoundRectRgn(0, 0, hudW + 1, hudH + 1, cornerR, cornerR);
        SetWindowRgn(m_hudHwnd, hRgn, TRUE);
        if (m_hudRenderTarget) {
            m_hudRenderTarget->Resize(D2D1::SizeU((UINT32)hudW, (UINT32)hudH));
            m_hudRenderTarget->SetDpi(96.0f * m_dpiScale, 96.0f * m_dpiScale);
        }
        if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
    } else {
        SetWindowPos(m_hudHwnd, HWND_TOP, pt.x, pt.y, hudW, hudH, SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

void AppWindow::CloseCurrentPreview() {
    SaveBookProgress();
    // The media engine keeps its video window for reuse: drop any menu hole
    // before the surface is hidden, or the next video opens already clipped.
    CloseThemedMenu();
    // 1. Reset all transient modals, menus, and drawers
    m_showSettings = false;
    m_settingsAnim = 0.0f;
    m_settingsModalRect = {};
    m_showInspector = false;
    m_inspectorAnim = 0.0f;
    m_inspectorRect = {};
    m_showSearch = false;
    m_searchAnim = 0.0f;
    m_searchBarRect = {};
    KillTimer(m_hwnd, TIMER_SEARCH_DEBOUNCE);
    m_searchQuery.clear();
    m_searchMatches.clear();
    m_currentMatchIndex = -1;
    m_isCropActive = false;
    m_cropDragHandle = 0;
    CloseThemedMenu();
    m_showOverflowMenu = false;
    m_overflowMenuAnim = 0.0f;
    m_overflowMenuRect = {};
    m_toastOpacity = 0.0f;
    m_toastMessage.clear();
    m_dockOpacity = 0.0f;
    m_dockTargetOpacity = 0.0f;
    m_guiVisible = false;
    ExplorerHook::SetSuppressSpaceClose(false);

    // 2. Unload media / documents and release memory immediately
    if (m_docType == DocumentType::Media) {
        if (m_media.IsPlaying()) {
            m_media.Pause();
        }
        m_media.ShowVideoWindow(false);
        m_media.CloseMedia();
    }
    // Save editor work before the document buffers disappear. Previously only
    // folder navigation saved, so Esc / Alt+F4 / focus loss discarded edits.
    if ((m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) && m_text.IsModified()) {
        m_text.SaveFile();
    }
    ++m_pdfRasterGen; // invalidate any in-flight raster payload
    if (m_pdfRasterCtx) m_pdfRasterCtx->requestedGen.store(m_pdfRasterGen, std::memory_order_release);
    m_pdf.CloseDocument();
    SafeRelease(m_pdfPageBitmap);
    ReleaseImageBitmap();
    SafeRelease(m_audioAlbumArt);
    SafeRelease(m_audioAlbumBrush);
    SafeRelease(m_officeBitmap);
    m_svg.Close();
    m_font.Close();
    m_rtf.Close();
    m_html.Close();
    m_htmlBounds = {};
    DestroyTooltipOverlay();
    if (m_videoInputHwnd) { DestroyWindow(m_videoInputHwnd); m_videoInputHwnd = nullptr; }
    m_keyboardFocusId = 0;
    m_folder.Close();
    m_md.Close();
    m_office.Close();
    m_comic.Close();
    m_text.Close();
    m_system.Close();
    ClearThumbnails();
    SafeRelease(m_unsupportedIconBitmap);
    m_unsupportedTypeName.clear();
    m_unsupportedSizeStr.clear();
    m_unsupportedDateStr.clear();
    m_unsupportedHexDump.clear();

    // 3. Reset document metadata & transform state
    m_docType = DocumentType::None;
    m_currentFilePath.clear();
    m_fileName.clear();
    m_isAudioOnly = false;
    m_hasAdaptedVideoWindow = false;
    m_videoWidth = 0;
    m_videoHeight = 0;
    m_zoom = 1.0f;
    m_panX = 0.0f;
    m_panY = 0.0f;
    m_rotation = 0;
    m_flipH = false;
    m_flipV = false;
    m_isDragging = false;
    m_isMomentumActive = false;
    m_dragVelX = 0.0f;
    m_dragVelY = 0.0f;
    m_isSelectingText = false;
    m_selStartIndex = -1;
    m_selEndIndex = -1;
    m_isScrubbing = false;
    m_isVolDragging = false;
    m_isWaveformSeeking = false;
    m_pressedButtonId = BTN_NONE;
    m_hoveredButtonId = BTN_NONE;

    UpdateWindowTitle();
    SetCursorVisibility(true);
}

void AppWindow::HideMainWindow() {
    ClearMenuChildClip();
    if (m_hudHwnd) {
        ShowWindow(m_hudHwnd, SW_HIDE);
    }
    HideUpdatePopup();
    m_hudOpacity = 0.0f;
    m_hudTargetOpacity = 0.0f;
    if (GetCapture() == m_hwnd || (m_hudHwnd && GetCapture() == m_hudHwnd)) {
        ReleaseCapture();
    }
    KillTimer(m_hwnd, 1);
    m_animTimerRunning = false;
    m_lastHideTime = GetTickCount();

    CloseCurrentPreview();

    ShowWindow(m_hwnd, SW_HIDE);
}

void AppWindow::SetCursorVisibility(bool visible) {
    if (m_cursorVisible == visible) return;
    m_cursorVisible = visible;
    if (visible) {
        SetCursor(LoadCursor(NULL, IDC_ARROW));
    } else {
        SetCursor(NULL);
    }
}

void AppWindow::EnsureAnimTimer() {
    // Arms (or re-arms) the 16ms render pump. SetTimer is deliberately called
    // even when the flag says the pump is running: a lost timer must never leave
    // the dock frozen between its start and target opacity, which looked like
    // the toolbar refusing to appear after a click.
    if (!m_hwnd || !IsWindow(m_hwnd)) return;
    if (!IsWindowVisible(m_hwnd) || IsIconic(m_hwnd)) return;
    SetTimer(m_hwnd, 1, 16, NULL);
    m_animTimerRunning = true;
}

void AppWindow::MaybeSleepAnimTimer(bool animationsActive) {
    if (!animationsActive && m_animTimerRunning) {
        m_animTimerRunning = false;
        KillTimer(m_hwnd, 1);
    }
}

void AppWindow::WakeAllUiAndCursor(const char* reason) {
    // Any input can start an animation (hover fades, dock reveal, playback); re-arm first.
    ++m_wakeCount;
    m_lastWakeTick = GetTickCount64();
    if (reason) {
        if (!strcmp(reason, "WM_MOUSEMOVE")) m_wakeCode = 1;
        else if (!strcmp(reason, "WM_TIMER_FALLBACK")) m_wakeCode = 2;
        else if (!strcmp(reason, "MOUSE_CLICK")) m_wakeCode = 3;
        else if (!strcmp(reason, "WM_ACTIVATE")) m_wakeCode = 4;
        else if (!strcmp(reason, "TOAST")) m_wakeCode = 5;
        else m_wakeCode = 9;

        // Only pointer movement earns the "don't hide immediately" grace period.
        // Activations and clicks do not: a click after them must work at once.
        const bool byPointer =
            !strcmp(reason, "WM_MOUSEMOVE") || !strcmp(reason, "VIDEO_MOUSEMOVE") ||
            !strcmp(reason, "HUD_MOUSEMOVE") || !strcmp(reason, "WM_TIMER_FALLBACK");
        if (byPointer) m_guiRevealedByMouseMove = true;
        else if (strcmp(reason, "MOUSE_CLICK") != 0) m_guiRevealedByMouseMove = false;
    }
    EnsureAnimTimer();
    m_inactivityMs = 0;

    // Mouse movement always reveals the chrome. Auto-hide is handled by the
    // inactivity timer, exactly like a normal video/image viewer.
    if (!m_guiVisible) m_guiRevealedAt = GetTickCount64();
    m_guiVisible = true;
    m_dockTargetOpacity = 1.0f;

    if (m_docType == DocumentType::Media && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
        m_hudTargetOpacity = 255.0f;
        UpdateHudPosition();
        if (m_hudHwnd) {
            ShowWindow(m_hudHwnd, SW_SHOWNOACTIVATE);
            InvalidateRect(m_hudHwnd, NULL, FALSE);
        }
    } else {
        m_hudTargetOpacity = 0.0f;
        m_hudOpacity = 0.0f;
        if (m_hudHwnd && IsWindowVisible(m_hudHwnd)) {
            ShowWindow(m_hudHwnd, SW_HIDE);
        }
    }

    SetCursorVisibility(true);

    POINT curPos;
    if (GetCursorPos(&curPos)) {
        m_lastGlobalMousePos = curPos;
        POINT clPt = curPos;
        ScreenToClient(m_hwnd, &clPt);
        m_lastActiveMousePos = clPt;
    }

    InvalidateRect(m_hwnd, NULL, FALSE);
}

void AppWindow::ToggleGuiVisibility() {
    SetGuiVisibility(!m_guiVisible);
}

void AppWindow::SetGuiVisibility(bool visible) {
    m_lastChromeToggleTick = GetTickCount64();
    if (visible && !m_guiVisible) m_guiRevealedAt = GetTickCount64();
    m_guiVisible = visible;
    m_inactivityMs = 0;
    EnsureAnimTimer();

    if (visible) {
        m_dockTargetOpacity = 1.0f;
        if (m_docType == DocumentType::Media && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
            m_hudTargetOpacity = 255.0f;
            UpdateHudPosition();
            if (m_hudHwnd) {
                ShowWindow(m_hudHwnd, SW_SHOWNOACTIVATE);
                InvalidateRect(m_hudHwnd, NULL, FALSE);
            }
        }
        SetCursorVisibility(true);
    } else {
        m_dockTargetOpacity = 0.0f;
        m_guiRevealedByMouseMove = false;
        if (m_docType == DocumentType::Media) {
            // Fade the HUD out; the timer hides the window once alpha reaches 0.
            m_hudTargetOpacity = 0.0f;
        }
        CloseThemedMenu();
        SetCursorVisibility(false);
    }
    InvalidateRect(m_hwnd, NULL, FALSE);
    if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
}

void AppWindow::DrawHudIconButton(const D2D1_RECT_F& rect, IconType icon, int buttonId, bool enabled) {
    if (!m_hudRenderTarget) return;
    float cx = rect.left + (rect.right - rect.left) / 2.0f;
    float cy = rect.top + (rect.bottom - rect.top) / 2.0f;

    // Center Hero Play/Pause Button
    if (buttonId == BTN_PLAY_PAUSE) {
        float heroR = std::min((rect.right - rect.left), (rect.bottom - rect.top)) / 2.0f;
        if (m_hudPressedButtonId == buttonId && enabled) {
            heroR *= 0.96f;
            cy += 0.5f;
        }
        D2D1_ELLIPSE heroCircle = D2D1::Ellipse(D2D1::Point2F(cx, cy), heroR, heroR);

        if (m_hudPressedButtonId == buttonId && enabled) {
            m_hudRenderTarget->FillEllipse(heroCircle, m_hudBrushAccent);
        } else if (m_hudHoveredButtonId == buttonId && enabled) {
            D2D1_ELLIPSE glowCircle = D2D1::Ellipse(D2D1::Point2F(cx, cy), heroR + 3.0f, heroR + 3.0f);
            m_hudRenderTarget->FillEllipse(glowCircle, m_hudBrushAccentGlow);
            m_hudRenderTarget->FillEllipse(heroCircle, m_hudBrushAccent);
        } else {
            m_hudRenderTarget->FillEllipse(heroCircle, m_hudBrushAccent);
        }

        ID2D1Brush* iconBrush = (ID2D1Brush*)m_hudBrushText;
        float playIconSize = (m_hudPressedButtonId == buttonId && enabled) ? (18.0f * 0.96f) : 18.0f;
        if (icon == ICON_PLAY) {
            m_d2d.DrawIconPlay(cx + 1.2f, cy, playIconSize, iconBrush, m_hudRenderTarget);
        } else {
            m_d2d.DrawIconPause(cx, cy, playIconSize, iconBrush, m_hudRenderTarget);
        }
        return;
    }

    D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(rect, 8.0f, 8.0f);
    float iconSize = 16.0f;

    bool isLoopActive = (buttonId == BTN_HUD_LOOP) && m_isLooping;

    if (m_hudPressedButtonId == buttonId && enabled) {
        float halfW = (rect.right - rect.left) * 0.5f;
        float halfH = (rect.bottom - rect.top) * 0.5f;
        D2D1_RECT_F insetRect = D2D1::RectF(cx - halfW * 0.96f, cy - halfH * 0.96f + 0.5f, cx + halfW * 0.96f, cy + halfH * 0.96f + 0.5f);
        D2D1_ROUNDED_RECT insetR = D2D1::RoundedRect(insetRect, 7.5f, 7.5f);
        m_hudRenderTarget->FillRoundedRectangle(insetR, m_hudBrushActive);
        iconSize *= 0.96f;
        cy += 0.5f;
    } else if (isLoopActive) {
        m_hudRenderTarget->FillRoundedRectangle(rrect, m_hudBrushActive);
        m_hudRenderTarget->DrawRoundedRectangle(rrect, m_hudBrushAccent, 1.2f);
    } else if (m_hudHoveredButtonId == buttonId && enabled) {
        m_hudRenderTarget->FillRoundedRectangle(rrect, m_hudBrushHover);
    }

    ID2D1Brush* brush = isLoopActive ? (ID2D1Brush*)m_hudBrushAccent :
                        (enabled ? (ID2D1Brush*)m_hudBrushText : (ID2D1Brush*)m_hudBrushTextMuted);

    switch (icon) {
        case ICON_PLAY:         m_d2d.DrawIconPlay(cx, cy, iconSize, brush, m_hudRenderTarget); break;
        case ICON_PAUSE:        m_d2d.DrawIconPause(cx, cy, iconSize, brush, m_hudRenderTarget); break;
        case ICON_SKIP_BACK:    m_d2d.DrawIconSkipBack(cx, cy, iconSize, brush, m_hudRenderTarget); break;
        case ICON_SKIP_FORWARD: m_d2d.DrawIconSkipForward(cx, cy, iconSize, brush, m_hudRenderTarget); break;
        case ICON_LOOP:         m_d2d.DrawIconLoop(cx, cy, iconSize, m_isLooping, brush, m_hudRenderTarget); break;
        case ICON_VOLUME:       m_d2d.DrawIconVolume(cx, cy, iconSize, m_media.IsMuted(), brush, m_hudRenderTarget); break;
        case ICON_FULLSCREEN:   m_d2d.DrawIconFullscreen(cx, cy, iconSize, m_isFullscreen, brush, m_hudRenderTarget); break;
        case ICON_MORE:         m_d2d.DrawIconHamburger(cx, cy, iconSize, brush, m_hudRenderTarget); break;
        case ICON_SETTINGS:     m_d2d.DrawIconSettings(cx, cy, iconSize, brush, m_hudRenderTarget); break;
        default: break;
    }
}

void AppWindow::RenderHud() {
    if (!m_hudRenderTarget) return;

    // Keep the render target in lockstep with the HUD window's real pixel size and
    // DPI, so a resize can never leave the pill drawing past its own right edge.
    {
        RECT hrc = {};
        GetClientRect(m_hudHwnd, &hrc);
        UINT32 cw = (UINT32)(std::max)(1L, hrc.right);
        UINT32 ch = (UINT32)(std::max)(1L, hrc.bottom);
        D2D1_SIZE_U px = m_hudRenderTarget->GetPixelSize();
        if (px.width != cw || px.height != ch) {
            m_hudRenderTarget->Resize(D2D1::SizeU(cw, ch));
        }
        m_hudRenderTarget->SetDpi(96.0f * m_dpiScale, 96.0f * m_dpiScale);
    }

    m_hudRenderTarget->BeginDraw();
    m_hudRenderTarget->Clear(D2D1::ColorF(0.047f, 0.047f, 0.059f, 0.96f));

    RECT clientRc = {};
    GetClientRect(m_hudHwnd, &clientRc);
    float hudW = PxToDip((std::max)(1L, clientRc.right));
    float hudH = PxToDip((std::max)(1L, clientRc.bottom));

    D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, hudW - 0.5f, hudH - 0.5f), 26.0f, 26.0f);
    m_hudRenderTarget->DrawRoundedRectangle(rrect, m_hudBrushBorder, 1.2f);

    float btnY = (hudH - 32.0f) / 2.0f;
    float btnH = 32.0f;

    // Reset hitboxes
    m_hudBtnSkipBack = {};
    m_hudBtnPlayPause = {};
    m_hudBtnSkipForward = {};
    m_hudScrubber = {};
    m_hudBtnLoop = {};
    m_hudBtnLog = {};
    m_hudBtnMute = {};
    m_hudVolSlider = {};
    m_hudBtnFullscreen = {};
    m_hudBtnMore = {};

    float curLeftX = 14.0f;

    // 1. Grouped transport controls on left
    bool showSkipButtons = (hudW >= 420.0f);
    if (showSkipButtons) {
        m_hudBtnSkipBack = D2D1::RectF(curLeftX, btnY, curLeftX + 30.0f, btnY + btnH);
        DrawHudIconButton(m_hudBtnSkipBack, ICON_SKIP_BACK, BTN_SKIP_BACK);
        curLeftX += 34.0f;
    }

    // Play / Pause button
    m_hudBtnPlayPause = D2D1::RectF(curLeftX, btnY, curLeftX + 34.0f, btnY + btnH);
    DrawHudIconButton(m_hudBtnPlayPause, m_media.IsPlaying() ? ICON_PAUSE : ICON_PLAY, BTN_PLAY_PAUSE);
    curLeftX += 38.0f;

    if (showSkipButtons) {
        m_hudBtnSkipForward = D2D1::RectF(curLeftX, btnY, curLeftX + 30.0f, btnY + btnH);
        DrawHudIconButton(m_hudBtnSkipForward, ICON_SKIP_FORWARD, BTN_SKIP_FORWARD);
        curLeftX += 34.0f;
    }

    // Elapsed time readout
    libvlc_time_t curTime = m_media.GetTime();
    std::wstring curTimeStr = m_media.FormatTime(curTime);
    float timeTextW = 44.0f;
    D2D1_RECT_F curTimeRect = D2D1::RectF(curLeftX, btnY + 7.0f, curLeftX + timeTextW, btnY + btnH);
    IDWriteTextFormat* timeFont = m_d2d.FontTimer ? m_d2d.FontTimer : m_d2d.FontCaption;
    m_hudRenderTarget->DrawText(curTimeStr.c_str(), (UINT32)curTimeStr.length(), timeFont, curTimeRect, m_hudBrushText);
    curLeftX += timeTextW + 8.0f;

    // Right controls (laid out from right to left)
    float curRightX = hudW - 14.0f;

    // Fullscreen button
    curRightX -= 30.0f;
    m_hudBtnFullscreen = D2D1::RectF(curRightX, btnY, curRightX + 30.0f, btnY + btnH);
    DrawHudIconButton(m_hudBtnFullscreen, ICON_FULLSCREEN, BTN_FULLSCREEN);

    // Decide which optional controls still fit. Everything below is drawn right to
    // left, so we reserve room for the scrubber and the duration readout first and
    // drop the least important controls when the pill gets narrow.
    const float kTimeReserve = timeTextW + 8.0f;
    const float kScrubReserve = 46.0f;
    bool showVolSlider = true;
    bool showMute = true;
    bool showLoop = true;
    bool showLog = (!m_isAudioOnly);
    const float kFullscreenW = 30.0f;
    const float kMoreW = 32.0f;   // 4 gap + 28 button
    const float kVolW = 58.0f;    // 8 gap + 50 slider
    const float kMuteW = 34.0f;   // 4 gap + 30 button
    const float kLoopW = 34.0f;
    const float kLogW = 46.0f;    // 6 gap + 40 pill
    const bool showMore = (hudW >= 300.0f);
    const float rightBudget = hudW - 14.0f - curLeftX - kTimeReserve - kScrubReserve;
    auto rightGroupW = [&]() {
        float w = kFullscreenW;
        if (showMore) w += kMoreW;
        if (showVolSlider) w += kVolW;
        if (showMute) w += kMuteW;
        if (showLoop) w += kLoopW;
        if (showLog) w += kLogW;
        return w;
    };
    if (rightGroupW() > rightBudget && showLog) showLog = false;
    if (rightGroupW() > rightBudget && showLoop) showLoop = false;
    if (rightGroupW() > rightBudget && showVolSlider) showVolSlider = false;
    if (rightGroupW() > rightBudget && showMute) showMute = false;

    // More actions (file info, open with, settings) - same menu as a right-click
    if (showMore) {
        curRightX -= 4.0f;
        curRightX -= 28.0f;
        m_hudBtnMore = D2D1::RectF(curRightX, btnY, curRightX + 28.0f, btnY + btnH);
        DrawHudIconButton(m_hudBtnMore, ICON_MORE, BTN_HUD_MORE);
    }

    if (showVolSlider) {
        curRightX -= 8.0f;
        float volW = 50.0f;
        curRightX -= volW;
        float volX = curRightX;
        m_hudVolSlider = D2D1::RectF(volX, btnY + 4.0f, volX + volW, btnY + btnH - 4.0f);
        D2D1_ROUNDED_RECT volBg = D2D1::RoundedRect(D2D1::RectF(volX, btnY + 14.0f, volX + volW, btnY + 18.0f), 2.0f, 2.0f);
        m_hudRenderTarget->FillRoundedRectangle(volBg, m_hudBrushTrack);

        float volFrac = (float)m_media.GetVolume() / 100.0f;
        float volFill = (std::clamp)(volFrac, 0.0f, 1.0f) * volW;
        if (volFill > 0.0f) {
            D2D1_ROUNDED_RECT volFillRect = D2D1::RoundedRect(D2D1::RectF(volX, btnY + 14.0f, volX + volFill, btnY + 18.0f), 2.0f, 2.0f);
            m_hudRenderTarget->FillRoundedRectangle(volFillRect, m_hudBrushText);
            m_hudRenderTarget->FillEllipse(D2D1::Ellipse(D2D1::Point2F(volX + volFill, btnY + 16.0f), 4.5f, 4.5f), m_hudBrushText);
        }
    }

    if (showMute) {
        curRightX -= 4.0f;
        curRightX -= 30.0f;
        m_hudBtnMute = D2D1::RectF(curRightX, btnY, curRightX + 30.0f, btnY + btnH);
        DrawHudIconButton(m_hudBtnMute, ICON_VOLUME, BTN_MUTE);
    }

    if (showLoop) {
        curRightX -= 4.0f;
        curRightX -= 30.0f;
        m_hudBtnLoop = D2D1::RectF(curRightX, btnY, curRightX + 30.0f, btnY + btnH);
        DrawHudIconButton(m_hudBtnLoop, ICON_LOOP, BTN_HUD_LOOP);
    }

    if (showLog) {
        curRightX -= 6.0f;
        float logBtnW = 40.0f;
        curRightX -= logBtnW;
        m_hudBtnLog = D2D1::RectF(curRightX, btnY + 2.0f, curRightX + logBtnW, btnY + btnH - 2.0f);

        bool isLogActive = m_media.IsLogTransformActive();
        bool isHovered = (m_hudHoveredButtonId == BTN_LOG_LUT);
        bool isPressed = (m_hudPressedButtonId == BTN_LOG_LUT);

        D2D1_RECT_F logRect = m_hudBtnLog;
        float logCornerR = 6.0f;
        if (isPressed) {
            float halfW = (logRect.right - logRect.left) * 0.5f;
            float halfH = (logRect.bottom - logRect.top) * 0.5f;
            float lcx = logRect.left + halfW;
            float lcy = logRect.top + halfH;
            logRect = D2D1::RectF(lcx - halfW * 0.96f, lcy - halfH * 0.96f + 0.5f, lcx + halfW * 0.96f, lcy + halfH * 0.96f + 0.5f);
            logCornerR = 5.5f;
        }

        D2D1_ROUNDED_RECT logPill = D2D1::RoundedRect(logRect, logCornerR, logCornerR);
        if (isPressed) {
            if (m_hudBrushActive) m_hudRenderTarget->FillRoundedRectangle(logPill, m_hudBrushActive);
            if (isLogActive && m_hudBrushAccent) m_hudRenderTarget->DrawRoundedRectangle(logPill, m_hudBrushAccent, 1.2f);
        } else if (isLogActive) {
            if (m_hudBrushAccentGlow) m_hudRenderTarget->FillRoundedRectangle(logPill, m_hudBrushAccentGlow);
            if (m_hudBrushAccent) m_hudRenderTarget->DrawRoundedRectangle(logPill, m_hudBrushAccent, 1.2f);
        } else if (isHovered) {
            if (m_hudBrushHover) m_hudRenderTarget->FillRoundedRectangle(logPill, m_hudBrushHover);
            if (m_hudBrushBorder) m_hudRenderTarget->DrawRoundedRectangle(logPill, m_hudBrushBorder, 1.0f);
        } else {
            if (m_hudBrushTrack) m_hudRenderTarget->DrawRoundedRectangle(logPill, m_hudBrushTrack, 1.0f);
        }

        ID2D1SolidColorBrush* txtBrush = isLogActive ? m_hudBrushText : m_hudBrushTextMuted;
        const wchar_t* badgeText = isLogActive ? L"709" : L"LOG";
        m_hudRenderTarget->DrawText(
            badgeText, (UINT32)wcslen(badgeText),
            m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaption,
            D2D1::RectF(logRect.left, logRect.top + (isPressed ? 3.5f : 3.0f), logRect.right, logRect.bottom),
            txtBrush,
            D2D1_DRAW_TEXT_OPTIONS_NONE
        );
    }

    // Total Duration readout
    libvlc_time_t totalLen = m_media.GetLength();
    std::wstring totalTimeStr = m_media.FormatTime(totalLen);
    curRightX -= (timeTextW + 8.0f);
    D2D1_RECT_F totalTimeRect = D2D1::RectF(curRightX, btnY + 7.0f, curRightX + timeTextW, btnY + btnH);
    m_hudRenderTarget->DrawText(totalTimeStr.c_str(), (UINT32)totalTimeStr.length(), timeFont, totalTimeRect, m_hudBrushTextMuted);

    // Scrubber rail
    float scrubX = curLeftX + 4.0f;
    float scrubRight = curRightX - 8.0f;
    float scrubW = scrubRight - scrubX;
    float scrubY = hudH / 2.0f;

    if (scrubW >= 40.0f) {
        m_hudScrubber = D2D1::RectF(scrubX, scrubY - 12.0f, scrubX + scrubW, scrubY + 12.0f);

        bool isHoveringScrubber = (m_hudHoveredButtonId == 100 || m_isScrubbing);
        float railH = isHoveringScrubber ? 6.0f : 4.5f;

        // Background track rail
        D2D1_ROUNDED_RECT bgTrack = D2D1::RoundedRect(
            D2D1::RectF(scrubX, scrubY - railH/2, scrubX + scrubW, scrubY + railH/2), railH/2, railH/2
        );
        m_hudRenderTarget->FillRoundedRectangle(bgTrack, m_hudBrushTrack);

        // Active progress line
        float pos = m_media.GetPosition();
        float progW = (std::clamp)(pos, 0.0f, 1.0f) * scrubW;
        if (progW > 0.0f) {
            D2D1_ROUNDED_RECT progTrack = D2D1::RoundedRect(
                D2D1::RectF(scrubX, scrubY - railH/2, scrubX + progW, scrubY + railH/2), railH/2, railH/2
            );
            m_hudRenderTarget->FillRoundedRectangle(progTrack, m_hudBrushAccent);

            // Thumb knob with Apple-style glow
            float thumbR = isHoveringScrubber ? 7.0f : 5.5f;
            D2D1_POINT_2F thumbPt = D2D1::Point2F(scrubX + progW, scrubY);
            if (isHoveringScrubber) {
                m_hudRenderTarget->FillEllipse(D2D1::Ellipse(thumbPt, thumbR + 3.5f, thumbR + 3.5f), m_hudBrushAccentGlow);
            }
            m_hudRenderTarget->FillEllipse(D2D1::Ellipse(thumbPt, thumbR, thumbR), m_hudBrushText);
        }

        // Interactive Seek Time Preview Tooltip
        if ((m_hudHoveredButtonId == 100 || m_isScrubbing) && totalLen > 0) {
            float seekFrac = (std::clamp)((m_hudMousePos.x - scrubX) / scrubW, 0.0f, 1.0f);
            libvlc_time_t seekTime = (libvlc_time_t)(seekFrac * (float)totalLen);
            std::wstring seekStr = m_media.FormatTime(seekTime);
            float tipW = 48.0f;
            float tipH = 20.0f;
            float tipX = (std::clamp)(m_hudMousePos.x - tipW / 2.0f, scrubX, scrubRight - tipW);
            float tipY = scrubY - 25.0f;
            D2D1_ROUNDED_RECT tipR = D2D1::RoundedRect(D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH), 5.0f, 5.0f);
            if (m_hudBrushTooltipBg) m_hudRenderTarget->FillRoundedRectangle(tipR, m_hudBrushTooltipBg);
            if (m_hudBrushTooltipBorder) m_hudRenderTarget->DrawRoundedRectangle(tipR, m_hudBrushTooltipBorder, 1.0f);
            D2D1_RECT_F textR = D2D1::RectF(tipX, tipY + 1.0f, tipX + tipW, tipY + tipH);
            IDWriteTextFormat* tipFont = m_d2d.FontBadge ? m_d2d.FontBadge : m_d2d.FontCaption;
            m_hudRenderTarget->DrawText(seekStr.c_str(), (UINT32)seekStr.length(), tipFont, textR, m_hudBrushText);
        }
    }

    HRESULT hudHr = m_hudRenderTarget->EndDraw();
    if (hudHr == D2DERR_RECREATE_TARGET) {
        SafeRelease(m_hudBrushBg);
        SafeRelease(m_hudBrushBorder);
        SafeRelease(m_hudBrushText);
        SafeRelease(m_hudBrushTextMuted);
        SafeRelease(m_hudBrushAccent);
        SafeRelease(m_hudBrushAccentGlow);
        SafeRelease(m_hudBrushHover);
        SafeRelease(m_hudBrushActive);
        SafeRelease(m_hudBrushTrack);
        SafeRelease(m_hudBrushTooltipBg);
        SafeRelease(m_hudBrushTooltipBorder);
        SafeRelease(m_hudRenderTarget);
        PostMessageW(m_hwnd, WM_APP + 301, 0, 0); // recreate outside this paint
    }
}

LRESULT CALLBACK AppWindow::HudWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* app = (AppWindow*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (app) return app->HandleHudMessage(msg, wParam, lParam);
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

LRESULT AppWindow::HandleHudMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(m_hudHwnd, &ps);
            RenderHud();
            EndPaint(m_hudHwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!m_isHudMouseTracking) {
                TRACKMOUSEEVENT tme = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, m_hudHwnd, 0 };
                if (TrackMouseEvent(&tme)) {
                    m_isHudMouseTracking = true;
                }
            }

            POINT currentPos;
            GetCursorPos(&currentPos);
            int dx = std::abs(currentPos.x - m_lastGlobalMousePos.x);
            int dy = std::abs(currentPos.y - m_lastGlobalMousePos.y);
            if (dx >= 2 || dy >= 2) {
                m_lastGlobalMousePos = currentPos;
                WakeAllUiAndCursor("HUD_MOUSEMOVE");
            }

            POINT physPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            D2D1_POINT_2F pt = ClientToDip(physPt);
            m_lastHudDipX = pt.x;
            m_lastHudDipY = pt.y;
            m_hudMousePos = pt;
            int oldHover = m_hudHoveredButtonId;
            m_hudHoveredButtonId = 0;

            auto hit = [&](const D2D1_RECT_F& r) {
                return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
            };

            if (hit(m_hudBtnPlayPause)) m_hudHoveredButtonId = BTN_PLAY_PAUSE;
            else if (hit(m_hudBtnSkipBack)) m_hudHoveredButtonId = BTN_SKIP_BACK;
            else if (hit(m_hudBtnSkipForward)) m_hudHoveredButtonId = BTN_SKIP_FORWARD;
            else if (hit(m_hudBtnLoop)) m_hudHoveredButtonId = BTN_HUD_LOOP;
            else if (hit(m_hudBtnLog)) m_hudHoveredButtonId = BTN_LOG_LUT;
            else if (hit(m_hudBtnMute)) m_hudHoveredButtonId = BTN_MUTE;
            else if (hit(m_hudBtnFullscreen)) m_hudHoveredButtonId = BTN_FULLSCREEN;
            else if (hit(m_hudBtnMore)) m_hudHoveredButtonId = BTN_HUD_MORE;
            else if (hit(m_hudScrubber)) m_hudHoveredButtonId = 100;
            else if (hit(m_hudVolSlider)) m_hudHoveredButtonId = 101;

            if (m_isScrubbing) {
                float frac = (float)(pt.x - m_hudScrubber.left) / (m_hudScrubber.right - m_hudScrubber.left);
                m_media.Seek(std::clamp(frac, 0.0f, 1.0f));
            }
            if (m_isVolDragging) {
                float frac = (float)(pt.x - m_hudVolSlider.left) / (m_hudVolSlider.right - m_hudVolSlider.left);
                m_media.SetVolume((int)(std::clamp(frac, 0.0f, 1.0f) * 100.0f));
            }

            if (oldHover != m_hudHoveredButtonId || m_isScrubbing || m_isVolDragging) {
                if (oldHover != m_hudHoveredButtonId) {
                    m_hoverTimeMs = 0;
                    m_tooltipAlpha = 0.0f;
                    if (m_hudHoveredButtonId != 0) EnsureAnimTimer();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
                InvalidateRect(m_hudHwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            m_isHudMouseTracking = false;
            m_hudHoveredButtonId = 0;
            m_tooltipAlpha = 0.0f;
            InvalidateRect(m_hwnd, NULL, FALSE);
            InvalidateRect(m_hudHwnd, NULL, FALSE);
            return 0;
        }

        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                if (m_hudHoveredButtonId != 0 || m_isScrubbing || m_isVolDragging) {
                    SetCursor(LoadCursor(NULL, IDC_HAND));
                    return TRUE;
                } else {
                    SetCursor(LoadCursor(NULL, IDC_ARROW));
                    return TRUE;
                }
            }
            return DefWindowProc(m_hudHwnd, msg, wParam, lParam);
        }

        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN: {

            ++m_leftDownCount;
            if (m_keyboardFocusId != 0) m_keyboardFocusId = 0;
            SetCapture(m_hudHwnd);
            WakeAllUiAndCursor();

            POINT physPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            D2D1_POINT_2F pt = ClientToDip(physPt);
            m_lastHudDipX = pt.x;
            m_lastHudDipY = pt.y;
            auto hit = [&](const D2D1_RECT_F& r) {
                return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
            };

            if (hit(m_hudBtnPlayPause)) {
                m_hudPressedButtonId = BTN_PLAY_PAUSE;
                m_media.TogglePlayPause();
                EnsureAnimTimer();
                InvalidateRect(m_hwnd, NULL, FALSE);
            } else if (hit(m_hudBtnSkipBack)) {
                m_hudPressedButtonId = BTN_SKIP_BACK;
                NavigateFolder(-1);
            } else if (hit(m_hudBtnSkipForward)) {
                m_hudPressedButtonId = BTN_SKIP_FORWARD;
                NavigateFolder(1);
            } else if (hit(m_hudBtnLoop)) {
                m_hudPressedButtonId = BTN_HUD_LOOP;
                m_isLooping = !m_isLooping;
                SaveLoopPref();
                InvalidateRect(m_hwnd, NULL, FALSE);
            } else if (hit(m_hudBtnLog)) {
                m_hudPressedButtonId = BTN_LOG_LUT;
                m_media.CycleLogTransform();
                ShowToast(m_media.GetLogTransformStatusText());
                InvalidateRect(m_hudHwnd, NULL, FALSE);
            } else if (hit(m_hudBtnMute)) {
                m_hudPressedButtonId = BTN_MUTE;
                m_media.ToggleMute();
                InvalidateRect(m_hwnd, NULL, FALSE);
            } else if (hit(m_hudBtnFullscreen)) {
                m_hudPressedButtonId = BTN_FULLSCREEN;
                ToggleFullscreen();
            } else if (hit(m_hudBtnMore)) {
                m_hudPressedButtonId = BTN_HUD_MORE;
                // Open after this handler returns; running the modal menu loop inside a
                // mouse-down callback would swallow the rest of the click.
                PostMessageW(m_hwnd, WM_APP + 103, 0, 0);
            } else if (hit(m_hudScrubber)) {
                m_isScrubbing = true;
                float frac = (float)(pt.x - m_hudScrubber.left) / (m_hudScrubber.right - m_hudScrubber.left);
                m_media.Seek(std::clamp(frac, 0.0f, 1.0f));
            } else if (hit(m_hudVolSlider)) {
                m_isVolDragging = true;
                float frac = (float)(pt.x - m_hudVolSlider.left) / (m_hudVolSlider.right - m_hudVolSlider.left);
                m_media.SetVolume((int)(std::clamp(frac, 0.0f, 1.0f) * 100.0f));
            }

            InvalidateRect(m_hudHwnd, NULL, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            if (m_docType == DocumentType::Model && m_modelDragging) {
                m_modelDragging = false;
                m_modelPanning = false;
                if (GetCapture() == m_hwnd) ReleaseCapture();
                InvalidateModelFrame();   // crisp frame once the hand stops
                return 0;
            }
            ReleaseCapture();
            m_isScrubbing = false;
            m_isVolDragging = false;
            m_hudPressedButtonId = 0;
            InvalidateRect(m_hudHwnd, NULL, FALSE);
            return 0;
        }

        case WM_CAPTURECHANGED: {
            m_isScrubbing = false;
            m_isVolDragging = false;
            m_hudPressedButtonId = 0;
            InvalidateRect(m_hudHwnd, NULL, FALSE);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            if (m_docType == DocumentType::Model) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                m_model.Zoom(m_modelCam, (float)delta / (float)WHEEL_DELTA);
                InvalidateModelFrame();
                return 0;
            }
            WakeAllUiAndCursor();
            if (m_showUpdateSheet && m_updateNotesMaxScroll > 1.0f) {
                POINT wheelPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                ScreenToClient(m_hwnd, &wheelPt);
                D2D1_POINT_2F wheelDip = ClientToDip(wheelPt);
                if (wheelDip.x >= m_updateSheetNotes.left && wheelDip.x <= m_updateSheetNotes.right &&
                    wheelDip.y >= m_updateSheetNotes.top && wheelDip.y <= m_updateSheetNotes.bottom) {
                    short delta = GET_WHEEL_DELTA_WPARAM(wParam);
                    m_updateNotesScroll = (std::clamp)(m_updateNotesScroll - (delta > 0 ? 60.0f : -60.0f),
                                                       0.0f, m_updateNotesMaxScroll);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            m_media.SetVolume(m_media.GetVolume() + (delta > 0 ? 5 : -5));
            InvalidateRect(m_hudHwnd, NULL, FALSE);
            return 0;
        }
    }
    return DefWindowProc(m_hudHwnd, msg, wParam, lParam);
}

bool AppWindow::CreateUpdatePopupWindow() {
    if (m_updateHwnd) return true;

    WNDCLASSEXW wc{};

    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = UpdatePopupWndProc;
    wc.hInstance = m_hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"WinPreviewUpdatePopup";
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);

    int notifW = (int)(248.0f * m_dpiScale + 0.5f);
    int notifH = (int)(34.0f * m_dpiScale + 0.5f);
    int cornerR = (int)(17.0f * m_dpiScale + 0.5f);

    m_updateHwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"WinPreviewUpdatePopup",
        L"",
        WS_POPUP,
        -9999, -9999, notifW, notifH,
        m_hwnd,
        NULL,
        m_hInstance,
        this
    );

    if (!m_updateHwnd) return false;
    SetWindowLongPtr(m_updateHwnd, GWLP_USERDATA, (LONG_PTR)this);
    ShowWindow(m_updateHwnd, SW_HIDE);

    HRGN hRgn = CreateRoundRectRgn(0, 0, notifW + 1, notifH + 1, cornerR, cornerR);
    SetWindowRgn(m_updateHwnd, hRgn, TRUE);
    SetLayeredWindowAttributes(m_updateHwnd, 0, 255, LWA_ALPHA);

    // Create D2D Render Target for Update Popup
    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f * m_dpiScale, 96.0f * m_dpiScale
    );
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        m_updateHwnd, D2D1::SizeU((UINT32)notifW, (UINT32)notifH), D2D1_PRESENT_OPTIONS_RETAIN_CONTENTS
    );

    HRESULT hr = m_d2d.GetD2DFactory()->CreateHwndRenderTarget(rtProps, hwndProps, &m_updateRenderTarget);
    if (FAILED(hr)) return false;

    m_updateRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    m_updateRenderTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);

    m_updateRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.08f, 0.11f, 0.96f), &m_updateBrushBg);
    m_updateRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.42f, 0.85f, 0.55f), &m_updateBrushBorder);
    m_updateRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.96f, 0.98f, 1.0f), &m_updateBrushText);
    m_updateRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.60f, 0.60f, 0.65f, 1.0f), &m_updateBrushTextMuted);
    m_updateRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.14f, 0.42f, 0.92f, 1.0f), &m_updateBrushBtn);
    m_updateRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.55f, 0.98f, 1.0f), &m_updateBrushBtnHover);
    m_updateRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.25f, 0.65f, 1.0f, 1.0f), &m_updateBrushDot);
    m_updateRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.20f, 0.25f, 1.0f), &m_updateBrushTrack);

    return true;
}

void AppWindow::DestroyUpdatePopupWindow() {
    SafeRelease(m_updateBrushBg);
    SafeRelease(m_updateBrushBorder);
    SafeRelease(m_updateBrushText);
    SafeRelease(m_updateBrushTextMuted);
    SafeRelease(m_updateBrushBtn);
    SafeRelease(m_updateBrushBtnHover);
    SafeRelease(m_updateBrushDot);
    SafeRelease(m_updateBrushTrack);
    SafeRelease(m_updateRenderTarget);

    if (m_updateHwnd) {
        DestroyWindow(m_updateHwnd);
        m_updateHwnd = nullptr;
    }
}

void AppWindow::UpdatePopupPosition() {
    if (!m_updateHwnd || !IsWindowVisible(m_hwnd) || IsIconic(m_hwnd)) {
        if (m_updateHwnd && IsWindowVisible(m_updateHwnd)) ShowWindow(m_updateHwnd, SW_HIDE);
        return;
    }

    UpdateState state = m_updater.GetState();
    if (state != UpdateState::UpdateAvailable && state != UpdateState::Downloading && state != UpdateState::Downloaded) {
        if (IsWindowVisible(m_updateHwnd)) ShowWindow(m_updateHwnd, SW_HIDE);
        return;
    }

    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int clientW = rc.right - rc.left;
    int clientH = rc.bottom - rc.top;

    float notifWDip = 260.0f;
    float clientWDip = PxToDip(clientW);
    if (clientWDip < 340.0f) {
        notifWDip = 140.0f; // Mini compact badge
    } else if (clientWDip < 520.0f) {
        notifWDip = 200.0f; // Medium compact pill
    }

    float notifHDip = 36.0f;
    int notifW = (int)(notifWDip * m_dpiScale + 0.5f);
    int notifH = (int)(notifHDip * m_dpiScale + 0.5f);
    int cornerR = (int)(18.0f * m_dpiScale + 0.5f);

    int marginY = (int)(24.0f * m_dpiScale + 0.5f);
    if (m_hudHwnd && IsWindowVisible(m_hudHwnd) && m_docType == DocumentType::Media) {
        RECT hudRc = {};
        GetWindowRect(m_hudHwnd, &hudRc);
        int hudH = hudRc.bottom - hudRc.top;
        marginY = hudH + (int)(32.0f * m_dpiScale + 0.5f);
    }

    int posX = (clientW - notifW) / 2;
    int posY = clientH - notifH - marginY;
    if (posY < 10) posY = 10;

    POINT pt = { posX, posY };
    ClientToScreen(m_hwnd, &pt);

    RECT curRc;
    GetWindowRect(m_updateHwnd, &curRc);
    int curW = curRc.right - curRc.left;
    int curH = curRc.bottom - curRc.top;

    if (curW != notifW || curH != notifH) {
        SetWindowPos(m_updateHwnd, HWND_TOP, pt.x, pt.y, notifW, notifH, SWP_NOACTIVATE);
        HRGN hRgn = CreateRoundRectRgn(0, 0, notifW + 1, notifH + 1, cornerR, cornerR);
        SetWindowRgn(m_updateHwnd, hRgn, TRUE);
        if (m_updateRenderTarget) {
            m_updateRenderTarget->Resize(D2D1::SizeU((UINT32)notifW, (UINT32)notifH));
            m_updateRenderTarget->SetDpi(96.0f * m_dpiScale, 96.0f * m_dpiScale);
        }
    } else {
        SetWindowPos(m_updateHwnd, HWND_TOP, pt.x, pt.y, notifW, notifH, SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

void AppWindow::ShowUpdatePopup() {
    if (m_showUpdateSheet) return;
    if (!m_updateHwnd) {
        CreateUpdatePopupWindow();
    }
    if (!m_updateHwnd) return;

    UpdateState state = m_updater.GetState();
    if (state != UpdateState::UpdateAvailable && state != UpdateState::Downloading && state != UpdateState::Downloaded && state != UpdateState::Failed) {
        HideUpdatePopup();
        return;
    }

    if (IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
        UpdatePopupPosition();
        ShowWindow(m_updateHwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(m_updateHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        InvalidateRect(m_updateHwnd, NULL, FALSE);
    } else {
        // If main preview window is resident in background, notify user via system tray
        const UpdateInfo info = m_updater.GetUpdateInfo();
        if (info.isAvailable) {
            std::wstring trayMsg = L"WinPreview v" + info.remoteVersion + L" is available to install.";
            ShowTrayNotification(L"WinPreview Update Available", trayMsg.c_str());
        }
    }
}

void AppWindow::HideUpdatePopup() {
    if (m_updateHwnd && IsWindowVisible(m_updateHwnd)) {
        ShowWindow(m_updateHwnd, SW_HIDE);
    }
}

void AppWindow::RenderUpdatePopup() {
    if (!m_updateRenderTarget || !m_updateHwnd) return;

    RECT rc;
    GetClientRect(m_updateHwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    float wDip = PxToDip(w);
    float hDip = PxToDip(h);

    m_updateRenderTarget->BeginDraw();
    m_updateRenderTarget->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    UpdateState state = m_updater.GetState();
    const UpdateInfo info = m_updater.GetUpdateInfo();

    float cornerR = hDip / 2.0f;
    D2D1_RECT_F fullRect = D2D1::RectF(0.0f, 0.0f, wDip, hDip);
    D2D1_ROUNDED_RECT rPill = D2D1::RoundedRect(fullRect, cornerR, cornerR);

    // 1. Frosted Acrylic Surface
    if (m_updateBrushBg) {
        m_updateRenderTarget->FillRoundedRectangle(rPill, m_updateBrushBg);
    }

    // 2. Hairline Accent Border
    if (m_updateBrushBorder) {
        D2D1_COLOR_F bColor = (state == UpdateState::Downloaded)
            ? D2D1::ColorF(0.12f, 0.75f, 0.42f, 0.65f)
            : D2D1::ColorF(0.24f, 0.45f, 0.90f, 0.65f);
        m_updateBrushBorder->SetColor(bColor);
        m_updateRenderTarget->DrawRoundedRectangle(rPill, m_updateBrushBorder, 1.0f);
    }

    // 3. Status Dot Indicator
    float dotX = (wDip >= 220.0f) ? 14.0f : ((wDip >= 160.0f) ? 12.0f : 10.0f);
    D2D1_POINT_2F dotCenter = D2D1::Point2F(dotX, hDip / 2.0f);
    if (m_updateBrushDot) {
        D2D1_COLOR_F dotColor = (state == UpdateState::Downloaded)
            ? D2D1::ColorF(0.12f, 0.85f, 0.45f, 1.0f)
            : ((state == UpdateState::Downloading) ? D2D1::ColorF(0.95f, 0.65f, 0.15f, 1.0f)
            : ((state == UpdateState::Failed) ? D2D1::ColorF(0.95f, 0.35f, 0.35f, 1.0f) : D2D1::ColorF(0.22f, 0.65f, 1.0f, 1.0f)));
        m_updateBrushDot->SetColor(dotColor);
        m_updateRenderTarget->FillEllipse(D2D1::Ellipse(dotCenter, 3.5f, 3.5f), m_updateBrushDot);
    }

    IDWriteTextFormat* fontText = m_d2d.FontCaption ? m_d2d.FontCaption : m_d2d.FontButton;

    // 4. Responsive Content
    if (state == UpdateState::UpdateAvailable) {
        std::wstring label = (wDip >= 220.0f) ? (L"Update v" + info.remoteVersion) : (L"v" + info.remoteVersion);
        float textLeft = (wDip >= 220.0f) ? 24.0f : ((wDip >= 160.0f) ? 22.0f : 18.0f);
        float textRight = (wDip >= 220.0f) ? (wDip - 88.0f) : ((wDip >= 160.0f) ? (wDip - 74.0f) : (wDip - 46.0f));
        D2D1_RECT_F textRect = D2D1::RectF(textLeft, 0.0f, textRight, hDip);
        if (m_updateBrushText && fontText) {
            m_updateRenderTarget->DrawText(label.c_str(), (UINT32)label.length(), fontText, textRect, m_updateBrushText);
        }

        // Action Pill Button [ Update / ↑ ]
        float btnW = (wDip >= 220.0f) ? 56.0f : ((wDip >= 160.0f) ? 46.0f : 24.0f);
        float btnRight = (wDip >= 220.0f) ? (wDip - 28.0f) : ((wDip >= 160.0f) ? (wDip - 24.0f) : (wDip - 20.0f));
        m_updateBtnRect = D2D1::RectF(btnRight - btnW, 5.0f, btnRight, hDip - 5.0f);
        D2D1_ROUNDED_RECT rBtn = D2D1::RoundedRect(m_updateBtnRect, 12.0f, 12.0f);
        ID2D1SolidColorBrush* bBrush = m_updateBtnHover ? m_updateBrushBtnHover : m_updateBrushBtn;
        if (bBrush) {
            m_updateRenderTarget->FillRoundedRectangle(rBtn, bBrush);
        }

        std::wstring btnLabel = (wDip >= 160.0f) ? L"Update" : L"↑";
        if (m_updateBrushText && m_d2d.FontButton) {
            m_updateRenderTarget->DrawText(btnLabel.c_str(), (UINT32)btnLabel.length(), m_d2d.FontButton, m_updateBtnRect, m_updateBrushText);
        }

        // Dismiss Button (Vector Icon)
        float closeLeft = (wDip >= 220.0f) ? (wDip - 24.0f) : ((wDip >= 160.0f) ? (wDip - 22.0f) : (wDip - 18.0f));
        float closeRight = (wDip >= 220.0f) ? (wDip - 6.0f) : ((wDip >= 160.0f) ? (wDip - 4.0f) : (wDip - 4.0f));
        m_updateCloseBtnRect = D2D1::RectF(closeLeft, 5.0f, closeRight, hDip - 5.0f);
        float closeCx = m_updateCloseBtnRect.left + (m_updateCloseBtnRect.right - m_updateCloseBtnRect.left) / 2.0f;
        float closeCy = m_updateCloseBtnRect.top + (m_updateCloseBtnRect.bottom - m_updateCloseBtnRect.top) / 2.0f;
        ID2D1SolidColorBrush* cBrush = m_updateCloseHover ? m_updateBrushText : m_updateBrushTextMuted;
        if (cBrush) {
            m_d2d.DrawIconClose(closeCx, closeCy, 12.0f, cBrush, m_updateRenderTarget);
        }
    } else if (state == UpdateState::Downloading) {
        int pct = m_updater.GetDownloadProgress();
        std::wstring dlText = (wDip >= 200.0f) ? (L"Downloading... " + std::to_wstring(pct) + L"%") : (std::to_wstring(pct) + L"%");
        float textLeft = (wDip >= 200.0f) ? 24.0f : 20.0f;
        D2D1_RECT_F textRect = D2D1::RectF(textLeft, 0.0f, wDip - 12.0f, hDip - 5.0f);
        if (m_updateBrushText && fontText) {
            m_updateRenderTarget->DrawText(dlText.c_str(), (UINT32)dlText.length(), fontText, textRect, m_updateBrushText);
        }

        // Inset Progress Bar Track along bottom of pill
        D2D1_RECT_F trackRect = D2D1::RectF(14.0f, hDip - 5.5f, wDip - 14.0f, hDip - 3.0f);
        D2D1_ROUNDED_RECT rTrack = D2D1::RoundedRect(trackRect, 1.25f, 1.25f);
        if (m_updateBrushTrack) {
            m_updateRenderTarget->FillRoundedRectangle(rTrack, m_updateBrushTrack);
        }
        float fillW = (trackRect.right - trackRect.left) * (std::max(1, pct) / 100.0f);
        D2D1_RECT_F fillRect = D2D1::RectF(trackRect.left, trackRect.top, trackRect.left + fillW, trackRect.bottom);
        D2D1_ROUNDED_RECT rFill = D2D1::RoundedRect(fillRect, 1.25f, 1.25f);
        if (m_updateBrushBtnHover) {
            m_updateRenderTarget->FillRoundedRectangle(rFill, m_updateBrushBtnHover);
        }
    } else if (state == UpdateState::Downloaded) {
        std::wstring title = (wDip >= 200.0f) ? L"Update Ready" : L"Ready";
        float textLeft = (wDip >= 220.0f) ? 24.0f : ((wDip >= 160.0f) ? 22.0f : 18.0f);
        float textRight = (wDip >= 220.0f) ? (wDip - 88.0f) : ((wDip >= 160.0f) ? (wDip - 80.0f) : (wDip - 46.0f));
        D2D1_RECT_F textRect = D2D1::RectF(textLeft, 0.0f, textRight, hDip);
        if (m_updateBrushText && fontText) {
            m_updateRenderTarget->DrawText(title.c_str(), (UINT32)title.length(), fontText, textRect, m_updateBrushText);
        }

        // Action Pill Button [ Restart / ✓ ]
        float btnW = (wDip >= 220.0f) ? 58.0f : ((wDip >= 160.0f) ? 54.0f : 24.0f);
        float btnRight = (wDip >= 220.0f) ? (wDip - 28.0f) : ((wDip >= 160.0f) ? (wDip - 24.0f) : (wDip - 20.0f));
        m_updateBtnRect = D2D1::RectF(btnRight - btnW, 5.0f, btnRight, hDip - 5.0f);
        D2D1_ROUNDED_RECT rBtn = D2D1::RoundedRect(m_updateBtnRect, 12.0f, 12.0f);
        ID2D1SolidColorBrush* bBrush = nullptr;
        D2D1_COLOR_F rColor = m_updateBtnHover ? D2D1::ColorF(0.12f, 0.78f, 0.44f, 1.0f) : D2D1::ColorF(0.08f, 0.65f, 0.36f, 1.0f);
        m_updateRenderTarget->CreateSolidColorBrush(rColor, &bBrush);
        if (bBrush) {
            m_updateRenderTarget->FillRoundedRectangle(rBtn, bBrush);
            bBrush->Release();
        }

        std::wstring btnLabel = (wDip >= 160.0f) ? L"Restart" : L"✓";
        if (m_updateBrushText && m_d2d.FontButton) {
            m_updateRenderTarget->DrawText(btnLabel.c_str(), (UINT32)btnLabel.length(), m_d2d.FontButton, m_updateBtnRect, m_updateBrushText);
        }

        // Dismiss Button (Vector Icon)
        float closeLeft = (wDip >= 220.0f) ? (wDip - 24.0f) : ((wDip >= 160.0f) ? (wDip - 22.0f) : (wDip - 18.0f));
        float closeRight = (wDip >= 220.0f) ? (wDip - 6.0f) : ((wDip >= 160.0f) ? (wDip - 4.0f) : (wDip - 4.0f));
        m_updateCloseBtnRect = D2D1::RectF(closeLeft, 5.0f, closeRight, hDip - 5.0f);
        float closeCx = m_updateCloseBtnRect.left + (m_updateCloseBtnRect.right - m_updateCloseBtnRect.left) / 2.0f;
        float closeCy = m_updateCloseBtnRect.top + (m_updateCloseBtnRect.bottom - m_updateCloseBtnRect.top) / 2.0f;
        ID2D1SolidColorBrush* cBrush = m_updateCloseHover ? m_updateBrushText : m_updateBrushTextMuted;
        if (cBrush) {
            m_d2d.DrawIconClose(closeCx, closeCy, 12.0f, cBrush, m_updateRenderTarget);
        }
    } else if (state == UpdateState::Failed) {
        std::wstring label = (wDip >= 220.0f) ? L"Download failed" : (wDip >= 160.0f ? L"Failed" : L"!");
        float textLeft = (wDip >= 220.0f) ? 24.0f : ((wDip >= 160.0f) ? 22.0f : 18.0f);
        float textRight = (wDip >= 220.0f) ? (wDip - 88.0f) : ((wDip >= 160.0f) ? (wDip - 74.0f) : (wDip - 46.0f));
        D2D1_RECT_F textRect = D2D1::RectF(textLeft, 0.0f, textRight, hDip);
        if (m_updateBrushText && fontText) {
            m_updateRenderTarget->DrawText(label.c_str(), (UINT32)label.length(), fontText, textRect, m_updateBrushText);
        }

        // Action Pill Button [ Retry / ↺ ]
        float btnW = (wDip >= 220.0f) ? 56.0f : ((wDip >= 160.0f) ? 46.0f : 24.0f);
        float btnRight = (wDip >= 220.0f) ? (wDip - 28.0f) : ((wDip >= 160.0f) ? (wDip - 24.0f) : (wDip - 20.0f));
        m_updateBtnRect = D2D1::RectF(btnRight - btnW, 5.0f, btnRight, hDip - 5.0f);
        D2D1_ROUNDED_RECT rBtn = D2D1::RoundedRect(m_updateBtnRect, 12.0f, 12.0f);
        ID2D1SolidColorBrush* bBrush = m_updateBtnHover ? m_updateBrushBtnHover : m_updateBrushBtn;
        if (bBrush) {
            m_updateRenderTarget->FillRoundedRectangle(rBtn, bBrush);
        }

        std::wstring btnLabel = (wDip >= 160.0f) ? L"Retry" : L"↺";
        if (m_updateBrushText && m_d2d.FontButton) {
            m_updateRenderTarget->DrawText(btnLabel.c_str(), (UINT32)btnLabel.length(), m_d2d.FontButton, m_updateBtnRect, m_updateBrushText);
        }

        // Dismiss Button (Vector Icon)
        float closeLeft = (wDip >= 220.0f) ? (wDip - 24.0f) : ((wDip >= 160.0f) ? (wDip - 22.0f) : (wDip - 18.0f));
        float closeRight = (wDip >= 220.0f) ? (wDip - 6.0f) : ((wDip >= 160.0f) ? (wDip - 4.0f) : (wDip - 4.0f));
        m_updateCloseBtnRect = D2D1::RectF(closeLeft, 5.0f, closeRight, hDip - 5.0f);
        float closeCx = m_updateCloseBtnRect.left + (m_updateCloseBtnRect.right - m_updateCloseBtnRect.left) / 2.0f;
        float closeCy = m_updateCloseBtnRect.top + (m_updateCloseBtnRect.bottom - m_updateCloseBtnRect.top) / 2.0f;
        ID2D1SolidColorBrush* cBrush = m_updateCloseHover ? m_updateBrushText : m_updateBrushTextMuted;
        if (cBrush) {
            m_d2d.DrawIconClose(closeCx, closeCy, 12.0f, cBrush, m_updateRenderTarget);
        }
    }

    HRESULT popupHr = m_updateRenderTarget->EndDraw();
    if (popupHr == D2DERR_RECREATE_TARGET) {
        PostMessageW(m_hwnd, WM_APP + 302, 0, 0); // recreate outside this paint
    }
}

LRESULT CALLBACK AppWindow::UpdatePopupWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* self = (AppWindow*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (!self) {
        if (msg == WM_CREATE) {
            CREATESTRUCTW* cs = (CREATESTRUCTW*)lParam;
            self = (AppWindow*)cs->lpCreateParams;
            SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)self);
        }
        return DefWindowProc(hwnd, msg, wParam, lParam);
    }

    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            self->RenderUpdatePopup();
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);

            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            float xDip = self->PxToDip(pt.x);
            float yDip = self->PxToDip(pt.y);

            bool btnHov = (xDip >= self->m_updateBtnRect.left && xDip <= self->m_updateBtnRect.right &&
                           yDip >= self->m_updateBtnRect.top && yDip <= self->m_updateBtnRect.bottom);
            bool clsHov = (xDip >= self->m_updateCloseBtnRect.left && xDip <= self->m_updateCloseBtnRect.right &&
                           yDip >= self->m_updateCloseBtnRect.top && yDip <= self->m_updateCloseBtnRect.bottom);

            if (btnHov != self->m_updateBtnHover || clsHov != self->m_updateCloseHover) {
                self->m_updateBtnHover = btnHov;
                self->m_updateCloseHover = clsHov;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            if (self->m_updateBtnHover || self->m_updateCloseHover) {
                self->m_updateBtnHover = false;
                self->m_updateCloseHover = false;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_SETCURSOR: {
            if (self->m_updateBtnHover || self->m_updateCloseHover) {
                SetCursor(LoadCursor(NULL, IDC_HAND));
                return TRUE;
            }
            SetCursor(LoadCursor(NULL, IDC_ARROW));
            return TRUE;
        }

        case WM_LBUTTONDOWN: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            float xDip = self->PxToDip(pt.x);
            float yDip = self->PxToDip(pt.y);

            UpdateState state = self->m_updater.GetState();

            if (xDip >= self->m_updateBtnRect.left && xDip <= self->m_updateBtnRect.right &&
                yDip >= self->m_updateBtnRect.top && yDip <= self->m_updateBtnRect.bottom) {

                if (state == UpdateState::UpdateAvailable || state == UpdateState::Failed) {
                    self->SetShowUpdateSheet(true);
                    if (!IsWindowVisible(self->m_hwnd)) {
                        ShowWindow(self->m_hwnd, SW_SHOW);
                        SetForegroundWindow(self->m_hwnd);
                    }
                } else if (state == UpdateState::Downloaded) {
                    self->m_updater.SetRelaunchBackground(!IsWindowVisible(self->m_hwnd));
                    bool launched = self->m_updater.LaunchInstallerAndExit(self->m_hwnd);
                    if (!launched) {
                        self->ShowToast(L"Couldn't start the installer.");
                    }
                }
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (xDip >= self->m_updateCloseBtnRect.left && xDip <= self->m_updateCloseBtnRect.right &&
                yDip >= self->m_updateCloseBtnRect.top && yDip <= self->m_updateCloseBtnRect.bottom) {
                self->DismissUpdateNag();
                self->HideUpdatePopup();
                return 0;
            }
            return 0;
        }

        case WM_UPDATE_DL_PROGRESS:
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;

        case WM_UPDATE_DL_DONE:
            if (!wParam) {
                self->ShowToast(L"The download failed. Check your connection and try again.");
            } else if (!IsWindowVisible(self->m_hwnd)) {
                self->ShowTrayNotification(L"Update ready", L"Restart WinPreview to finish updating.");
            } else {
                self->ShowToast(L"Update ready. Restart when it suits you.");
            }
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}




LRESULT AppWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_UPDATE_UI_RESULT: {
            PendingUpdateResult* res = (PendingUpdateResult*)wParam;
            if (res) {
                if (res->available) {
                    UpdateInfo info = m_updater.GetUpdateInfo();
                    // A persisted dismissal for this exact release suppresses both popup
                    // and toast; a NEWER release (or cleared dismissal) nags once.
                    wchar_t dismissedVer[96] = {};
                    bool alreadyDismissed = RegReadString(REG_VAL_DISMISSED_UPDATE, dismissedVer, 96) &&
                                            info.remoteVersion == dismissedVer;
                    if (alreadyDismissed) {
                        // “No update for me” — drop stale engine state silently.
                        m_updater.Dismiss();
                    } else if (!m_showUpdateSheet) {
                        ShowUpdatePopup();
                        ShowToast(L"Update v" + info.remoteVersion + L" is available in the update banner.");
                    } else {
                        ShowUpdatePopup();   // no-op while the sheet is open
                    }
                    // Discord-style: pull the payload in the background so the user
                    // only has to press "Restart to update" later.
                    if ((m_autoDownloadUpdates || m_installOnClose) && !m_isPortable &&
                        !alreadyDismissed && m_updater.GetState() == UpdateState::UpdateAvailable) {
                        StartUpdateDownload();
                    }
                } else if (!res->failed) {
                    // Server reports up to date: a previous dismissal is obsolete.
                    HKEY hKey = NULL;
                    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_KEY_SETTINGS_APP, 0, KEY_WRITE | KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
                        RegDeleteValueW(hKey, REG_VAL_DISMISSED_UPDATE);
                        RegCloseKey(hKey);
                    }
                }
                if (res->userInitiated && !res->message.empty()) {
                    ShowToast(res->message);
                }
                if (m_testAutoDownload && m_updater.GetState() == UpdateState::UpdateAvailable) {
                    m_testAutoDownload = false;
                    DownloadUpdateForTesting();
                }
                delete res;
            }
            return 0;
        }

        case WM_APP + 300: {
            // Device loss recovery: re-open the current document into fresh resources.
            std::wstring path = m_currentFilePath;
            if (!path.empty()) OpenFile(path);
            return 0;
        }

        case WM_APP + 301: {
            if (m_hudHwnd) {
                DestroyHudWindow();
                if (CreateHudWindow()) {
                    UpdateHudPosition();
                    if (m_docType == DocumentType::Media) {
                        ShowWindow(m_hudHwnd, SW_SHOWNOACTIVATE);
                    }
                }
            }
            return 0;
        }

        case WM_APP + 302: {
            HideUpdatePopup();
            DestroyUpdatePopupWindow();
            if (m_updater.GetState() == UpdateState::UpdateAvailable ||
                m_updater.GetState() == UpdateState::Downloading ||
                m_updater.GetState() == UpdateState::Downloaded) {
                ShowUpdatePopup();
            }
            return 0;
        }

        case WM_UPDATE_DL_PROGRESS: {
            InvalidateRect(m_hwnd, NULL, FALSE);
            return 0;
        }

        case WM_UPDATE_DL_DONE: {
            if (!wParam) {
                ShowToast(L"The download failed. Check your connection and try again.");
            } else if (!IsWindowVisible(m_hwnd)) {
                // Discord-style: the app can be sitting in the tray when the
                // background download finishes.
                ShowTrayNotification(L"Update ready", L"Restart WinPreview to finish updating.");
            } else {
                ShowToast(L"Update ready. Restart when it suits you.");
            }
            EnsureAnimTimer();
            InvalidateRect(m_hwnd, NULL, FALSE);
            return 0;
        }

        case WM_PDF_RASTER_DONE: {
            PdfRasterPayload* payload = (PdfRasterPayload*)wParam;
            if (payload) {
                const bool current =
                    payload->ok && payload->gen == m_pdfRasterGen &&
                    payload->page == m_currentPage && m_docType == DocumentType::Pdf;
                if (current) {
                    ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
                    if (rt) {
                        ID2D1Bitmap* bmp = nullptr;
                        D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
                            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
                            96.0f, 96.0f);
                        HRESULT hr = rt->CreateBitmap(
                            D2D1::SizeU((UINT32)payload->width, (UINT32)payload->height),
                            payload->pixels.data(), payload->stride, props, &bmp);
                        if (SUCCEEDED(hr) && bmp) {
                            SafeRelease(m_pdfPageBitmap);
                            m_pdfPageBitmap = bmp;
                            m_pdfPageWidth = payload->pageWidth;
                            m_pdfPageHeight = payload->pageHeight;
                            m_pdfRasterScale = payload->sampleScale;
                            InvalidateRect(m_hwnd, NULL, FALSE);
                        }
                    }
                }
                delete payload;
            }
            return 0;
        }

        case WM_GETICON: {
            if (wParam == ICON_BIG || wParam == 2 /* ICON_SMALL2 */) {
                return (LRESULT)(m_hIconBig ? m_hIconBig : m_hIconSmall);
            }
            return (LRESULT)(m_hIconSmall ? m_hIconSmall : m_hIconBig);
        }

        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = (MINMAXINFO*)lParam;
            mmi->ptMinTrackSize.x = 340;
            mmi->ptMinTrackSize.y = 240;
            return 0;
        }

        case WM_DPICHANGED: {
            RECT* const prcNewWindow = (RECT*)lParam;
            SetWindowPos(m_hwnd,
                NULL,
                prcNewWindow->left,
                prcNewWindow->top,
                prcNewWindow->right - prcNewWindow->left,
                prcNewWindow->bottom - prcNewWindow->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            UINT dpi = HIWORD(wParam);
            if (dpi > 0) {
                m_dpiScale = (float)dpi / 96.0f;
                m_d2d.UpdateDpi(dpi);
                if (m_hudRenderTarget) {
                    m_hudRenderTarget->SetDpi((float)dpi, (float)dpi);
                }
            }
            UpdateLayout();
            UpdateHudPosition();
            return 0;
        }

        case WM_SETCURSOR: {
            if (!m_cursorVisible && LOWORD(lParam) == HTCLIENT) {
                SetCursor(NULL);
                return TRUE;
            }

            if (m_docType == DocumentType::Media && !m_isAudioOnly) {
                SetCursor(LoadCursor(NULL, IDC_ARROW));
                return TRUE;
            }

            if (LOWORD(lParam) == HTCLIENT) {
                POINT physPt;
                GetCursorPos(&physPt);
                ScreenToClient(m_hwnd, &physPt);
                D2D1_POINT_2F pt = ClientToDip(physPt);

                auto hitDock = [&](const D2D1_RECT_F& r) {
                    return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
                };

                if (m_hoveredButtonId != BTN_NONE || m_hoveredThumbnailIndex >= 0) {
                    SetCursor(LoadCursor(NULL, IDC_HAND));
                    return TRUE;
                }

                if (m_docType == DocumentType::Media && m_isAudioOnly) {
                    if (hitDock(m_audioArtworkRect) || hitDock(m_audioWaveformRect)) {
                        SetCursor(LoadCursor(NULL, IDC_HAND));
                        return TRUE;
                    }
                }

                if (m_isCropActive && m_docType == DocumentType::Image && m_imageWidth > 0 && m_imageHeight > 0) {
                    D2D1_RECT_F canvasRect = GetCanvasRectDip();
                    float targetW = (float)m_imageWidth * m_zoom;
                    float targetH = (float)m_imageHeight * m_zoom;
                    float canvasCenterX = canvasRect.left + (canvasRect.right - canvasRect.left) / 2.0f;
                    float canvasCenterY = canvasRect.top + (canvasRect.bottom - canvasRect.top) / 2.0f;
                    float destLeft = canvasCenterX - (targetW / 2.0f) + m_panX;
                    float destTop = canvasCenterY - (targetH / 2.0f) + m_panY;
                    float cLeft = destLeft + (m_cropRect.left / (float)m_imageWidth) * targetW;
                    float cTop = destTop + (m_cropRect.top / (float)m_imageHeight) * targetH;
                    float cRight = destLeft + (m_cropRect.right / (float)m_imageWidth) * targetW;
                    float cBottom = destTop + (m_cropRect.bottom / (float)m_imageHeight) * targetH;

                    auto nearPt = [&](float x, float y) {
                        return std::abs(pt.x - x) <= 8.0f && std::abs(pt.y - y) <= 8.0f;
                    };

                    if (nearPt(cLeft, cTop) || nearPt(cRight, cBottom)) {
                        SetCursor(LoadCursor(NULL, IDC_SIZENWSE));
                        return TRUE;
                    } else if (nearPt(cRight, cTop) || nearPt(cLeft, cBottom)) {
                        SetCursor(LoadCursor(NULL, IDC_SIZENESW));
                        return TRUE;
                    } else if (pt.x >= cLeft && pt.x <= cRight && pt.y >= cTop && pt.y <= cBottom) {
                        SetCursor(LoadCursor(NULL, IDC_SIZEALL));
                        return TRUE;
                    }
                }

                if (m_docType == DocumentType::Pdf && !hitDock(m_topDockRect) && (!m_showSidebar || pt.x >= m_sidebarWidth)) {
                    if (m_isSelectingText) {
                        SetCursor(LoadCursor(NULL, IDC_IBEAM));
                        return TRUE;
                    }
                    D2D1_RECT_F canvasRect = GetCanvasRectDip();
                    D2D1_POINT_2F pagePt = CanvasToPageCoords(pt.x, pt.y, canvasRect);
                    int charIdx = m_pdf.GetCharIndexAtPos(pagePt.x, pagePt.y, 8.0, 8.0);
                    if (charIdx >= 0) {
                        SetCursor(LoadCursor(NULL, IDC_IBEAM));
                        return TRUE;
                    }
                }

                if (m_isDragging) {
                    SetCursor(LoadCursor(NULL, IDC_SIZEALL));
                    return TRUE;
                }

                if (m_hoveredButtonId != BTN_NONE || m_hoveredThumbnailIndex >= 0) {
                    SetCursor(LoadCursor(NULL, IDC_HAND));
                    return TRUE;
                }

                if (hitDock(m_topDockRect)) {
                    SetCursor(LoadCursor(NULL, IDC_ARROW));
                    return TRUE;
                }

                if (m_showSidebar && pt.x < m_sidebarWidth) {
                    SetCursor(LoadCursor(NULL, IDC_HAND));
                    return TRUE;
                }

                if (m_docType == DocumentType::Text || (m_docType == DocumentType::Spreadsheet && !m_text.IsTableView())) {
                    D2D1_SIZE_F sz = GetClientSizeDip();
                    float statusH = 24.0f * m_dpiScale;
                    float headerH = m_text.GetHeaderTopPadding(m_dpiScale);
                    float gutterW = m_text.GetGutterWidth(m_dpiScale);

                    // Over bottom status bar
                    if (pt.y >= sz.height - statusH) {
                        SetCursor(LoadCursor(NULL, IDC_ARROW));
                        return TRUE;
                    }
                    // Over line numbers gutter
                    if (pt.x < gutterW + 6.0f * m_dpiScale) {
                        SetCursor(LoadCursor(NULL, IDC_ARROW));
                        return TRUE;
                    }
                    // Over top header padding
                    if (pt.y < headerH) {
                        SetCursor(LoadCursor(NULL, IDC_ARROW));
                        return TRUE;
                    }
                    // Over vertical scrollbar
                    if (pt.x >= sz.width - 12.0f * m_dpiScale) {
                        SetCursor(LoadCursor(NULL, IDC_ARROW));
                        return TRUE;
                    }
                    // Over editor text editing canvas: crisp I-Beam cursor!
                    SetCursor(LoadCursor(NULL, IDC_IBEAM));
                    return TRUE;
                }
            }
            return DefWindowProc(m_hwnd, msg, wParam, lParam);
        }

        case WM_MOVE: {
            UpdateHudPosition();
            UpdatePopupPosition();
            return 0;
        }

        case WM_SIZE: {
            if (m_docType == DocumentType::Markdown && m_html.IsActive()) LayoutHtmlView();
            if (wParam == SIZE_MINIMIZED) {
                if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
                HideUpdatePopup();
                m_hudOpacity = 0.0f;
                m_hudTargetOpacity = 0.0f;
                if (m_docType == DocumentType::Media && m_media.IsPlaying()) {
                    m_media.Pause();
                }
                // Stop the 60 Hz render pump; restoring re-arms it via WM_SHOWWINDOW.
                KillTimer(m_hwnd, 1);
                m_animTimerRunning = false;
                return 0;
            }
            if (m_isFitMode) {
                FitToWindow();
            }
            UpdateLayout();
            UpdateHudPosition();
            UpdatePopupPosition();
            InvalidateRect(m_hwnd, NULL, FALSE);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(m_hwnd, &ps);
            Render();
            EndPaint(m_hwnd, &ps);
            return 0;
        }

        case WM_PRINTCLIENT: {
            Render((HDC)wParam);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_ACTIVATE: {
            if (LOWORD(wParam) == WA_INACTIVE) {
                if (GetCapture() == m_hwnd || (m_hudHwnd && GetCapture() == m_hudHwnd)) {
                    ReleaseCapture();
                }
                m_isDragging = false;
                m_isMomentumActive = false;
                m_dragVelX = 0.0f;
                m_dragVelY = 0.0f;
                m_isScrubbing = false;
                m_isWaveformSeeking = false;
                m_isSelectingText = false;
                m_cropDragHandle = 0;
                m_pressedButtonId = BTN_NONE;
                m_hudPressedButtonId = 0;
                m_text.HandleMouseUp();

                SetCursorVisibility(true);
                HWND hNewActive = (HWND)lParam;
                if (hNewActive != m_hudHwnd && m_hudHwnd && IsWindowVisible(m_hudHwnd)) {
                    SetWindowPos(m_hudHwnd, m_hwnd, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
                if (m_closeOnFocusLoss && !m_showSettings && !m_modalDialogOpen &&
                    hNewActive != m_hudHwnd && hNewActive != m_updateHwnd) {
                    HideMainWindow();
                }
            } else {
                ++m_activateCount;
                // A click that sets capture can activate a background window.
                // That activation must not undo the hide the same click made.
                if (GetTickCount64() - m_lastChromeToggleTick > 300) {
                    WakeAllUiAndCursor("WM_ACTIVATE");
                }
                if (m_docType == DocumentType::Media && m_hudHwnd && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
                    UpdateHudPosition();
                    SetWindowPos(m_hudHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
            }
            return 0;
        }

        case WM_APP + 101: /* WM_APP_VIDEO_MOUSEMOVE from VideoWndProc */ {
            POINT curPos;
            GetCursorPos(&curPos);
            int dx = std::abs(curPos.x - m_lastGlobalMousePos.x);
            int dy = std::abs(curPos.y - m_lastGlobalMousePos.y);
            if (dx >= 2 || dy >= 2) {
                m_lastGlobalMousePos = curPos;
                WakeAllUiAndCursor("VIDEO_MOUSEMOVE");
            }
            return 0;
        }

        case WM_APP + 102: /* WM_APP_VIDEO_CONTEXT_MENU from VideoWndProc */ {
            POINT curPos;
            GetCursorPos(&curPos);
            ShowContextMenu(curPos.x, curPos.y);
            return 0;
        }

        case WM_APP + 103: /* WM_APP_HUD_MORE_MENU: themed "More actions" above the HUD */ {
            if (m_showOverflowMenu && !m_menuContext) {
                // The button toggles: a second press closes its own menu.
                CloseThemedMenu();
                return 0;
            }
            if (m_hudHwnd && m_hudBtnMore.right > m_hudBtnMore.left) {
                RECT hudRc = {};
                if (GetWindowRect(m_hudHwnd, &hudRc)) {
                    int btnCenterX = hudRc.left +
                        (int)((m_hudBtnMore.left + m_hudBtnMore.right) * 0.5f * m_dpiScale);
                    int btnTopY = hudRc.top + (int)(m_hudBtnMore.top * m_dpiScale);
                    POINT anchorPt = { btnCenterX, btnTopY };
                    ScreenToClient(m_hwnd, &anchorPt);
                    D2D1_POINT_2F anchorDip = ClientToDip(anchorPt);
                    D2D1_RECT_F anchor = D2D1::RectF(anchorDip.x - 20.0f, anchorDip.y,
                                                    anchorDip.x + 20.0f, anchorDip.y);
                    OpenThemedMenu(GetHudMoreItems(), anchor, true, false);
                }
            }
            return 0;
        }

        case WM_APP + 200: /* GetDockOpacityMilli (e.g. 1000 = 1.0f, 0 = 0.0f) */ {
            return (LRESULT)(m_dockOpacity * 1000.0f);
        }

        case WM_APP + 201: /* GetCursorVisible */ {
            return (LRESULT)(m_cursorVisible ? 1 : 0);
        }

        case WM_APP + 202: /* GetInactivityMs */ {
            return (LRESULT)m_inactivityMs;
        }

        case WM_APP + 203: /* Diagnostic: is the 16ms render pump armed? */ {
            return (LRESULT)(m_animTimerRunning ? 1 : 0);
        }

        case WM_APP + 204: /* Diagnostic: dock opacity (milli) */ {
            return (LRESULT)(m_dockOpacity * 1000.0f);
        }
        case WM_APP + 226: /* Diagnostic: idle-timer wake count */ {            return (LRESULT)m_wakeCount;
        }
        case WM_APP + 227: /* Diagnostic: last wake reason code */ {
            return (LRESULT)m_wakeCode;
        }
        case WM_APP + 228: /* Diagnostic: ms since last wake */ {
            return (LRESULT)(GetTickCount64() - m_lastWakeTick);
        }
        case WM_APP + 229: /* Diagnostic: WM_ACTIVATE(active) count */ {
            return (LRESULT)m_activateCount;
        }
        case WM_APP + 230: { /* Diagnostic: HUD render target size (dip and px, 16-bit lanes) */
            if (!m_hudHwnd) return 0;
            RECT wr; GetWindowRect(m_hudHwnd, &wr);
            int wPx = wr.right - wr.left, hPx = wr.bottom - wr.top;
            D2D1_SIZE_F s = m_hudRenderTarget ? m_hudRenderTarget->GetSize() : D2D1::SizeF(0, 0);
            auto lane = [](int v) -> unsigned long long {
                if (v < 0) v = 0; if (v > 65535) v = 65535;
                return (unsigned long long)(unsigned short)v;
            };
            return (LRESULT)(lane((int)s.width) | (lane((int)s.height) << 16) |
                             (lane(wPx) << 32) | (lane(hPx) << 48));
        }
        case WM_APP + 231: /* Diagnostic: media playback state */ {
            return (LRESULT)((m_media.IsPlaying() ? 1 : 0) | (m_media.IsMuted() ? 2 : 0) | (m_isAudioOnly ? 4 : 0) | (m_isLooping ? 8 : 0));
        }
        case WM_APP + 232: /* Diagnostic: context menu invocations */ {
            return (LRESULT)m_contextMenuCount;
        }
        case WM_APP + 233: /* Diagnostic: HUD pressed button id */ {
            return (LRESULT)m_hudPressedButtonId;
        }
        case WM_APP + 234: /* Diagnostic: last HUD click point in DIP (x10) */ {
            return (LRESULT)(((unsigned long long)(unsigned short)(int)(m_lastHudDipX * 10.0f)) |
                             ((unsigned long long)(unsigned short)(int)(m_lastHudDipY * 10.0f) << 16));
        }
        case WM_APP + 235: /* Diagnostic: HUD opacity (0..255) */ {
            return (LRESULT)(int)(m_hudOpacity + 0.5f);
        }
        case WM_GETOBJECT: {
            // The surface is Direct2D-drawn; expose it as one UIA document.
            LRESULT accessible = m_a11y.HandleGetObject(wParam, lParam);
            if (accessible) return accessible;
            break;
        }
        case WM_APP + 237: /* Diagnostic: document type */ {
            return (LRESULT)(int)m_docType;
        }
        case WM_APP + 238: /* Diagnostic: update engine state */ {
            return (LRESULT)(int)m_updater.GetState();
        }
        case WM_APP + 239: /* Diagnostic: update download progress */ {
            return (LRESULT)m_updater.GetDownloadProgress();
        }
        case WM_APP + 241: /* Diagnostic: update sheet visible */ {
            return (LRESULT)(m_showUpdateSheet ? 1 : 0);
        }
        case WM_APP + 242: /* Diagnostic: install-on-close pending */ {
            return (LRESULT)(m_installOnClose ? 1 : 0);
        }
        case WM_APP + 243: /* Diagnostic: portable copy */ {
            return (LRESULT)(m_isPortable ? 1 : 0);
        }
        case WM_APP + 250: /* Diagnostic: archive state (0 none, 1 listing, 2 password, 3 unreadable) */ {
            if (!m_folder.IsArchive()) return 0;
            if (!m_folder.HasError()) return 1;
            return m_folder.IsPasswordProtected() ? 2 : 3;
        }
        case WM_APP + 251: /* Diagnostic: archive depth (breadcrumb levels past the root) */ {
            return (LRESULT)(m_folder.BreadcrumbCount() > 0 ? (int)m_folder.BreadcrumbCount() - 1 : 0);
        }
        case WM_APP + 252: /* Diagnostic: rows in the current archive folder */ {
            return (LRESULT)(int)m_folder.GetItems().size();
        }
        case WM_APP + 253: /* Diagnostic: selected archive row (-1 = none) */ {
            return (LRESULT)m_folder.GetSelection();
        }
        case WM_APP + 254: /* Diagnostic: dock tier (low byte) + pill width (high) */ {
            int width = (int)(m_topDockRect.right - m_topDockRect.left);
            if (width < 0) width = 0;
            return (LRESULT)((m_dockTier & 0xFF) | (width << 8));
        }
        case WM_APP + 255: /* Diagnostic: painted dock pixels past the pill */ {
            return (LRESULT)(int)(m_dockOverflowPx + 0.5f);
        }
        case WM_APP + 257: /* Diagnostic: office paragraphs (low) + tables (high) */ {
            if (m_docType != DocumentType::OfficeDoc) return 0;
            return (LRESULT)((m_office.ParagraphCount() & 0xFFFF) | ((m_office.TableCount() & 0xFFFF) << 16));
        }
        case WM_APP + 259: /* Diagnostic: active sheet index */ {
            return (LRESULT)(m_docType == DocumentType::OfficeDoc ? m_office.ActiveSheet() : -1);
        }
        case WM_APP + 260: /* Diagnostic: sheet count */ {
            return (LRESULT)(m_docType == DocumentType::OfficeDoc ? m_office.SheetCount() : 0);
        }
        case WM_APP + 275: /* Diagnostic: GIF frame index (-1 when not animated) */ {
            if (m_docType != DocumentType::Image || m_animFrames.size() < 2) return -1;
            return (LRESULT)m_animFrame;
        }
        case WM_APP + 276: /* Diagnostic: GIF frame count */ {
            return (LRESULT)(m_docType == DocumentType::Image ? m_animFrames.size() : 0);
        }
        case WM_APP + 273: /* Diagnostic: image page index (-1 when single page) */ {
            if (m_docType != DocumentType::Image || m_imagePageCount <= 1) return -1;
            return (LRESULT)m_imagePage;
        }
        case WM_APP + 274: /* Diagnostic: image page count */ {
            return (LRESULT)(m_docType == DocumentType::Image ? m_imagePageCount : 0);
        }
        case WM_APP + 277: /* Diagnostic: font face count (1 when not a collection) */ {
            return (LRESULT)(m_docType == DocumentType::Font ? m_font.GetFaceCount() : 0);
        }
        case WM_APP + 278: /* Diagnostic: active font face index */ {
            return (LRESULT)(m_docType == DocumentType::Font ? m_font.GetFaceIndex() : 0);
        }
        case WM_APP + 305: /* Diagnostic: last canvas toggle outcome (0 none,1 show,2 hide,3 grace) */ {
            return (LRESULT)m_lastToggleOutcome;
        }
        case WM_APP + 306: /* Diagnostic: pointer-reveal flag */ {
            return (LRESULT)(m_guiRevealedByMouseMove ? 1 : 0);
        }
        case WM_APP + 307: /* Diagnostic: pointer-reveal age at last toggle */ {
            return (LRESULT)(int)m_lastToggleAgeMs;
        }
        case WM_APP + 298: /* Diagnostic: main-window left-button-down count */ {
            return (LRESULT)m_leftDownCount;
        }
        case WM_APP + 299: /* Diagnostic: video-surface click forwards */ {
            return (LRESULT)m_videoClickCount;
        }
        case WM_APP + 294: /* Diagnostic: chrome visible flag */ {
            return (LRESULT)(m_guiVisible ? 1 : 0);
        }
        case WM_APP + 295: /* Diagnostic: animation timer armed */ {
            return (LRESULT)(m_animTimerRunning ? 1 : 0);
        }
        case WM_APP + 296: /* Diagnostic: ms since chrome was last revealed */ {
            return (LRESULT)(GetTickCount64() - m_guiRevealedAt);
        }
        case WM_APP + 297: /* Diagnostic: dock target opacity (milli) */ {
            return (LRESULT)(int)(m_dockTargetOpacity * 1000.0f);
        }
        case WM_APP + 292: /* Diagnostic: HTML rendered by WebView2 (1) or reader (0) */ {
            return (LRESULT)(m_docType == DocumentType::Markdown && m_html.IsActive() ? 1 : 0);
        }
        case WM_APP + 293: /* Diagnostic: WebView2 runtime version string length */ {
            return (LRESULT)(m_html.IsActive() ? m_html.RuntimeVersion().size() : 0);
        }
        case WM_APP + 290: /* Diagnostic: bundled libjxl runtime version */ {
            return (LRESULT)(unsigned long)WinPreview::JxlDecoder::RuntimeVersion();
        }
        case WM_APP + 289: /* Diagnostic: last WIC decoder probe HRESULT */ {
            return (LRESULT)(unsigned long)WicDecoder::LastDecoderHr();
        }
        case WM_APP + 288: /* Diagnostic: last WM_GETOBJECT LresultFromObject value */ {
            return (LRESULT)m_a11y.LastObjectResult();
        }
        case WM_APP + 286: /* Diagnostic: keyboard-focused dock button id (0 = none) */ {
            return (LRESULT)m_keyboardFocusId;
        }
        case WM_APP + 287: /* Diagnostic: file-info inspector open */ {
            return (LRESULT)(m_showInspector ? 1 : 0);
        }
        case WM_APP + 281: /* Diagnostic: RTF page index */ {
            return (LRESULT)(m_docType == DocumentType::Rtf ? m_rtf.GetPage() : -1);
        }
        case WM_APP + 282: /* Diagnostic: RTF page count */ {
            return (LRESULT)(m_docType == DocumentType::Rtf ? m_rtf.GetPageCount() : 0);
        }
        case WM_APP + 279: /* Diagnostic: MSI file count (-1 when not a package) */ {
            return (LRESULT)(m_docType == DocumentType::Binary && m_system.IsMsi() ? m_system.GetMsiFileCount() : -1);
        }
        case WM_APP + 280: /* Diagnostic: MSI feature count (-1 when not a package) */ {
            return (LRESULT)(m_docType == DocumentType::Binary && m_system.IsMsi() ? m_system.GetMsiFeatureCount() : -1);
        }
        case WM_APP + 271: /* Diagnostic: chapter rail card rect by index (wParam) */ {
            D2D1_RECT_F r = {};
            if (m_docType != DocumentType::OfficeDoc || !m_office.GetChapterRect((int)wParam, r)) return 0;
            auto lane = [](float v) -> unsigned long long {
                int i = (int)(v + 0.5f);
                if (i < 0) i = 0;
                if (i > 65535) i = 65535;
                return (unsigned long long)(unsigned short)i;
            };
            return (LRESULT)(lane(r.left) | (lane(r.top) << 16) | (lane(r.right) << 32) | (lane(r.bottom) << 48));
        }
        case WM_APP + 272: /* Diagnostic: book reading size (0 small, 1 normal, 2 large) */ {
            return (LRESULT)(m_docType == DocumentType::OfficeDoc && m_office.GetKind() == OfficeKind::Book
                                 ? m_office.GetBookFontSize() : -1);
        }
        case WM_APP + 269: /* Diagnostic: comic page index (-1 when not a comic) */ {
            return (LRESULT)(m_docType == DocumentType::Comic ? m_comic.CurrentPage() : -1);
        }
        case WM_APP + 270: /* Diagnostic: comic page count */ {
            return (LRESULT)(m_docType == DocumentType::Comic ? m_comic.PageCount() : 0);
        }
        case WM_APP + 267: /* Diagnostic: chapter count */ {
            return (LRESULT)(m_docType == DocumentType::OfficeDoc ? m_office.ChapterCount() : 0);
        }
        case WM_APP + 268: /* Diagnostic: active chapter */ {
            return (LRESULT)(m_docType == DocumentType::OfficeDoc ? m_office.ActiveChapter() : -1);
        }
        case WM_APP + 264: /* Diagnostic: active slide index */ {
            return (LRESULT)(m_docType == DocumentType::OfficeDoc && m_office.GetKind() == OfficeKind::Slide
                                 ? m_office.ActiveSlide() : -1);
        }
        case WM_APP + 265: /* Diagnostic: slide count */ {
            return (LRESULT)(m_docType == DocumentType::OfficeDoc ? m_office.SlideCount() : 0);
        }
        case WM_APP + 266: /* Diagnostic: slide card rect by index (wParam) */ {
            D2D1_RECT_F r = {};
            if (m_docType != DocumentType::OfficeDoc || !m_office.GetSlideRect((int)wParam, r)) return 0;
            auto lane = [](float v) -> unsigned long long {
                int i = (int)(v + 0.5f);
                if (i < 0) i = 0;
                if (i > 65535) i = 65535;
                return (unsigned long long)(unsigned short)i;
            };
            return (LRESULT)(lane(r.left) | (lane(r.top) << 16) | (lane(r.right) << 32) | (lane(r.bottom) << 48));
        }
        case WM_APP + 263: /* Diagnostic: sheet tab rect by index (wParam) */ {
            D2D1_RECT_F r = {};
            if (m_docType != DocumentType::OfficeDoc || !m_office.GetSheetTabRect((int)wParam, r)) return 0;
            auto lane = [](float v) -> unsigned long long {
                int i = (int)(v + 0.5f);
                if (i < 0) i = 0;
                if (i > 65535) i = 65535;
                return (unsigned long long)(unsigned short)i;
            };
            return (LRESULT)(lane(r.left) | (lane(r.top) << 16) | (lane(r.right) << 32) | (lane(r.bottom) << 48));
        }
        case WM_APP + 262: /* Diagnostic: office kind (1 word, 2 sheet, 3 slide) */ {
            return (LRESULT)(m_docType == DocumentType::OfficeDoc ? (int)m_office.GetKind() : 0);
        }
        case WM_APP + 258: /* Diagnostic: office heading count */ {
            if (m_docType != DocumentType::OfficeDoc) return 0;
            return (LRESULT)m_office.HeadingCount();
        }
        case WM_APP + 256: /* Diagnostic: unsupported reason (0 none, 1 not yet, 2 codec) */ {
            if (m_docType != DocumentType::Unsupported) return 0;
            return (LRESULT)(int)m_unsupportedKind;
        }
        case WM_APP + 236: /* Diagnostic: HUD layer visible */ {
            if (!m_hudHwnd || !IsWindowVisible(m_hudHwnd)) return 0;
            BYTE alpha = 0;
            DWORD flags = 0, key = 0;
            if (GetLayeredWindowAttributes(m_hudHwnd, &key, &alpha, &flags) && alpha > 0) return 1;
            return (m_hudOpacity > 1.0f) ? 1 : 0;
        }

        case WM_APP + 205: /* Diagnostic: editor dirty flag */ {
            return (LRESULT)(m_text.IsModified() ? 1 : 0);
        }

        case WM_APP + 206: /* Diagnostic: explorer keyboard hook active */ {
            return (LRESULT)(ExplorerHook::IsHookInstalled() ? 1 : 0);
        }

        case WM_APP + 207: /* Diagnostic: fullscreen state */ {
            return (LRESULT)(m_isFullscreen ? 1 : 0);
        }

        case WM_APP + 208: /* Diagnostic: settings open */ {
            return (LRESULT)(m_showSettings ? 1 : 0);
        }
        case WM_APP + 209: /* Diagnostic: inspector open */ {
            return (LRESULT)(m_showInspector ? 1 : 0);
        }
        case WM_APP + 210: /* Diagnostic: search open */ {
            return (LRESULT)(m_showSearch ? 1 : 0);
        }
        case WM_APP + 317: /* Diagnostic: 3D view state */ {
            return (LRESULT)((m_modelWireframe ? 1 : 0) |
                             (m_modelGrid ? 2 : 0) |
                             (m_modelSmooth ? 4 : 0) |
                             (m_modelStudio ? 8 : 0) |
                             (m_modelAutoRotate ? 16 : 0) |
                             ((LRESULT)(int)(m_modelCam.yaw * 100.0f) << 8));
        }

        case WM_APP + 316: /* Diagnostic: text widest line, DIP x10 */ {
            return (LRESULT)(m_text.MaxLineWidth() * 10.0f);
        }

        case WM_APP + 315: /* Diagnostic: PDF raster (scale x100 | bitmap width) */ {
            UINT w = 0;
            if (m_pdfPageBitmap) w = (UINT)m_pdfPageBitmap->GetPixelSize().width;
            if (w > 0xFFFF) w = 0xFFFF;
            return (LRESULT)((int)(m_pdfRasterScale * 100.0f) & 0xFFFF) |
                   ((LRESULT)w << 16);
        }

        case WM_APP + 308: /* Diagnostic: hovered toolbar button id */ {
            return (LRESULT)m_hoveredButtonId;
        }

        case WM_APP + 309: /* Diagnostic: tooltip overlay state (alpha milli | hwnd flag) */ {
            return (LRESULT)((int)(m_tooltipAlpha * 1000.0f) | (m_tipHwnd ? 0x10000 : 0) |
                             (m_tipVisible ? 0x20000 : 0));
        }

        case WM_APP + 211: /* Diagnostic: overflow menu open */ {
            return (LRESULT)(m_showOverflowMenu ? 1 : 0);
        }
        case WM_APP + 212: /* Diagnostic: sidebar visible */ {
            return (LRESULT)(m_showSidebar ? 1 : 0);
        }
        case WM_APP + 213: /* Diagnostic: current page */ {
            return (LRESULT)m_currentPage;
        }
        case WM_APP + 214: /* Diagnostic: word wrap */ {
            return (LRESULT)(m_text.IsWordWrap() ? 1 : 0);
        }
        case WM_APP + 215: /* Diagnostic: zoom (x1000) */ {
            return (LRESULT)(m_zoom * 1000.0f);
        }
        case WM_APP + 216: /* Diagnostic: fit mode */ {
            return (LRESULT)(m_isFitMode ? 1 : 0);
        }
        case WM_APP + 217: /* Diagnostic: rotation degrees */ {
            return (LRESULT)m_rotation;
        }
        case WM_APP + 218: /* Diagnostic: table view */ {
            return (LRESULT)(m_text.IsTableView() ? 1 : 0);
        }
        case WM_APP + 219: /* Diagnostic: DPI scale (x1000) */ {
            return (LRESULT)(m_dpiScale * 1000.0f);
        }
        case WM_APP + 221: { /* Diagnostic: D2D size/pixel size */
            ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
            if (!rt) return 0;
            D2D1_SIZE_F s = rt->GetSize();
            D2D1_SIZE_U p = rt->GetPixelSize();
            return (LRESULT)(((unsigned long long)(unsigned short)(int)s.width) |
                             ((unsigned long long)(unsigned short)(int)s.height << 16) |
                             ((unsigned long long)(unsigned short)p.width << 32) |
                             ((unsigned long long)(unsigned short)p.height << 48));
        }
        case WM_APP + 222: { /* Diagnostic: render target DPI */ 
            ID2D1HwndRenderTarget* rt = m_d2d.GetRenderTarget();
            if (!rt) return 0;
            FLOAT dx = 0, dy = 0;
            rt->GetDpi(&dx, &dy);
            return (LRESULT)((int)(dx * 10.0f));
        }
        case WM_APP + 223: { /* Diagnostic: last click in DIP (x100) */
            return (LRESULT)(((unsigned long long)(unsigned short)(int)(m_lastDownDipX * 100.0f)) |
                             ((unsigned long long)(unsigned short)(int)(m_lastDownDipY * 100.0f) << 16));
        }
        case WM_APP + 225: { /* Diagnostic: top dock rect (16-bit lanes) */
            D2D1_RECT_F r = m_topDockRect;
            auto lane = [](float v) -> unsigned long long {
                int i = (int)(v + 0.5f); if (i < 0) i = 0; if (i > 65535) i = 65535;
                return (unsigned long long)(unsigned short)i;
            };
            return (LRESULT)(lane(r.left) | (lane(r.top) << 16) | (lane(r.right) << 32) | (lane(r.bottom) << 48));
        }
        case WM_APP + 220: { /* Diagnostic: packed button rect (l,t,r,b in 16-bit lanes) */
            D2D1_RECT_F r = GetButtonRect((int)wParam);
            if (r.right <= r.left || r.bottom <= r.top) return 0;
            auto lane = [](float v) -> unsigned long long {
                int i = (int)(v + 0.5f);
                if (i < 0) i = 0;
                if (i > 65535) i = 65535;
                return (unsigned long long)(unsigned short)i;
            };
            return (LRESULT)(lane(r.left) | (lane(r.top) << 16) | (lane(r.right) << 32) | (lane(r.bottom) << 48));
        }

        case WM_TIMER: {
            if (wParam == TIMER_BOOT_HEALTHY) {
                KillTimer(m_hwnd, TIMER_BOOT_HEALTHY);
                if (!m_healthyMarked) {
                    m_healthyMarked = true;
                    HKEY hHealthy = NULL;
                    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\WinPreview\\Settings", 0,
                                      KEY_WRITE, &hHealthy) == ERROR_SUCCESS) {
                        DWORD zero = 0;
                        RegSetValueExW(hHealthy, L"BootAttempts", 0, REG_DWORD,
                                       (const BYTE*)&zero, sizeof(zero));
                        RegCloseKey(hHealthy);
                    }
                }
                return 0;
            }

            if (wParam == TIMER_PERIODIC_UPDATE) {
                if (ShouldAutoCheckForUpdates()) {
                    CheckForUpdates(false);
                }
                return 0;
            }

            if (wParam == TIMER_PDF_RASTER) {
                KillTimer(m_hwnd, TIMER_PDF_RASTER);
                const int page = m_pdfRasterPendingPage;
                const float scale = m_pdfRasterPendingScale;
                m_pdfRasterPendingPage = -1;
                if (page >= 0 && m_docType == DocumentType::Pdf) {
                    RenderPdfPageAsync(page, scale);
                }
                return 0;
            }

            if (wParam == TIMER_SEARCH_DEBOUNCE) {
                KillTimer(m_hwnd, TIMER_SEARCH_DEBOUNCE);
                if (m_showSearch) ExecuteSearch();
                return 0;
            }

            if (wParam == TIMER_EXPLORER_NAV) {
                KillTimer(m_hwnd, TIMER_EXPLORER_NAV);
                std::wstring selectedPath;
                if (ExplorerHook::GetSelectedExplorerPath(selectedPath) && !selectedPath.empty()) {
                    if (selectedPath != m_currentFilePath) {
                        OpenFile(selectedPath);
                        ShowWindow(m_hwnd, SW_SHOW);
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                }
                return 0;
            }

            if (!IsWindowVisible(m_hwnd) || IsIconic(m_hwnd)) {
                if (m_hudHwnd && IsWindowVisible(m_hudHwnd)) {
                    ShowWindow(m_hudHwnd, SW_HIDE);
                }
                return 0;
            }

            // Micro-tooltip hover delay and smooth fade (zero idle CPU once complete)
            bool isDockBtn = (m_hoveredButtonId >= BTN_SIDEBAR && m_hoveredButtonId <= BTN_TOOLBAR_FS) ||
                             m_hoveredButtonId == BTN_SEARCH || m_hoveredButtonId == BTN_CROP ||
                             m_hoveredButtonId == BTN_INFO || m_hoveredButtonId == BTN_OPEN_WITH ||
                             m_hoveredButtonId == BTN_SETTINGS || m_hoveredButtonId == BTN_OVERFLOW_MENU;
            const bool hudTipTarget = (m_docType == DocumentType::Media &&
                                       m_hudHoveredButtonId != 0 && m_hudHwnd &&
                                       IsWindowVisible(m_hudHwnd));
            bool canShowTooltip = (m_hoveredButtonId != BTN_NONE || hudTipTarget) &&
                                  (!isDockBtn || m_dockOpacity > 0.5f);

            if (canShowTooltip) {
                m_hoverTimeMs += 16;
                // Fast swap: if a tooltip was already active on an adjacent button, show immediately without waiting 400ms (Emil Kowalski)
                if ((m_tooltipAlpha > 0.4f || m_hoverTimeMs > 400) && m_tooltipAlpha < 1.0f) {
                    m_tooltipAlpha += 0.35f;
                    if (m_tooltipAlpha > 1.0f) m_tooltipAlpha = 1.0f;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            } else {
                if (m_tooltipAlpha > 0.0f) {
                    m_tooltipAlpha -= 0.25f;
                    if (m_tooltipAlpha < 0.0f) m_tooltipAlpha = 0.0f;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
                m_hoverTimeMs = 0;
            }

            if (m_docType == DocumentType::Model && m_modelAutoRotate && m_model.IsLoaded()) {
                // Own tick source: this runs before the shared elapsed-time calc.
                static ULONGLONG s_lastSpin = 0;
                const ULONGLONG spinNow = GetTickCount64();
                float spinDt = (s_lastSpin == 0) ? 0.016f
                                                : (float)(spinNow - s_lastSpin) / 1000.0f;
                s_lastSpin = spinNow;
                spinDt = (std::min)(spinDt, 0.1f);
                m_modelCam.yaw += (m_modelAutoRotateSpeed * 3.14159265f / 180.0f) * spinDt;
                m_modelDirty = true;
                InvalidateRect(m_hwnd, NULL, FALSE);
            }

            // High-precision elapsed time calculation for accurate 3-second timer
            ULONGLONG now = GetTickCount64();
            if (m_lastTimerTick == 0) m_lastTimerTick = now;
            int elapsedMs = (int)(now - m_lastTimerTick);
            m_lastTimerTick = now;
            if (elapsedMs < 1) elapsedMs = 1;
            if (elapsedMs > 200) elapsedMs = 30;

            // 1. Determine whether cursor is currently over our app window
            POINT curPos;
            GetCursorPos(&curPos);
            RECT clientRc;
            GetClientRect(m_hwnd, &clientRc);
            POINT p1 = { clientRc.left, clientRc.top };
            POINT p2 = { clientRc.right, clientRc.bottom };
            ClientToScreen(m_hwnd, &p1);
            ClientToScreen(m_hwnd, &p2);
            RECT screenRc = { p1.x, p1.y, p2.x, p2.y };
            bool isCursorOverApp = PtInRect(&screenRc, curPos);
            if (m_hudHwnd) {
                RECT hudRc = {};
                if (GetWindowRect(m_hudHwnd, &hudRc) && PtInRect(&hudRc, curPos)) {
                    isCursorOverApp = true;
                }
            }

            // 2. Global fallback movement detection with deadzone (>= 4 physical pixels)
            int gdx = std::abs(curPos.x - m_lastGlobalMousePos.x);
            int gdy = std::abs(curPos.y - m_lastGlobalMousePos.y);
            if (isCursorOverApp && (gdx >= 4 || gdy >= 4)) {
                m_lastGlobalMousePos = curPos;
                POINT clPt = curPos;
                ScreenToClient(m_hwnd, &clPt);
                m_lastActiveMousePos = clPt;
                WakeAllUiAndCursor("WM_TIMER_FALLBACK");
            }

            // 3. Check active dragging or mouse button down
            bool isActivelyInteracting = (
                m_isDragging ||
                (m_isCropActive && m_cropDragHandle > 0) ||
                m_isSelectingText ||
                m_isScrubbing ||
                m_isVolDragging ||
                ((GetCapture() == m_hwnd || (m_hudHwnd && GetCapture() == m_hudHwnd)) && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0))
            );

            // 4. Inactivity & Auto-Hide state machine
            const bool isEditor = (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet);
            const bool isVisual = (m_docType == DocumentType::Image || m_docType == DocumentType::Pdf ||
                                   m_docType == DocumentType::Svg || m_docType == DocumentType::Office ||
                                   m_docType == DocumentType::Font || m_docType == DocumentType::Markdown ||
                                   m_docType == DocumentType::Notebook || m_docType == DocumentType::Media);

            if (isActivelyInteracting || m_showOverflowMenu || m_showInspector || m_showSearch || m_showSettings) {
                // Dragging, scrubbing or an open menu/modal keeps the chrome pinned.
                m_inactivityMs = 0;
                m_guiVisible = true;
                m_dockTargetOpacity = 1.0f;
                if (m_docType == DocumentType::Media) m_hudTargetOpacity = 255.0f;
                SetCursorVisibility(true);
            } else if (isEditor || !m_cleanShowcaseMode || m_docType == DocumentType::None) {
                // Editors and "controls always visible" mode never auto-hide.
                m_inactivityMs = 0;
                m_guiVisible = true;
                m_dockTargetOpacity = 1.0f;
                if (m_docType == DocumentType::Media) m_hudTargetOpacity = 255.0f;
                if (!m_cursorVisible) SetCursorVisibility(true);
            } else if (isVisual) {
                // Image/PDF/SVG/Office/Font/Markdown/Notebook/Media: fade chrome after 2.5 s.
                m_inactivityMs += elapsedMs;
                if (m_inactivityMs >= 2500) {
                    if (m_guiVisible) {
                        m_guiVisible = false;
                        m_dockTargetOpacity = 0.0f;
                        if (m_docType == DocumentType::Media) m_hudTargetOpacity = 0.0f;
                    }
                    if (isCursorOverApp && m_cursorVisible) {
                        SetCursorVisibility(false);
                    } else if (!isCursorOverApp && !m_cursorVisible) {
                        SetCursorVisibility(true);
                    }
                }
            } else {
                // Folder / archive / binary / unsupported screens keep their chrome.
                m_inactivityMs = 0;
                m_guiVisible = true;
                m_dockTargetOpacity = 1.0f;
                if (!m_cursorVisible) SetCursorVisibility(true);
            }

            // Smooth fade transition for top dock bar (Images & PDFs)
            bool isDockFading = (std::abs(m_dockOpacity - m_dockTargetOpacity) > 0.005f);
            if (isDockFading) {
                if (m_dockOpacity > m_dockTargetOpacity) {
                    // Smooth decelerating ease-out fade out over ~300ms
                    m_dockOpacity -= (m_dockOpacity - m_dockTargetOpacity) * 0.22f + 0.015f;
                    if (m_dockOpacity <= 0.005f) {
                        m_dockOpacity = 0.0f;
                    }
                } else {
                    // Refined smooth ease-out reveal over ~200ms (NOT instant!)
                    m_dockOpacity += (m_dockTargetOpacity - m_dockOpacity) * 0.32f + 0.025f;
                    if (m_dockOpacity >= 0.995f) {
                        m_dockOpacity = 1.0f;
                    }
                }
                InvalidateRect(m_hwnd, NULL, FALSE);
            }

            bool isHudFading = false;
            // Smooth fade transition for media HUD (Videos & Audio)
            if (m_docType == DocumentType::Media && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
                isHudFading = (std::abs(m_hudOpacity - m_hudTargetOpacity) > 0.5f);
                if (isHudFading) {
                    if (m_hudOpacity > m_hudTargetOpacity) {
                        m_hudOpacity -= (m_hudOpacity - m_hudTargetOpacity) * 0.22f + 1.5f;
                        if (m_hudOpacity <= 1.0f) {
                            m_hudOpacity = 0.0f;
                        }
                    } else {
                        m_hudOpacity += (m_hudTargetOpacity - m_hudOpacity) * 0.32f + 3.0f;
                        if (m_hudOpacity >= 253.0f) {
                            m_hudOpacity = 255.0f;
                        }
                    }

                    BYTE alpha = (BYTE)(std::clamp(m_hudOpacity, 0.0f, 255.0f));
                    if (m_hudHwnd) {
                        SetLayeredWindowAttributes(m_hudHwnd, 0, alpha, LWA_ALPHA);
                        if (alpha > 0) ShowWindow(m_hudHwnd, SW_SHOWNOACTIVATE);
                        else ShowWindow(m_hudHwnd, SW_HIDE);
                    }
                }
            } else {
                if (m_hudHwnd && IsWindowVisible(m_hudHwnd)) {
                    ShowWindow(m_hudHwnd, SW_HIDE);
                }
                m_hudOpacity = 0.0f;
                m_hudTargetOpacity = 0.0f;
            }

            if (m_docType == DocumentType::Media) {
                // Adapt video window size if needed
                if (!m_isAudioOnly && !m_hasAdaptedVideoWindow) {
                    unsigned int vw = 0, vh = 0;
                    if (m_media.GetVideoDimensions(&vw, &vh) && vw > 0 && vh > 0) {
                        m_videoWidth = (int)vw;
                        m_videoHeight = (int)vh;
                        m_hasAdaptedVideoWindow = true;
                        AdaptWindowToMedia(m_videoWidth, m_videoHeight);
                    }
                }

                // Loop playback handling
                if (m_isLooping && !m_isScrubbing && m_media.IsEnded()) {
                    m_media.Restart();
                }

                // Check ended state transition to trigger HUD repaint
                bool isEndedNow = m_media.IsEnded();
                bool endedStateChanged = (isEndedNow != m_wasEnded);
                m_wasEnded = isEndedNow;

                // Repaint HUD only when actively playing, scrubbing, fading, or state changed (0% CPU when static)
                if (m_hudHwnd && (m_media.IsPlaying() || m_isScrubbing || isHudFading || endedStateChanged)) {
                    InvalidateRect(m_hudHwnd, NULL, FALSE);
                }

                // For audio files, rotate vinyl and repaint while playing or transitioning
                if (m_isAudioOnly) {
                    bool isPlayingAudio = m_media.IsPlaying();
                    float targetSlide = isPlayingAudio ? 58.0f : 20.0f;
                    bool isTransitioning = std::abs(targetSlide - m_audioVinylSlide) > 0.05f;
                    if (isPlayingAudio) {
                        m_audioDiscAngle += 2.2f;
                        if (m_audioDiscAngle >= 360.0f) m_audioDiscAngle -= 360.0f;
                        m_audioAnimTime += 0.04f;
                        if (m_audioAnimTime >= 10000.0f) m_audioAnimTime -= 10000.0f;
                    }
                    bool barsSettling = false;
                    if (!isPlayingAudio) {
                        for (int i = 0; i < 64; ++i) {
                            if (m_audioVisualizerBars[i] > 11.0f) {
                                barsSettling = true;
                                break;
                            }
                        }
                    }
                    if (isPlayingAudio || isTransitioning || barsSettling) {
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                }
            }

            // Toast animation entrance & decay
            if (m_toastOpacity > 0.0f) {
                ULONGLONG elapsedToast = now - m_toastStartTime;
                if (elapsedToast < 220) {
                    // Smooth cubic ease entrance frame
                    InvalidateRect(m_hwnd, NULL, FALSE);
                } else if (elapsedToast > 1500) {
                    m_toastOpacity -= 0.06f;
                    if (m_toastOpacity <= 0.0f) m_toastOpacity = 0.0f;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }

            float dt = (float)elapsedMs / 1000.0f;
            if (dt < 0.001f) dt = 0.001f;
            if (dt > 0.1f) dt = 0.033f;

            // 1. Text caret blink update
            if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                if (m_text.UpdateAnimation(dt)) {
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }

            // 1.5 Animated images (GIF): advance on the frame's own delay.
            if (m_docType == DocumentType::Image && m_animFrames.size() > 1) {
                m_animElapsed += dt;
                bool advanced = false;
                size_t guard = 0;
                while (m_animFrames.size() > 1 && guard++ < m_animFrames.size()) {
                    float delay = m_animDelays[m_animFrame];
                    if (m_animElapsed < delay) break;
                    m_animElapsed -= delay;
                    m_animFrame = (m_animFrame + 1) % m_animFrames.size();
                    advanced = true;
                }
                if (advanced) {
                    m_imageBitmap = m_animFrames[m_animFrame];
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
                EnsureAnimTimer();  // keep the pump awake while the GIF plays
            }

            // 2. Viewport direct sync (Images, PDF, Office, SVG)
            if (m_docType == DocumentType::Image || m_docType == DocumentType::Pdf ||
                m_docType == DocumentType::Office || m_docType == DocumentType::Svg) {
                if (m_zoom != m_targetZoom || m_panX != m_targetPanX || m_panY != m_targetPanY) {
                    m_zoom = m_targetZoom;
                    m_panX = m_targetPanX;
                    m_panY = m_targetPanY;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }

            // 3. Sidebar scroll sync
            if (m_showSidebar) {
                if (m_sidebarScrollY != m_targetSidebarScrollY || m_outlineScrollY != m_targetOutlineScrollY) {
                    m_sidebarScrollY = m_targetSidebarScrollY;
                    m_outlineScrollY = m_targetOutlineScrollY;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }

            // 4. Overflow menu scroll sync
            if (m_showOverflowMenu) {
                if (m_overflowScrollY != m_targetOverflowScrollY) {
                    m_overflowScrollY = m_targetOverflowScrollY;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }

            auto updateSmoothAnim = [&](float& current, bool targetState, float speedEnter = 0.35f, float speedExit = 0.42f) -> bool {
                float target = targetState ? 1.0f : 0.0f;
                float diff = target - current;
                if (std::abs(diff) < 0.005f) {
                    if (current != target) {
                        current = target;
                        return true;
                    }
                    return false;
                }
                float speed = targetState ? speedEnter : speedExit;
                current += diff * speed;
                return true;
            };

            bool inspectorTransitioning = updateSmoothAnim(m_inspectorAnim, m_showInspector);
            bool overflowTransitioning = updateSmoothAnim(m_overflowMenuAnim, m_showOverflowMenu);
            bool searchTransitioning = updateSmoothAnim(m_searchAnim, m_showSearch);
            bool settingsTransitioning = updateSmoothAnim(m_settingsAnim, m_showSettings);
            bool updateSheetTransitioning = updateSmoothAnim(m_updateSheetAnim, m_showUpdateSheet);

            if (inspectorTransitioning || overflowTransitioning || searchTransitioning ||
                settingsTransitioning || updateSheetTransitioning) {
                InvalidateRect(m_hwnd, NULL, FALSE);
            }

            bool panelAnimationsActive = (m_updateSheetAnim > 0.005f && m_updateSheetAnim < 0.995f) ||
                                         (m_inspectorAnim > 0.005f && m_inspectorAnim < 0.995f) ||
                                         (m_overflowMenuAnim > 0.005f && m_overflowMenuAnim < 0.995f) ||
                                         (m_searchAnim > 0.005f && m_searchAnim < 0.995f) ||
                                         (m_settingsAnim > 0.005f && m_settingsAnim < 0.995f);

            // ================================================================
            // Idle detection: when nothing is animating, park the 16ms render-pump
            // timer entirely. Zero wakeups while a static document is on screen;
            // any input re-arms it through EnsureAnimTimer() (WakeAllUiAndCursor,
            // ShowToast, key/wheel/button handlers).
            // ================================================================
            bool isAudioAnimating = false;
            if (m_docType == DocumentType::Media && m_isAudioOnly) {
                float targetSlide = m_media.IsPlaying() ? 58.0f : 20.0f;
                bool isSlideTransitioning = std::abs(targetSlide - m_audioVinylSlide) > 0.05f;
                bool barsSettling = false;
                if (!m_media.IsPlaying()) {
                    for (int i = 0; i < 64; ++i) {
                        if (m_audioVisualizerBars[i] > 11.0f) {
                            barsSettling = true;
                            break;
                        }
                    }
                }
                isAudioAnimating = m_media.IsPlaying() || isSlideTransitioning || barsSettling ||
                                   m_isScrubbing || m_isVolDragging || m_isWaveformSeeking;
            }

            bool animationsActive =
                panelAnimationsActive ||
                (m_docType == DocumentType::Image && m_animFrames.size() > 1) ||
                isDockFading || isHudFading ||
                m_toastOpacity > 0.01f ||
                (m_tooltipAlpha > 0.0f && m_tooltipAlpha < 0.995f) ||
                (m_tooltipAlpha < 0.995f &&
                    (m_hoveredButtonId != BTN_NONE ||
                     (m_docType == DocumentType::Media && m_hudHoveredButtonId != 0))) ||
                (isVisual && m_cleanShowcaseMode && m_guiVisible && m_inactivityMs < 2500.0f) ||
                (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) ||
                (m_docType == DocumentType::Media &&
                    (m_media.IsPlaying() || m_isScrubbing || m_isVolDragging || m_isWaveformSeeking || isAudioAnimating)) ||
                (m_zoom != m_targetZoom || m_panX != m_targetPanX || m_panY != m_targetPanY) ||
                (m_showSidebar && (m_sidebarScrollY != m_targetSidebarScrollY ||
                                   m_outlineScrollY != m_targetOutlineScrollY)) ||
                (m_showOverflowMenu && m_overflowScrollY != m_targetOverflowScrollY) ||
                (m_docType == DocumentType::Model && m_modelAutoRotate);
            MaybeSleepAnimTimer(animationsActive);
            return 0;
        }

        case WM_DROPFILES: {
            HDROP hDrop = (HDROP)wParam;
            WCHAR filePath[MAX_PATH];
            if (DragQueryFileW(hDrop, 0, filePath, MAX_PATH)) {
                OpenFile(filePath);
            }
            DragFinish(hDrop);
            return 0;
        }

        case WM_SHOWWINDOW: {
            if (!wParam) {
                // Window is being hidden: ensure HUD is hidden, media paused, timer stopped
                if (m_hudHwnd) ShowWindow(m_hudHwnd, SW_HIDE);
                HideUpdatePopup();
                m_hudOpacity = 0.0f;
                m_hudTargetOpacity = 0.0f;
                if (m_docType == DocumentType::Media) {
                    if (m_media.IsPlaying()) m_media.Pause();
                    m_media.ShowVideoWindow(false);
                }
                m_isScrubbing = false;
                m_isVolDragging = false;
                m_isWaveformSeeking = false;
                KillTimer(m_hwnd, 1);
                m_animTimerRunning = false;
            } else {
                // Window is being shown: ensure device resources exist, start 30ms animation timer, sync HUD
                if (!m_d2d.GetRenderTarget()) {
                    m_d2d.CreateDeviceResources(m_hwnd);
                }
                m_animTimerRunning = false;
                EnsureAnimTimer();
                if (m_docType == DocumentType::Media) {
                    UpdateHudPosition();
                }
                // Respects the 2h persisted throttle; never calls home on every show.
                // The only-show-once popup logic lives in WM_UPDATE_UI_RESULT, so a
                // known-but-dismissed update never re-nags here.
                if (ShouldAutoCheckForUpdates()) {
                    CheckForUpdates(false);
                }
            }
            return 0;
        }

        case WM_COPYDATA: {
            COPYDATASTRUCT* cds = (COPYDATASTRUCT*)lParam;
            if (cds && cds->dwData == 1 && cds->lpData && cds->cbData >= sizeof(wchar_t)) {
                // Never trust the sender's NUL termination: copy a bounded prefix.
                size_t maxChars = cds->cbData / sizeof(wchar_t);
                std::wstring path(static_cast<const wchar_t*>(cds->lpData),
                                  wcsnlen(static_cast<const wchar_t*>(cds->lpData), maxChars));
                if (path.empty()) return FALSE;
                OpenFile(path);
                if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
                else ShowWindow(m_hwnd, SW_SHOW);

                HWND hForeground = GetForegroundWindow();
                DWORD foregroundThreadId = hForeground ? GetWindowThreadProcessId(hForeground, NULL) : 0;
                DWORD currentThreadId = GetCurrentThreadId();

                if (foregroundThreadId != currentThreadId && foregroundThreadId != 0) {
                    AttachThreadInput(foregroundThreadId, currentThreadId, TRUE);
                    SetForegroundWindow(m_hwnd);
                    SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    BringWindowToTop(m_hwnd);
                    SetFocus(m_hwnd);
                    AttachThreadInput(foregroundThreadId, currentThreadId, FALSE);
                } else {
                    SetForegroundWindow(m_hwnd);
                    SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    BringWindowToTop(m_hwnd);
                    SetFocus(m_hwnd);
                }
                InvalidateRect(m_hwnd, NULL, FALSE);
                return TRUE;
            }
            return FALSE;
        }

        case WM_HOTKEY: {
            if (wParam == ExplorerHook::HOTKEY_ID) {
                PostMessageW(m_hwnd, ExplorerHook::WM_WINPREVIEW_EXPLORER_SPACE, 0, 0);
                return 0;
            }
            break;
        }

        case ExplorerHook::WM_WINPREVIEW_CLOSE: {
            HideMainWindow();
            return 0;
        }

        case ExplorerHook::WM_WINPREVIEW_NOTIFY_RUNNING: {
            ShowTrayNotification(L"WinPreview is Running", L"WinPreview is active in the background. Press Spacebar on any file in File Explorer to preview.");
            return 0;
        }

        case WM_WTSSESSION_CHANGE: {
            if (wParam == 7 /* WTS_SESSION_LOCK */) {
                HideMainWindow();
            } else if (wParam == 8 /* WTS_SESSION_UNLOCK */ || wParam == 5 /* WTS_SESSION_LOGON */) {
                ExplorerHook::EnsureHookActive(m_hwnd);
                ExplorerHook::ReapplyRegisteredHotkey(m_hwnd);
            }
            return 0;
        }

        case WM_POWERBROADCAST: {
            if (wParam == 4 /* PBT_APMRESUMEAUTOMATIC */ || wParam == 7 /* PBT_APMRESUMESUSPEND */) {
                ExplorerHook::EnsureHookActive(m_hwnd);
                ExplorerHook::ReapplyRegisteredHotkey(m_hwnd);
            }
            return TRUE;
        }

        case ExplorerHook::WM_WINPREVIEW_EXPLORER_SPACE: {
            DWORD now = GetTickCount();
            if (now - m_lastHookToggleTime < 150 || now - m_lastHideTime < 150) {
                return 0; // Debounce rapid repeated triggers
            }
            m_lastHookToggleTime = now;

            auto forceForeground = [this]() {
                if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
                else ShowWindow(m_hwnd, SW_SHOW);

                HWND hForeground = GetForegroundWindow();
                DWORD foregroundThreadId = hForeground ? GetWindowThreadProcessId(hForeground, NULL) : 0;
                DWORD currentThreadId = GetCurrentThreadId();

                if (foregroundThreadId != currentThreadId && foregroundThreadId != 0) {
                    AttachThreadInput(foregroundThreadId, currentThreadId, TRUE);
                    SetForegroundWindow(m_hwnd);
                    SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    BringWindowToTop(m_hwnd);
                    SetFocus(m_hwnd);
                    AttachThreadInput(foregroundThreadId, currentThreadId, FALSE);
                } else {
                    SetForegroundWindow(m_hwnd);
                    SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    BringWindowToTop(m_hwnd);
                    SetFocus(m_hwnd);
                }
            };

            std::wstring selectedPath;
            bool hasSelection = ExplorerHook::GetSelectedExplorerPath(selectedPath) && !selectedPath.empty();

            if (IsWindowVisible(m_hwnd)) {
                // If preview is visible, tapping hotkey on the same file or empty selection toggles preview off
                if (!hasSelection || _wcsicmp(selectedPath.c_str(), m_currentFilePath.c_str()) == 0) {
                    HideMainWindow();
                    return 0;
                }
                // Otherwise a new/different file was selected in Explorer: switch to previewing that new file!
                OpenFile(selectedPath);
                forceForeground();
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            // Window was hidden: open selected file
            if (hasSelection) {
                OpenFile(selectedPath);
                forceForeground();
                InvalidateRect(m_hwnd, NULL, FALSE);
            } else {
                HotkeyConfig cfg = ExplorerHook::GetHotkeyConfig();
                if (cfg.vkCode == VK_SPACE && !cfg.ctrl && !cfg.alt && !cfg.shift && !cfg.win) {
                    ExplorerHook::PassSynthesizedSpace();
                } else {
                    // Custom hotkey pressed without selection: show clean Welcome screen
                    ShowWindow(m_hwnd, SW_SHOW);
                    forceForeground();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }
            return 0;
        }

        case ExplorerHook::WM_WINPREVIEW_OPEN_FILE: {
            m_lastHookToggleTime = GetTickCount();
            WCHAR* pPath = (WCHAR*)wParam;
            if (pPath) {
                std::wstring pathStr = pPath;
                delete[] pPath;
                OpenFile(pathStr);
                if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
                else ShowWindow(m_hwnd, SW_SHOW);

                HWND hForeground = GetForegroundWindow();
                DWORD foregroundThreadId = hForeground ? GetWindowThreadProcessId(hForeground, NULL) : 0;
                DWORD currentThreadId = GetCurrentThreadId();

                if (foregroundThreadId != currentThreadId && foregroundThreadId != 0) {
                    AttachThreadInput(foregroundThreadId, currentThreadId, TRUE);
                    SetForegroundWindow(m_hwnd);
                    SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    BringWindowToTop(m_hwnd);
                    SetFocus(m_hwnd);
                    AttachThreadInput(foregroundThreadId, currentThreadId, FALSE);
                } else {
                    SetForegroundWindow(m_hwnd);
                    SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                    BringWindowToTop(m_hwnd);
                    SetFocus(m_hwnd);
                }
                InvalidateRect(m_hwnd, NULL, FALSE);
            }
            return 0;
        }

        case ExplorerHook::WM_WINPREVIEW_QUERY_PATH: {
            const wchar_t* queryPath = (const wchar_t*)lParam;
            if (queryPath && !m_currentFilePath.empty()) {
                if (_wcsicmp(m_currentFilePath.c_str(), queryPath) == 0) {
                    return 1; // Same file is currently loaded
                }
            }
            return 0;
        }

        case ExplorerHook::WM_WINPREVIEW_EXPLORER_NAV: {
            if (wParam == 0) {
                // Query: Can Spacebar close WinPreview?
                if (m_showSettings || m_docType == DocumentType::Text) {
                    return 0; // In settings modal or text editor, don't close WinPreview on Space!
                }
                return 1; // Can close on Spacebar
            } else if (wParam == 1) {
                // Explorer selection changed via arrow keys (live navigation)
                // Set a 30ms debounce timer so Explorer has time to shift its selection in its shell view!
                SetTimer(m_hwnd, TIMER_EXPLORER_NAV, 30, NULL);
            }
            return 0;
        }

        case WM_TRAYICON: {
            if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                POINT pt;
                GetCursorPos(&pt);
                HMENU hMenu = CreatePopupMenu();
                AppendMenuW(hMenu, MF_STRING, IDM_TRAY_SETTINGS, L"Settings...\tCtrl+,");
                AppendMenuW(hMenu, MF_STRING, IDM_TRAY_CHECK_UPDATES, L"Check for Updates...");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
                bool autoStart = IsAutoStartEnabled();
                AppendMenuW(hMenu, MF_STRING | (autoStart ? MF_CHECKED : MF_UNCHECKED), IDM_TRAY_AUTOSTART, L"Start with Windows");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
                AppendMenuW(hMenu, MF_STRING, IDM_TRAY_EXIT, L"Exit WinPreview");

                SetForegroundWindow(m_hwnd);
                TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, m_hwnd, NULL);
                DestroyMenu(hMenu);
            } else if (lParam == WM_LBUTTONDBLCLK || lParam == WM_LBUTTONUP) {
                // Left click: reveal the app in its neutral state (empty home or the
                // last preview). Settings stays a deliberate action via the right-click
                // menu or Ctrl+, — never the automatic response to a tray click.
                if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
                else ShowWindow(m_hwnd, SW_SHOW);
                SetForegroundWindow(m_hwnd);
                BringWindowToTop(m_hwnd);
                SetFocus(m_hwnd);
            }
            return 0;
        }

        case WM_COMMAND: {
            WORD cmdId = LOWORD(wParam);
            if (cmdId == 9999) {
                HideMainWindow();
                return 0;
            } else if (cmdId == 1001) {
                WakeAllUiAndCursor();
                m_media.TogglePlayPause();
                EnsureAnimTimer();
            } else if (cmdId == 1002) {
                WakeAllUiAndCursor();
                ToggleFullscreen();
            } else if (cmdId == 1003) {
                ++m_videoClickCount;
                // ID_MEDIA_TOGGLE_GUI: single click on the video canvas toggles chrome.
                HandleCanvasChromeClick();
                return 0;
            } else if (cmdId == IDM_TRAY_OPEN) {
                if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
                else ShowWindow(m_hwnd, SW_SHOW);
                SetForegroundWindow(m_hwnd);
                BringWindowToTop(m_hwnd);
                SetFocus(m_hwnd);
            } else if (cmdId == IDM_TRAY_SETTINGS) {
                if (!IsWindowVisible(m_hwnd)) {
                    ShowWindow(m_hwnd, SW_SHOW);
                }
                if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
                SetForegroundWindow(m_hwnd);
                BringWindowToTop(m_hwnd);
                SetFocus(m_hwnd);
                if (!m_showSettings) {
                    ToggleSettings();
                }
            } else if (cmdId == IDM_TRAY_CHECK_UPDATES) {
                CheckForUpdates(true);
            } else if (cmdId == IDM_TRAY_AUTOSTART) {
                SetAutoStartEnabled(!IsAutoStartEnabled());
            } else if (cmdId == IDM_TRAY_EXIT) {
                if (m_installOnClose && m_updater.GetState() == UpdateState::Downloaded) {
                    m_installOnClose = false;
                    SaveGeneralSettings();
                    m_updater.SetRelaunchBackground(true);
                    if (m_updater.LaunchInstallerAndExit(m_hwnd)) {
                        return 0;   // helper installs and relaunches
                    }
                }
                RemoveTrayIcon();
                ExplorerHook::UninstallHook();
                DestroyWindow(m_hwnd);
            } else if (cmdId == BTN_SAVE_FILE) {
                SaveCurrentTextFile();
            } else if (cmdId == BTN_UNDO) {
                if (m_text.Undo()) { UpdateWindowTitle(); InvalidateRect(m_hwnd, NULL, FALSE); }
            } else if (cmdId == BTN_REDO) {
                if (m_text.Redo()) { UpdateWindowTitle(); InvalidateRect(m_hwnd, NULL, FALSE); }
            } else if (cmdId == BTN_CUT) {
                if (m_text.Cut(m_hwnd)) { UpdateWindowTitle(); ShowToast(L"Cut to clipboard"); InvalidateRect(m_hwnd, NULL, FALSE); }
            } else if (cmdId == BTN_COPY_TEXT) {
                if (m_docType == DocumentType::Comic) {
                    WCHAR reference[512];
                    swprintf_s(reference, L"%ls — page %d / %d", m_comic.GetTitle().c_str(),
                               m_comic.CurrentPage() + 1, m_comic.PageCount());
                    CopyTextToClipboard(m_hwnd, reference);
                    ShowToast(L"Page reference copied");
                } else if (m_docType == DocumentType::Markdown && m_html.IsActive()) {
                    std::wstring pageText;
                    if (m_html.GetPageText(pageText) && !pageText.empty()) {
                        CopyTextToClipboard(m_hwnd, pageText);
                        ShowToast(L"Page text copied");
                    } else {
                        ShowToast(L"Could not read the page text");
                    }
                } else if (m_docType == DocumentType::Rtf) {
                    CopyTextToClipboard(m_hwnd, m_rtf.GetPlainText());
                    ShowToast(L"Document text copied");
                } else if (m_docType == DocumentType::OfficeDoc) {
                    CopyTextToClipboard(m_hwnd, m_office.GetPlainText());
                    ShowToast(m_office.GetKind() == OfficeKind::Sheet ? L"Sheet copied" : L"Document text copied");
                } else if (m_docType == DocumentType::Spreadsheet && m_text.IsTableView()) {
                    CopyTextToClipboard(m_hwnd, m_text.GetAllText());
                    ShowToast(L"Table copied");
                } else {
                    if (m_text.Copy(m_hwnd)) { ShowToast(m_text.HasSelection() ? L"Copied selection" : L"Copied line"); }
                }
                InvalidateRect(m_hwnd, NULL, FALSE);
            } else if (cmdId == BTN_PASTE) {
                if (m_text.Paste(m_hwnd)) { UpdateWindowTitle(); ShowToast(L"Pasted"); InvalidateRect(m_hwnd, NULL, FALSE); }
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            WakeAllUiAndCursor();
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            POINT physPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(m_hwnd, &physPt);
            D2D1_POINT_2F pt = ClientToDip(physPt);

            if (m_showOverflowMenu &&
                pt.x >= m_overflowMenuRect.left && pt.x <= m_overflowMenuRect.right &&
                pt.y >= m_overflowMenuRect.top && pt.y <= m_overflowMenuRect.bottom) {
                float renderH = m_overflowMenuRect.bottom - m_overflowMenuRect.top;
                if (m_overflowTotalH > renderH) {
                    float maxScroll = m_overflowTotalH - renderH;
                    m_targetOverflowScrollY += (delta > 0 ? -45.0f : 45.0f);
                    m_targetOverflowScrollY = (std::clamp)(m_targetOverflowScrollY, 0.0f, maxScroll);
                    m_overflowScrollY = m_targetOverflowScrollY;
                    m_overflowHoveredIndex = GetOverflowItemIndexAt(pt);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            if (m_showSidebar && pt.x < m_sidebarWidth) {
                D2D1_SIZE_F clientSz = GetClientSizeDip();
                float availH = clientSz.height;
                if (m_sidebarTab == 0) {
                    float totalH = 54.0f + m_thumbnails.size() * (136.0f + 12.0f);
                    float minScroll = availH - totalH;
                    if (minScroll > 0.0f) minScroll = 0.0f;
                    m_targetSidebarScrollY += (delta > 0 ? 80.0f : -80.0f);
                    m_targetSidebarScrollY = (std::clamp)(m_targetSidebarScrollY, minScroll, 0.0f);
                    m_sidebarScrollY = m_targetSidebarScrollY;
                } else {
                    float totalH = 54.0f + m_outline.size() * 31.0f;
                    float minScroll = availH - totalH;
                    if (minScroll > 0.0f) minScroll = 0.0f;
                    m_targetOutlineScrollY += (delta > 0 ? 70.0f : -70.0f);
                    m_targetOutlineScrollY = (std::clamp)(m_targetOutlineScrollY, minScroll, 0.0f);
                    m_outlineScrollY = m_targetOutlineScrollY;
                }
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Media) {
                WakeHudAndCursor();
                int vol = m_media.GetVolume() + (delta > 0 ? 5 : -5);
                m_media.SetVolume(vol);
                if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                if (GetKeyState(VK_CONTROL) & 0x8000) {
                    if (delta > 0) m_text.ZoomIn();
                    else m_text.ZoomOut();
                } else if (GetKeyState(VK_SHIFT) & 0x8000) {
                    m_text.Scroll(0.0f, (float)delta * 0.8f);
                } else {
                    m_text.Scroll(-(float)delta * 0.8f, 0.0f);
                }
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Rtf) {
                if (delta > 0) m_rtf.PrevPage();
                else m_rtf.NextPage();
                m_formatBadgeText = m_rtf.GetFormatBadge();
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Font) {
                m_font.Scroll((float)delta * 0.75f);
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Folder) {
                m_folder.Scroll((float)delta * 0.75f);
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Comic) {
                if (delta > 0) m_comic.PreviousPage(); else m_comic.NextPage();
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::OfficeDoc) {
                if (m_office.GetKind() == OfficeKind::Sheet && (GetKeyState(VK_SHIFT) & 0x8000)) {
                    m_office.ScrollHorizontal((float)delta * 0.9f);
                } else {
                    m_office.Scroll((float)delta * 0.8f);
                }
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Markdown || m_docType == DocumentType::Notebook) {
                m_md.Scroll((float)delta * 0.75f);
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Binary || m_docType == DocumentType::Shortcut || m_docType == DocumentType::Certificate) {
                m_system.Scroll((float)delta * 0.75f);
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            D2D1_RECT_F canvasRect = GetCanvasRectDip();
            float canvasCenterX = canvasRect.left + (canvasRect.right - canvasRect.left) / 2.0f;
            float canvasCenterY = canvasRect.top + (canvasRect.bottom - canvasRect.top) / 2.0f;

            // Physical focal-point preserving zoom calculation
            float cursorDocX = (pt.x - canvasCenterX - m_panX) / (m_zoom > 0.001f ? m_zoom : 1.0f);
            float cursorDocY = (pt.y - canvasCenterY - m_panY) / (m_zoom > 0.001f ? m_zoom : 1.0f);

            float factor = (delta > 0) ? 1.15f : (1.0f / 1.15f);
            m_zoom = (std::clamp)(m_zoom * factor, 0.05f, 25.0f);
            m_targetZoom = m_zoom;

            // Anchor pan so the document pixel directly under the mouse stays pinned
            m_panX = pt.x - canvasCenterX - cursorDocX * m_zoom;
            m_panY = pt.y - canvasCenterY - cursorDocY * m_zoom;
            m_targetPanX = m_panX;
            m_targetPanY = m_panY;
            m_isFitMode = false;
            m_isMomentumActive = false;
            m_dragVelX = 0.0f;
            m_dragVelY = 0.0f;
            EnsurePdfSharpness();

            InvalidateRect(m_hwnd, NULL, FALSE);
            return 0;
        }

        case WM_MOUSEHWHEEL: {
            WakeAllUiAndCursor();
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                m_text.Scroll(0.0f, (float)delta * 0.8f);
                InvalidateRect(m_hwnd, NULL, FALSE);
            } else if (m_docType == DocumentType::Image || m_docType == DocumentType::Pdf || m_docType == DocumentType::Office || m_docType == DocumentType::Svg) {
                m_panX -= (float)delta * 0.6f;
                m_targetPanX = m_panX;
                InvalidateRect(m_hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            SetCapture(m_hwnd);
            POINT physPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            D2D1_POINT_2F pt = ClientToDip(physPt);
            m_lastDownDipX = pt.x;
            m_lastDownDipY = pt.y;
            m_lastMousePos = pt;
            m_mouseDownPos = pt;
            m_hasDraggedDistance = false;
            m_guiVisibleOnMouseDown = m_guiVisible;
            m_dockWasVisibleOnMouseDown = (m_dockTargetOpacity > 0.5f);
            m_guiRevealedByMouseOnDown = m_guiRevealedByMouseMove;

            WakeAllUiAndCursor();

            auto hit = [&](const D2D1_RECT_F& r) {
                return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
            };

            // -0.2 Update sheet (what's new, consent, install-on-close)
            if (m_showUpdateSheet) {
                const UpdateState sheetState = m_updater.GetState();
                if (hit(m_updateSheetClose) || !hit(m_updateSheetRect)) {
                    SetShowUpdateSheet(false);
                    return 0;
                }
                if (hit(m_updateSheetPrimary)) {
                    if (m_isPortable) {
                        ShellExecuteW(NULL, L"open", L"https://github.com/Code-Xceed/WinPreview/releases/latest",
                                      NULL, NULL, SW_SHOWNORMAL);
                        SetShowUpdateSheet(false);
                        return 0;
                    }
                    if (sheetState == UpdateState::Downloaded) {
                        m_updater.SetRelaunchBackground(!IsWindowVisible(m_hwnd));
                        if (!m_updater.LaunchInstallerAndExit(m_hwnd)) {
                            ShowToast(L"Couldn't start the installer.");
                        }
                    } else {
                        StartUpdateDownload();
                    }
                    return 0;
                }
                if (hit(m_updateSheetSecondary)) {
                    if (sheetState == UpdateState::Downloading) {
                        m_updater.CancelDownload();
                    } else if (sheetState == UpdateState::Downloaded) {
                        SetInstallOnClose(true);
                        SetShowUpdateSheet(false);
                    } else {
                        SetShowUpdateSheet(false);   // Later
                    }
                    return 0;
                }
                if (hit(m_updateSheetTertiary)) {
                    DismissUpdateNag();              // Skip this version
                    SetShowUpdateSheet(false);
                    return 0;
                }
                return 0;
            }

            // Book view: the chapter rail is clickable.
            if (m_docType == DocumentType::OfficeDoc && m_office.GetKind() == OfficeKind::Book) {
                int chapter = m_office.HitTestChapter(pt.x, pt.y);
                if (chapter >= 0) {
                    if (m_office.GoToChapter(chapter)) SaveBookProgress();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // Presentation view: the slide strip is clickable.
            if (m_docType == DocumentType::OfficeDoc && m_office.GetKind() == OfficeKind::Slide) {
                int slide = m_office.HitTestSlide(pt.x, pt.y);
                if (slide >= 0) {
                    m_office.SetActiveSlide(slide);
                    m_formatBadgeText = m_office.GetFormatBadge();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    UpdateWindow(m_hwnd);
                    return 0;
                }
            }

            // Spreadsheet view: sheet tabs sit above the grid.
            if (m_docType == DocumentType::OfficeDoc && m_office.GetKind() == OfficeKind::Sheet) {
                int tab = m_office.HitTestSheetTab(pt.x, pt.y);
                if (tab >= 0) {
                    m_office.SetActiveSheet(tab);
                    m_formatBadgeText = m_office.GetFormatBadge();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    UpdateWindow(m_hwnd);
                    return 0;
                }
            }

            // Archive view: breadcrumb first (it sits above the rows), then rows.
            if (m_docType == DocumentType::Folder && m_folder.IsArchive()) {
                int crumb = m_folder.HitTestBreadcrumb(pt.x, pt.y);
                if (crumb >= 0 && (size_t)crumb < m_folder.BreadcrumbCount()) {
                    m_folder.NavigateTo(m_folder.BreadcrumbDirectory((size_t)crumb));
                    m_formatBadgeText = m_folder.GetFormatBadge();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
                int row = m_folder.HitTestRow(pt.x, pt.y, GetCanvasRectDip());
                if (row >= 0) {
                    m_folder.SetSelection(row);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // -0.5 In-App Update Banner clicks
            UpdateState updateState = m_updater.GetState();
            if (updateState == UpdateState::UpdateAvailable || updateState == UpdateState::Downloaded) {
                if (hit(m_updateActionBtnRect)) {
                    // Show what's new before anything is downloaded or installed.
                    SetShowUpdateSheet(true);
                    return 0;
                }
                if (hit(m_updateDismissBtnRect)) {
                    DismissUpdateNag();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // -0.8 Overflow Menu clicks & dismiss
            if (m_showOverflowMenu) {
                if (hit(m_overflowMenuRect)) {
                    HandleOverflowMenuClick(pt);
                    return 0;
                } else if (!hit(m_btnOverflowRect)) {
                    CloseThemedMenu();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // -1. Preferences & Keybind settings modal clicks
            if (m_showSettings) {
                if (hit(m_settingsCloseBtn) || hit(m_settingsDoneBtn)) {
                    ToggleSettings();
                    return 0;
                }

                // Tab selection
                for (int i = 0; i < 4; ++i) {
                    if (hit(m_settingsTabRects[i])) {
                        m_settingsActiveTab = i;
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                }

                if (m_settingsActiveTab == 0) {
                    // General
                    if (hit(m_settingsAutostartBtn)) {
                        SetAutoStartEnabled(!IsAutoStartEnabled());
                        ShowToast(IsAutoStartEnabled() ? L"Opens with Windows" : L"Won't open with Windows");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleFocusLossRect)) {
                        m_closeOnFocusLoss = !m_closeOnFocusLoss;
                        SaveGeneralSettings();
                        ShowToast(m_closeOnFocusLoss ? L"Hides when you click away" : L"Stays open when you click away");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleKeepMemoryRect)) {
                        m_keepInMemory = !m_keepInMemory;
                        SaveGeneralSettings();
                        ShowToast(m_keepInMemory ? L"Keeps running in the background" : L"Exits when the window closes");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleUpdateCheckRect)) {
                        m_autoCheckUpdates = !m_autoCheckUpdates;
                        SaveGeneralSettings();
                        ShowToast(m_autoCheckUpdates ? L"Checks for updates automatically" : L"Update checks are off");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleAutoDownloadRect)) {
                        m_autoDownloadUpdates = !m_autoDownloadUpdates;
                        SaveGeneralSettings();
                        ShowToast(m_autoDownloadUpdates ? L"Downloads updates in the background" : L"Updates wait for you to start them");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleInstallOnCloseRect)) {
                        m_installOnClose = !m_installOnClose;
                        SaveGeneralSettings();
                        ShowToast(m_installOnClose ? L"Installs the update when you exit" : L"Updates install when you choose");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                }
                else if (m_settingsActiveTab == 1) {
                    // Hotkeys & Nav
                    if (hit(m_settingsRecordBtn)) {
                        m_isRecordingKeybind = !m_isRecordingKeybind;
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsResetBtn)) {
                        HotkeyConfig defCfg;
                        defCfg.name = L"Space";
                        defCfg.vkCode = VK_SPACE;
                        defCfg.ctrl = false;
                        defCfg.alt = false;
                        defCfg.shift = false;
                        defCfg.win = false;
                        ExplorerHook::SetHotkeyConfig(defCfg);
                        ExplorerHook::SaveHotkeyConfig();
                        ExplorerHook::ReapplyRegisteredHotkey(m_hwnd);
                        m_isRecordingKeybind = false;
                        ShowToast(L"Shortcut reset to Space");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    for (int i = 0; i < 5; ++i) {
                        if (hit(m_settingsPresetRects[i])) {
                            HotkeyConfig cfg;
                            if (i == 0) { cfg.name = L"Space"; cfg.vkCode = VK_SPACE; }
                            else if (i == 1) { cfg.name = L"Ctrl + Space"; cfg.vkCode = VK_SPACE; cfg.ctrl = true; }
                            else if (i == 2) { cfg.name = L"Alt + Space"; cfg.vkCode = VK_SPACE; cfg.alt = true; }
                            else if (i == 3) { cfg.name = L"Shift + Space"; cfg.vkCode = VK_SPACE; cfg.shift = true; }
                            else if (i == 4) { cfg.name = L"F4"; cfg.vkCode = VK_F4; }

                            ExplorerHook::SetHotkeyConfig(cfg);
                            ExplorerHook::SaveHotkeyConfig();
                            ExplorerHook::ReapplyRegisteredHotkey(m_hwnd);
                            m_isRecordingKeybind = false;
                            std::wstring msg = L"Keybind set to " + cfg.name;
                            ShowToast(msg.c_str());
                            InvalidateRect(m_hwnd, NULL, FALSE);
                            return 0;
                        }
                    }
                    if (hit(m_settingsToggleArrowNavRect)) {
                        m_arrowKeyNavEnabled = !m_arrowKeyNavEnabled;
                        SaveGeneralSettings();
                        ShowToast(m_arrowKeyNavEnabled ? L"Arrow keys browse files" : L"Arrow key browsing is off");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleLoopFolderRect)) {
                        m_loopFolderNav = !m_loopFolderNav;
                        SaveGeneralSettings();
                        ShowToast(m_loopFolderNav ? L"Wraps around at folder ends" : L"Stops at folder ends");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                }
                else if (m_settingsActiveTab == 2) {
                    // Viewer & Media
                    if (hit(m_settingsToggleCleanShowcaseRect)) {
                        m_cleanShowcaseMode = !m_cleanShowcaseMode;
                        SaveGeneralSettings();
                        ShowToast(m_cleanShowcaseMode ? L"Controls hide while viewing" : L"Controls stay visible");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleAutoplayRect)) {
                        m_autoPlayMedia = !m_autoPlayMedia;
                        SaveGeneralSettings();
                        ShowToast(m_autoPlayMedia ? L"Autoplay on" : L"Autoplay off");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleLoopMediaRect)) {
                        m_isLooping = !m_isLooping;
                        SaveLoopPref();
                        ShowToast(m_isLooping ? L"Looping on" : L"Looping off");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleLogDetectRect)) {
                        m_autoDetectLog = !m_autoDetectLog;
                        SaveGeneralSettings();
                        ShowToast(m_autoDetectLog ? L"Log detection on" : L"Log detection off");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleFormatBadgeRect)) {
                        m_showFormatBadge = !m_showFormatBadge;
                        SaveGeneralSettings();
                        UpdateWindowTitle();
                        ShowToast(m_showFormatBadge ? L"Format badge enabled" : L"Format badge disabled");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (hit(m_settingsToggleRememberSizeRect)) {
                        m_rememberWindowSize = !m_rememberWindowSize;
                        SaveGeneralSettings();
                        ShowToast(m_rememberWindowSize ? L"Window keeps its size" : L"Window fits each file");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                }
                else if (m_settingsActiveTab == 3) {
                    // About
                    if (hit(m_settingsAboutUpdateBtn)) {
                        CheckForUpdates(true);
                        return 0;
                    }
                    if (hit(m_settingsAboutGithubBtn)) {
                        ShellExecuteW(NULL, L"open", L"https://github.com/Code-Xceed/WinPreview", NULL, NULL, SW_SHOWNORMAL);
                        return 0;
                    }
                }

                if (!hit(m_settingsModalRect)) {
                    ToggleSettings();
                }
                return 0;
            }

            // Unsupported State Action Buttons
            if (m_docType == DocumentType::Unsupported) {
                if (hit(m_unsupportedOpenBtnRect)) {
                    m_pressedButtonId = BTN_UNSUPPORTED_OPEN;
                    ShellExecuteW(NULL, L"open", m_currentFilePath.c_str(), NULL, NULL, SW_SHOWNORMAL);
                    HideMainWindow();
                    return 0;
                }
                if (hit(m_unsupportedRevealBtnRect)) {
                    m_pressedButtonId = BTN_UNSUPPORTED_REVEAL;
                    std::wstring params = L"/select,\"" + m_currentFilePath + L"\"";
                    ShellExecuteW(NULL, L"open", L"explorer.exe", params.c_str(), NULL, SW_SHOWNORMAL);
                    HideMainWindow();
                    return 0;
                }
                if (hit(m_unsupportedCopyBtnRect)) {
                    m_pressedButtonId = BTN_UNSUPPORTED_COPY;
                    CopyTextToClipboard(m_hwnd, m_currentFilePath);
                    ShowToast(L"Copied file path");
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // System Engine Action Buttons
            if (m_docType == DocumentType::Binary || m_docType == DocumentType::Shortcut || m_docType == DocumentType::Certificate) {
                if (hit(m_system.GetPrimaryBtnRect())) {
                    m_system.ExecutePrimaryAction();
                    HideMainWindow();
                    return 0;
                }
                if (hit(m_system.GetSecondaryBtnRect())) {
                    m_system.ExecuteSecondaryAction();
                    HideMainWindow();
                    return 0;
                }
            }

            // 0. Search bar and inspector clicks
            if (m_showSearch && hit(m_searchBarRect)) {
                if (hit(m_searchPrevBtn)) PrevSearchMatch();
                else if (hit(m_searchNextBtn)) NextSearchMatch();
                else if (hit(m_searchCloseBtn)) ToggleSearch();
                return 0;
            }

            if (m_showInspector && hit(m_inspectorRect)) {
                if (hit(m_inspectorCloseRect)) {
                    m_pressedButtonId = BTN_INSPECTOR_CLOSE;
                    ToggleInspector();
                    return 0;
                }
                if (hit(m_inspectorCopyRect)) {
                    m_pressedButtonId = BTN_INSPECTOR_COPY;
                    CopyInspectorMetadata();
                    return 0;
                }
                return 0;
            }

            // 1. Toolbar dock clicks
            if (m_dockOpacity > 0.1f && hit(m_topDockRect)) {
                if (hit(m_btnSidebarRect)) {
                    m_pressedButtonId = BTN_SIDEBAR;
                    m_showSidebar = !m_showSidebar;
                    SavePdfSidebarPref();
                    UpdateLayout();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                } else if (hit(m_btnPrevPageRect)) {
                    m_pressedButtonId = BTN_PREV_PAGE;
                    PrevPage();
                } else if (hit(m_btnNextPageRect)) {
                    m_pressedButtonId = BTN_NEXT_PAGE;
                    NextPage();
                } else if (hit(m_btnZoomOutRect)) {
                    m_pressedButtonId = BTN_ZOOM_OUT;
                    ZoomOut();
                } else if (hit(m_btnZoomResetRect)) {
                    m_pressedButtonId = BTN_ZOOM_RESET;
                    if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.ResetZoom();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    } else {
                        ResetZoom();
                    }
                } else if (hit(m_btnZoomInRect)) {
                    m_pressedButtonId = BTN_ZOOM_IN;
                    ZoomIn();
                } else if (hit(m_btnZoomFitRect)) {
                    m_pressedButtonId = BTN_ZOOM_FIT;
                    FitToWindow();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                } else if (hit(m_btnRotateLeftRect)) {
                    m_pressedButtonId = BTN_ROTATE_L;
                    Rotate(-90);
                } else if (hit(m_btnRotateRightRect)) {
                    m_pressedButtonId = BTN_ROTATE_R;
                    Rotate(90);
                } else if (hit(m_btnToolbarFsRect)) {
                    m_pressedButtonId = BTN_TOOLBAR_FS;
                    ToggleFullscreen();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                } else if (hit(m_btnSettingsRect)) {
                    m_pressedButtonId = BTN_SETTINGS;
                    ToggleSettings();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                } else if (hit(m_btnSearchRect)) {
                    m_pressedButtonId = BTN_SEARCH;
                    ToggleSearch();
                } else if (hit(m_btnCropRect)) {
                    m_pressedButtonId = BTN_CROP;
                    if (m_hasDetectedContentBounds) {
                        m_trimBlackBars = !m_trimBlackBars;
                        int adaptW = (int)m_imageWidth;
                        int adaptH = (int)m_imageHeight;
                        if (m_trimBlackBars) {
                            adaptW = (int)(m_contentBounds.right - m_contentBounds.left + 0.5f);
                            adaptH = (int)(m_contentBounds.bottom - m_contentBounds.top + 0.5f);
                        }
                        AdaptWindowToMedia(adaptW, adaptH);
                        FitToWindow();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    } else {
                        ToggleCrop();
                    }
                } else if (hit(m_btnInfoRect)) {
                    m_pressedButtonId = BTN_INFO;
                    ToggleInspector();
                } else if (hit(m_btnSaveTextRect)) {
                    m_pressedButtonId = BTN_SAVE_FILE;
                    SaveCurrentTextFile();
                } else if (hit(m_btnUndoRect)) {
                    m_pressedButtonId = BTN_UNDO;
                    if (m_text.Undo()) {
                        UpdateWindowTitle();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                } else if (hit(m_btnRedoRect)) {
                    m_pressedButtonId = BTN_REDO;
                    if (m_text.Redo()) {
                        UpdateWindowTitle();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                } else if (hit(m_btnCutTextRect)) {
                    m_pressedButtonId = BTN_CUT;
                    if (m_text.Cut(m_hwnd)) {
                        UpdateWindowTitle();
                        ShowToast(L"Cut to clipboard");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                } else if (hit(m_btnCopyTextRect)) {
                    m_pressedButtonId = BTN_COPY_TEXT;
                    if (m_docType == DocumentType::Spreadsheet && m_text.IsTableView()) {
                        CopyTextToClipboard(m_hwnd, m_text.GetAllText());
                        ShowToast(L"Table copied");
                    } else {
                        if (m_text.Copy(m_hwnd)) {
                            ShowToast(m_text.HasSelection() ? L"Copied selection" : L"Copied line");
                        }
                    }
                    InvalidateRect(m_hwnd, NULL, FALSE);
                } else if (hit(m_btnPasteTextRect)) {
                    m_pressedButtonId = BTN_PASTE;
                    if (m_text.Paste(m_hwnd)) {
                        UpdateWindowTitle();
                        ShowToast(L"Pasted");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                } else if (hit(m_btnWrapTextRect)) {
                    m_pressedButtonId = BTN_WRAP_TEXT;
                    m_text.ToggleWordWrap();
                    ShowToast(m_text.IsWordWrap() ? L"Word wrap on" : L"Word wrap off");
                    InvalidateRect(m_hwnd, NULL, FALSE);
                } else if (hit(m_btnTableViewRect)) {
                    m_pressedButtonId = BTN_TABLE_VIEW;
                    m_text.ToggleTableView();
                    ShowToast(m_text.IsTableView() ? L"Table view" : L"Text view");
                    InvalidateRect(m_hwnd, NULL, FALSE);
                } else if (hit(m_btnOpenWithRect)) {
                    m_pressedButtonId = BTN_OPEN_WITH;
                    OpenCurrentFileInDefaultApp();
                } else if (hit(m_btnOverflowRect)) {
                    m_pressedButtonId = BTN_OVERFLOW_MENU;
                    if (m_showOverflowMenu) {
                        CloseThemedMenu();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    } else {
                        OpenThemedMenu(GetCurrentOverflowItems(), m_btnOverflowRect, false, false);
                    }
                }
                return 0;
            }

            // 2. Sidebar clicks (tab switching, page selection, or outline jump)
            if (m_showSidebar && pt.x < m_sidebarWidth) {
                if (hit(m_tabThumbsRect)) {
                    m_sidebarTab = 0;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (hit(m_tabOutlineRect)) {
                    m_sidebarTab = 1;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }

                if (m_sidebarTab == 0) {
                    for (const auto& item : m_thumbnails) {
                        if (pt.x >= item.rect.left && pt.x <= item.rect.right &&
                            pt.y >= item.rect.top && pt.y <= item.rect.bottom) {
                            SetPage(item.pageIndex);
                            break;
                        }
                    }
                } else {
                    float startY = 54.0f + m_outlineScrollY;
                    for (const auto& item : m_outline) {
                        float itemH = 28.0f;
                        if (pt.y >= startY && pt.y <= startY + itemH) {
                            SetPage(item.pageIndex);
                            break;
                        }
                        startY += itemH + 3.0f;
                    }
                }
                return 0;
            }

            // 3. Media canvas click
            if (m_docType == DocumentType::Media) {
                if (m_isAudioOnly && hit(m_audioWaveformRect)) {
                    WakeHudAndCursor();
                    m_isWaveformSeeking = true;
                    SetCapture(m_hwnd);
                    float frac = (pt.x - m_audioWaveformRect.left) / (m_audioWaveformRect.right - m_audioWaveformRect.left);
                    m_media.Seek(std::clamp(frac, 0.0f, 1.0f));
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
                    return 0;
                }
                // Single touch / click anywhere on media canvas reveals/hides GUI.
                // No accidental play/pause on background click - use the HUD or Space.
                if (!m_dockWasVisibleOnMouseDown) {
                    SetGuiVisibility(true);
                } else if (GetTickCount64() - m_guiRevealedAt > 450) {
                    SetGuiVisibility(false);
                }
                return 0;
            }

            // 3b. Text & Spreadsheet scrollbar, status bar, and canvas text interaction
            if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                D2D1_RECT_F canvasRect = GetCanvasRectDip();

                // 1. Scrollbar drag check
                if (m_text.HandleMouseDown(pt.x, pt.y, canvasRect)) {
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }

                // 2. Status bar click check (Spaces toggle, Word Wrap toggle, Save modified)
                if (m_text.HandleStatusBarClick(pt.x, pt.y, canvasRect, m_dpiScale)) {
                    UpdateWindowTitle();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }

                // 3. Text canvas click (caret placement, shift+click range selection)
                if (m_docType == DocumentType::Text || !m_text.IsTableView()) {
                    bool shiftHeld = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                    m_text.HandleClick(pt.x, pt.y, canvasRect, shiftHeld, m_dpiScale);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
                return 0;
            }

            // 4. Crop handles drag
            if (m_isCropActive && m_docType == DocumentType::Image && m_imageWidth > 0 && m_imageHeight > 0) {
                D2D1_RECT_F canvasRect = GetCanvasRectDip();
                float targetW = (float)m_imageWidth * m_zoom;
                float targetH = (float)m_imageHeight * m_zoom;
                float canvasCenterX = canvasRect.left + (canvasRect.right - canvasRect.left) / 2.0f;
                float canvasCenterY = canvasRect.top + (canvasRect.bottom - canvasRect.top) / 2.0f;
                float destLeft = canvasCenterX - (targetW / 2.0f) + m_panX;
                float destTop = canvasCenterY - (targetH / 2.0f) + m_panY;
                float cLeft = destLeft + (m_cropRect.left / (float)m_imageWidth) * targetW;
                float cTop = destTop + (m_cropRect.top / (float)m_imageHeight) * targetH;
                float cRight = destLeft + (m_cropRect.right / (float)m_imageWidth) * targetW;
                float cBottom = destTop + (m_cropRect.bottom / (float)m_imageHeight) * targetH;

                auto nearPt = [&](float x, float y) {
                    return std::abs(pt.x - x) <= 10.0f && std::abs(pt.y - y) <= 10.0f;
                };

                if (nearPt(cLeft, cTop)) m_cropDragHandle = 1;
                else if (nearPt(cRight, cTop)) m_cropDragHandle = 2;
                else if (nearPt(cRight, cBottom)) m_cropDragHandle = 3;
                else if (nearPt(cLeft, cBottom)) m_cropDragHandle = 4;
                else if (pt.x >= cLeft && pt.x <= cRight && pt.y >= cTop && pt.y <= cBottom) m_cropDragHandle = 5;

                if (m_cropDragHandle > 0) {
                    m_lastCropMouse = pt;
                    return 0;
                }
            }

            // 5. PDF Text Selection
            if (m_docType == DocumentType::Pdf) {
                D2D1_RECT_F canvasRect = GetCanvasRectDip();
                D2D1_POINT_2F pagePt = CanvasToPageCoords(pt.x, pt.y, canvasRect);
                int charIdx = m_pdf.GetCharIndexAtPos(pagePt.x, pagePt.y, 8.0, 8.0);
                if (charIdx >= 0) {
                    m_isSelectingText = true;
                    m_selStartIndex = charIdx;
                    m_selEndIndex = charIdx;
                    m_isDragging = false;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else {
                    if (m_selStartIndex >= 0) {
                        m_selStartIndex = -1;
                        m_selEndIndex = -1;
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                }
            }

            // 5.5 3D model: drag orbits, Shift+drag pans
            if (m_docType == DocumentType::Model) {
                m_modelDragging = true;
                m_modelPanning = (wParam & MK_SHIFT) != 0;
                m_modelDragLast = physPt;
                m_modelLastInteraction = GetTickCount64();
                m_modelDirty = true;
                return 0;
            }

            // 6. Canvas pan drag
            m_isDragging = true;
            m_isMomentumActive = false;
            m_dragVelX = 0.0f;
            m_dragVelY = 0.0f;
            m_targetPanX = m_panX;
            m_targetPanY = m_panY;
            return 0;
        }

        case WM_MOUSEMOVE: {
            POINT physPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            D2D1_POINT_2F pt = ClientToDip(physPt);

            if (m_docType == DocumentType::Model && m_modelDragging) {
                float dxDip = (float)(physPt.x - m_modelDragLast.x) / m_dpiScale;
                float dyDip = (float)(physPt.y - m_modelDragLast.y) / m_dpiScale;
                m_modelDragLast = physPt;
                if (m_modelPanning) {
                    m_model.Pan(m_modelCam, dxDip, dyDip);
                } else {
                    m_model.Orbit(m_modelCam, dxDip, dyDip);
                }
                m_modelLastInteraction = GetTickCount64();
                m_modelDirty = true;
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            if (m_docType == DocumentType::Folder && m_folder.IsArchive()) {
                int row = m_folder.HitTestRow(pt.x, pt.y, GetCanvasRectDip());
                if (row != m_folder.GetHover()) {
                    m_folder.SetHover(row);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }

            if (!m_isMouseTracking) {
                TRACKMOUSEEVENT tme = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, m_hwnd, 0 };
                if (TrackMouseEvent(&tme)) {
                    m_isMouseTracking = true;
                }
            }

            int dx = std::abs(physPt.x - m_lastActiveMousePos.x);
            int dy = std::abs(physPt.y - m_lastActiveMousePos.y);

            if (dx >= 2 || dy >= 2) {
                m_lastActiveMousePos = physPt;
                GetCursorPos(&m_lastGlobalMousePos);
                WakeAllUiAndCursor("WM_MOUSEMOVE");
            }

            // Crop dragging
            if (m_isCropActive && m_cropDragHandle > 0 && m_imageWidth > 0 && m_imageHeight > 0) {
                float dx = (pt.x - m_lastCropMouse.x) / m_zoom;
                float dy = (pt.y - m_lastCropMouse.y) / m_zoom;
                switch (m_cropDragHandle) {
                    case 1: m_cropRect.left += dx; m_cropRect.top += dy; break;
                    case 2: m_cropRect.right += dx; m_cropRect.top += dy; break;
                    case 3: m_cropRect.right += dx; m_cropRect.bottom += dy; break;
                    case 4: m_cropRect.left += dx; m_cropRect.bottom += dy; break;
                    case 5:
                        m_cropRect.left += dx; m_cropRect.right += dx;
                        m_cropRect.top += dy; m_cropRect.bottom += dy;
                        break;
                }
                m_cropRect.left = (std::clamp)(m_cropRect.left, 0.0f, (float)m_imageWidth);
                m_cropRect.right = (std::clamp)(m_cropRect.right, 0.0f, (float)m_imageWidth);
                m_cropRect.top = (std::clamp)(m_cropRect.top, 0.0f, (float)m_imageHeight);
                m_cropRect.bottom = (std::clamp)(m_cropRect.bottom, 0.0f, (float)m_imageHeight);
                m_lastCropMouse = pt;
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            // Text selection dragging
            if (m_isSelectingText && m_docType == DocumentType::Pdf) {
                D2D1_RECT_F canvasRect = GetCanvasRectDip();
                D2D1_POINT_2F pagePt = CanvasToPageCoords(pt.x, pt.y, canvasRect);
                int charIdx = m_pdf.GetCharIndexAtPos(pagePt.x, pagePt.y, 16.0, 16.0);
                if (charIdx >= 0 && charIdx != m_selEndIndex) {
                    m_selEndIndex = charIdx;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
                return 0;
            }

            // Audio waveform scrubbing & hover tracking
            if (m_docType == DocumentType::Media && m_isAudioOnly) {
                float width = m_audioWaveformRect.right - m_audioWaveformRect.left;
                if (m_isWaveformSeeking) {
                    if (width > 0.0f) {
                        float frac = (pt.x - m_audioWaveformRect.left) / width;
                        m_media.Seek((std::clamp)(frac, 0.0f, 1.0f));
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
                    }
                    return 0;
                }
                float oldHover = m_audioHoverFrac;
                if (width > 0.0f && pt.x >= m_audioWaveformRect.left && pt.x <= m_audioWaveformRect.right &&
                    pt.y >= m_audioWaveformRect.top && pt.y <= m_audioWaveformRect.bottom) {
                    m_audioHoverFrac = (pt.x - m_audioWaveformRect.left) / width;
                } else {
                    m_audioHoverFrac = -1.0f;
                }
                if (std::abs(m_audioHoverFrac - oldHover) > 0.02f) {
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }


            // Text / Spreadsheet scrollbar dragging or text drag selection
            if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                D2D1_RECT_F canvasRect = GetCanvasRectDip();
                if (m_text.IsDraggingScrollbar()) {
                    if (m_text.HandleMouseMove(pt.x, pt.y, canvasRect)) {
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                } else if (m_text.IsSelectingText()) {
                    m_text.HandleDrag(pt.x, pt.y, canvasRect, m_dpiScale);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // Hover tracking
            int oldHover = m_hoveredButtonId;
            m_hoveredButtonId = BTN_NONE;

            auto hit = [&](const D2D1_RECT_F& r) {
                return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
            };

            UpdateState updateState = m_updater.GetState();
            if (updateState == UpdateState::UpdateAvailable || updateState == UpdateState::Downloaded) {
                bool actHover = hit(m_updateActionBtnRect);
                bool disHover = hit(m_updateDismissBtnRect);
                if (actHover != m_updateActionBtnHover || disHover != m_updateDismissBtnHover) {
                    m_updateActionBtnHover = actHover;
                    m_updateDismissBtnHover = disHover;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
                if (actHover || disHover) {
                    SetCursor(LoadCursor(NULL, IDC_HAND));
                }
            }

            if (m_dockOpacity > 0.1f) {
                if (hit(m_btnSidebarRect)) m_hoveredButtonId = BTN_SIDEBAR;
                else if (hit(m_btnPrevPageRect)) m_hoveredButtonId = BTN_PREV_PAGE;
                else if (hit(m_btnNextPageRect)) m_hoveredButtonId = BTN_NEXT_PAGE;
                else if (hit(m_btnZoomOutRect)) m_hoveredButtonId = BTN_ZOOM_OUT;
                else if (hit(m_btnZoomResetRect)) m_hoveredButtonId = BTN_ZOOM_RESET;
                else if (hit(m_btnZoomInRect)) m_hoveredButtonId = BTN_ZOOM_IN;
                else if (hit(m_btnZoomFitRect)) m_hoveredButtonId = BTN_ZOOM_FIT;
                else if (hit(m_btnRotateLeftRect)) m_hoveredButtonId = BTN_ROTATE_L;
                else if (hit(m_btnRotateRightRect)) m_hoveredButtonId = BTN_ROTATE_R;
                else if (m_showUpdateSheet && hit(m_updateSheetClose)) m_hoveredButtonId = BTN_UPDATE_CLOSE;
                else if (m_showUpdateSheet && hit(m_updateSheetPrimary)) m_hoveredButtonId = BTN_UPDATE_PRIMARY;
                else if (m_showUpdateSheet && hit(m_updateSheetSecondary)) m_hoveredButtonId = BTN_UPDATE_SECONDARY;
                else if (m_showUpdateSheet && hit(m_updateSheetTertiary)) m_hoveredButtonId = BTN_UPDATE_TERTIARY;
                else if (hit(m_btnToolbarFsRect)) m_hoveredButtonId = BTN_TOOLBAR_FS;
                else if (hit(m_btnSettingsRect)) m_hoveredButtonId = BTN_SETTINGS;
                else if (hit(m_btnSearchRect)) m_hoveredButtonId = BTN_SEARCH;
                else if (hit(m_btnCropRect)) m_hoveredButtonId = BTN_CROP;
                else if (hit(m_btnInfoRect)) m_hoveredButtonId = BTN_INFO;
                else if (hit(m_btnSaveTextRect)) m_hoveredButtonId = BTN_SAVE_FILE;
                else if (hit(m_btnUndoRect)) m_hoveredButtonId = BTN_UNDO;
                else if (hit(m_btnRedoRect)) m_hoveredButtonId = BTN_REDO;
                else if (hit(m_btnCutTextRect)) m_hoveredButtonId = BTN_CUT;
                else if (hit(m_btnCopyTextRect)) m_hoveredButtonId = BTN_COPY_TEXT;
                else if (hit(m_btnPasteTextRect)) m_hoveredButtonId = BTN_PASTE;
                else if (hit(m_btnWrapTextRect)) m_hoveredButtonId = BTN_WRAP_TEXT;
                else if (hit(m_btnTableViewRect)) m_hoveredButtonId = BTN_TABLE_VIEW;
                else if (hit(m_btnOpenWithRect)) m_hoveredButtonId = BTN_OPEN_WITH;
                else if (hit(m_btnOverflowRect)) m_hoveredButtonId = BTN_OVERFLOW_MENU;
            }
            if (m_showOverflowMenu) {
                int oldHover = m_overflowHoveredIndex;
                m_overflowHoveredIndex = GetOverflowItemIndexAt(pt);
                if (m_overflowHoveredIndex != oldHover) {
                    InvalidateRect(m_hwnd, NULL, FALSE);
                }
            }
            if (m_docType == DocumentType::Unsupported) {
                if (hit(m_unsupportedOpenBtnRect)) m_hoveredButtonId = BTN_UNSUPPORTED_OPEN;
                else if (hit(m_unsupportedRevealBtnRect)) m_hoveredButtonId = BTN_UNSUPPORTED_REVEAL;
                else if (hit(m_unsupportedCopyBtnRect)) m_hoveredButtonId = BTN_UNSUPPORTED_COPY;
            }
            if (m_docType == DocumentType::Binary || m_docType == DocumentType::Shortcut || m_docType == DocumentType::Certificate) {
                if (hit(m_system.GetPrimaryBtnRect())) m_hoveredButtonId = BTN_SYSTEM_PRIMARY;
                else if (hit(m_system.GetSecondaryBtnRect())) m_hoveredButtonId = BTN_SYSTEM_SECONDARY;
            }
            if (hit(m_tabThumbsRect)) m_hoveredButtonId = BTN_SIDEBAR_TAB_THUMBS;
            else if (hit(m_tabOutlineRect)) m_hoveredButtonId = BTN_SIDEBAR_TAB_OUTLINE;
            else if (hit(m_searchPrevBtn)) m_hoveredButtonId = BTN_SEARCH_PREV;
            else if (hit(m_searchNextBtn)) m_hoveredButtonId = BTN_SEARCH_NEXT;
            else if (hit(m_searchCloseBtn)) m_hoveredButtonId = BTN_SEARCH_CLOSE;

            if (m_showInspector) {
                if (hit(m_inspectorCloseRect)) m_hoveredButtonId = BTN_INSPECTOR_CLOSE;
                else if (hit(m_inspectorCopyRect)) m_hoveredButtonId = BTN_INSPECTOR_COPY;
            }

            if (m_showSettings) {
                if (hit(m_settingsCloseBtn)) m_hoveredButtonId = BTN_SETTINGS_CLOSE;
                else if (hit(m_settingsDoneBtn)) m_hoveredButtonId = BTN_SETTINGS_DONE;
                else if (hit(m_settingsRecordBtn)) m_hoveredButtonId = BTN_SETTINGS_RECORD;
                else if (hit(m_settingsResetBtn)) m_hoveredButtonId = BTN_SETTINGS_RESET;
                else if (hit(m_settingsAboutUpdateBtn)) m_hoveredButtonId = BTN_SETTINGS_ABOUT_UPDATE_NOW;
                else if (hit(m_settingsAboutGithubBtn)) m_hoveredButtonId = BTN_SETTINGS_ABOUT_GITHUB;
                else {
                    for (int i = 0; i < 4; ++i) {
                        if (hit(m_settingsTabRects[i])) {
                            m_hoveredButtonId = BTN_SETTINGS_TAB_0 + i;
                            break;
                        }
                    }
                    for (int i = 0; i < 5; ++i) {
                        if (hit(m_settingsPresetRects[i])) {
                            m_hoveredButtonId = BTN_SETTINGS_PRESET_1 + i;
                            break;
                        }
                    }
                    if (hit(m_settingsAutostartBtn)) m_hoveredButtonId = BTN_SETTINGS_AUTOSTART;
                    else if (hit(m_settingsToggleFocusLossRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_FOCUS_LOSS;
                    else if (hit(m_settingsToggleKeepMemoryRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_KEEP_MEMORY;
                    else if (hit(m_settingsToggleUpdateCheckRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_UPDATE_CHECK;
                else if (hit(m_settingsToggleAutoDownloadRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_AUTO_DOWNLOAD;
                else if (hit(m_settingsToggleInstallOnCloseRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_INSTALL_ON_CLOSE;
                    else if (hit(m_settingsToggleArrowNavRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_ARROW_NAV;
                    else if (hit(m_settingsToggleLoopFolderRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_LOOP_FOLDER;
                    else if (hit(m_settingsToggleAutoplayRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_AUTOPLAY;
                    else if (hit(m_settingsToggleLoopMediaRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_LOOP_MEDIA;
                    else if (hit(m_settingsToggleLogDetectRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_LOG_DETECT;
                    else if (hit(m_settingsToggleFormatBadgeRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_FORMAT_BADGE;
                    else if (hit(m_settingsToggleRememberSizeRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_REMEMBER_SIZE;
                    else if (hit(m_settingsToggleCleanShowcaseRect)) m_hoveredButtonId = BTN_SETTINGS_TOGGLE_CLEAN_SHOWCASE;
                }
            }

            int oldThumbHover = m_hoveredThumbnailIndex;
            m_hoveredThumbnailIndex = -1;
            if (m_showSidebar && m_sidebarTab == 0 && pt.x < m_sidebarWidth) {
                for (size_t i = 0; i < m_thumbnails.size(); i++) {
                    const auto& item = m_thumbnails[i];
                    if (pt.x >= item.rect.left && pt.x <= item.rect.right &&
                        pt.y >= item.rect.top && pt.y <= item.rect.bottom) {
                        m_hoveredThumbnailIndex = (int)i;
                        break;
                    }
                }
            }

            if (oldHover != m_hoveredButtonId || oldThumbHover != m_hoveredThumbnailIndex) {
                // Hovering a new control restarts the tooltip delay; the render
                // pump may be asleep on a static document, so wake it here.
                if (oldHover != m_hoveredButtonId && m_hoveredButtonId != BTN_NONE) {
                    m_hoverTimeMs = 0;
                    EnsureAnimTimer();
                }
                InvalidateRect(m_hwnd, NULL, FALSE);
            }

            if (m_isDragging) {
                float dx = pt.x - m_lastMousePos.x;
                float dy = pt.y - m_lastMousePos.y;
                if (std::hypot(pt.x - m_mouseDownPos.x, pt.y - m_mouseDownPos.y) > 5.0f) {
                    m_hasDraggedDistance = true;
                }
                m_panX += dx;
                m_panY += dy;
                m_targetPanX = m_panX;
                m_targetPanY = m_panY;
                m_isFitMode = false;
                m_lastMousePos = pt;
                InvalidateRect(m_hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            m_isMouseTracking = false;
            SetCursorVisibility(true);
            m_hoveredButtonId = BTN_NONE;
            m_hoveredThumbnailIndex = -1;
            m_audioHoverFrac = -1.0f;
            InvalidateRect(m_hwnd, NULL, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            ReleaseCapture();
            bool wasDraggingDistance = m_hasDraggedDistance;
            bool wasCropDragging = (m_cropDragHandle > 0);
            bool wasSelectingText = m_isSelectingText;
            bool wasScrubbing = m_isScrubbing || m_isWaveformSeeking;
            m_isDragging = false;
            m_isMomentumActive = false;
            m_dragVelX = 0.0f;
            m_dragVelY = 0.0f;
            m_isScrubbing = false;
            m_isWaveformSeeking = false;
            m_isSelectingText = false;
            m_cropDragHandle = 0;
            m_pressedButtonId = BTN_NONE;
            m_text.HandleMouseUp();

            POINT physPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            D2D1_POINT_2F pt = ClientToDip(physPt);
            auto hit = [&](const D2D1_RECT_F& r) {
                return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
            };

            // If it was a clean click without dragging movement on the canvas (Image, Svg, PDF, Office, etc.):
            if (!wasDraggingDistance && !wasCropDragging && !wasSelectingText && !wasScrubbing &&
                !m_showSettings && !m_showSearch && !m_showInspector && !m_showOverflowMenu &&
                m_docType != DocumentType::Text && m_docType != DocumentType::Spreadsheet && m_docType != DocumentType::None &&
                m_docType != DocumentType::Media) {
                // Check if click was NOT on top dock or sidebar
                bool hitDock = (m_dockOpacity > 0.05f && hit(m_topDockRect));
                bool hitSidebar = (m_showSidebar && pt.x < m_sidebarWidth);
                if (!hitDock && !hitSidebar) {
                    if (m_dockWasVisibleOnMouseDown) {
                        // A click that arrives right after mouse movement revealed the
                        // controls should keep them, not hide them instantly. Other
                        // reveals (activation, a previous click) never swallow a click.
                        if (!m_guiRevealedByMouseOnDown ||
                            GetTickCount64() - m_guiRevealedAt > 450) {
                            SetGuiVisibility(false);
                        }
                    } else {
                        SetGuiVisibility(true);
                    }
                }
            }

            InvalidateRect(m_hwnd, NULL, FALSE);
            return 0;
        }

        case WM_CAPTURECHANGED: {
            m_isDragging = false;
            m_isMomentumActive = false;
            m_dragVelX = 0.0f;
            m_dragVelY = 0.0f;
            m_isScrubbing = false;
            m_isWaveformSeeking = false;
            m_isSelectingText = false;
            m_cropDragHandle = 0;
            m_pressedButtonId = BTN_NONE;
            m_text.HandleMouseUp();
            InvalidateRect(m_hwnd, NULL, FALSE);
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            POINT physPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            D2D1_POINT_2F pt = ClientToDip(physPt);
            auto hit = [&](const D2D1_RECT_F& r) {
                return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
            };
            if (hit(m_topDockRect)) {
                // Forward rapid button clicks on the top toolbar dock as normal clicks so they aren't dropped!
                SendMessage(m_hwnd, WM_LBUTTONDOWN, wParam, lParam);
                return 0;
            }
            if (m_docType == DocumentType::Folder && m_folder.IsArchive()) {
                int row = m_folder.HitTestRow(pt.x, pt.y, GetCanvasRectDip());
                if (row >= 0) {
                    m_folder.SetSelection(row);
                    if (m_folder.EnterFolder((size_t)row)) {
                        m_formatBadgeText = m_folder.GetFormatBadge();
                    }
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    UpdateWindow(m_hwnd);
                }
                return 0;
            }

            if (m_docType == DocumentType::Text || (m_docType == DocumentType::Spreadsheet && !m_text.IsTableView())) {
                D2D1_RECT_F canvasRect = GetCanvasRectDip();
                m_text.HandleDoubleClick(pt.x, pt.y, canvasRect, m_dpiScale);
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }
            // Touch/click-based function activations (double-click zoom / fullscreen) removed per design spec.
            // Rapid double-clicks are treated as safe interactions without unexpected zooms or playback interruptions.
            return 0;
        }

        case WM_CANCELMODE: {
            // Sent when capture is lost or the app is dismissed; the themed
            // menu has no native popup to consume it, so close it here.
            CloseThemedMenu();
            return 0;
        }

        case WM_RBUTTONDOWN: {
            WakeAllUiAndCursor("MOUSE_CLICK");
            return 0;
        }

        case WM_RBUTTONUP: {
            POINT physPt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            POINT screenPt = physPt;
            ClientToScreen(m_hwnd, &screenPt);
            ShowContextMenu(screenPt.x, screenPt.y);
            return 0;
        }

        case WM_CONTEXTMENU: {
            int x = GET_X_LPARAM(lParam);
            int y = GET_Y_LPARAM(lParam);
            if (x == -1 && y == -1) {
                RECT rc;
                GetClientRect(m_hwnd, &rc);
                POINT pt = { (rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2 };
                ClientToScreen(m_hwnd, &pt);
                x = pt.x;
                y = pt.y;
            }
            ShowContextMenu(x, y);
            return 0;
        }

        case WM_MBUTTONDOWN: {
            WakeAllUiAndCursor("MOUSE_CLICK");
            break;
        }

        case WM_CHAR: {
            WakeAllUiAndCursor();
            // The settings modal and keybind recorder own the keyboard; keystrokes
            // must never leak into the document behind them.
            if (m_showSettings || m_isRecordingKeybind) return 0;

            if (m_showSearch) {
                if (wParam == VK_BACK) {
                    if (!m_searchQuery.empty()) {
                        m_searchQuery.pop_back();
                        SetTimer(m_hwnd, TIMER_SEARCH_DEBOUNCE, 220, NULL);
                    }
                } else if (wParam == VK_RETURN || wParam == VK_ESCAPE) {
                    // Handled in WM_KEYDOWN
                } else if (wParam >= 32) {
                    m_searchQuery.push_back((WCHAR)wParam);
                    // Debounce: scanning a large PDF on every keystroke blocks the UI.
                    SetTimer(m_hwnd, TIMER_SEARCH_DEBOUNCE, 220, NULL);
                }
                return 0;
            }

            if (m_docType == DocumentType::Text || (m_docType == DocumentType::Spreadsheet && !m_text.IsTableView())) {
                wchar_t ch = (wchar_t)wParam;
                // Control characters are handled once in WM_KEYDOWN (Ctrl+X/V/Z/...).
                // TranslateMessage also emits WM_CHAR for them; processing here made
                // every shortcut run twice (Ctrl+X cut a selection and then a line).
                if (ch < 32 && ch != L'\t') return 0;
                if (m_text.IsReadOnly()) return 0;
                if (ch >= 32 || ch == L'\t') {
                    if (m_text.InsertChar(ch)) {
                        UpdateWindowTitle();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                }
            }
            break;
        }

        case WM_SYSKEYDOWN:
        case WM_KEYDOWN: {
            if (m_docType == DocumentType::Model) {
                const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                if (!ctrl) {
                    switch (wParam) {
                        case 'R': ResetModelView(); return 0;
                        case 'W':
                            m_modelWireframe = !m_modelWireframe;
                            ShowToast(m_modelWireframe ? L"Wireframe on" : L"Wireframe off");
                            InvalidateModelFrame();
                            return 0;
                        case 'G':
                            m_modelGrid = !m_modelGrid;
                            ShowToast(m_modelGrid ? L"Grid on" : L"Grid off");
                            InvalidateModelFrame();
                            return 0;
                        case 'S':
                            m_modelSmooth = !m_modelSmooth;
                            ShowToast(m_modelSmooth ? L"Smooth shading" : L"Flat shading");
                            InvalidateModelFrame();
                            return 0;
                        case 'A':
                            m_modelAutoRotate = !m_modelAutoRotate;
                            ShowToast(m_modelAutoRotate ? L"Auto-rotate on" : L"Auto-rotate off");
                            InvalidateModelFrame();
                            return 0;
                        default: break;
                    }
                }
            }
            WakeAllUiAndCursor();
            // Any key can start an animation (play/pause, page turns, scrolling).
            EnsureAnimTimer();

            // The PDF search box is a text field: only its own navigation keys may
            // reach the global shortcut switch (Space used to flip the page while
            // typing, 'S' hid the sidebar, 'F' toggled fullscreen, ...).
            if (m_showSearch) {
                if (wParam == VK_ESCAPE ||
                    ((wParam == 'F' || wParam == 'f') && (GetKeyState(VK_CONTROL) & 0x8000))) {
                    ToggleSearch();
                    return 0;
                }
                if (wParam == VK_RETURN) {
                    bool shiftDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                    if (shiftDown) PrevSearchMatch(); else NextSearchMatch();
                    return 0;
                }
                if (wParam == VK_BACK) return 0; // WM_CHAR performs the deletion
                return 0; // swallow every other shortcut while typing
            }

            // Multipage images (TIFF): arrows and page keys change pages.
            if (m_docType == DocumentType::Image && m_imagePageCount > 1) {
                if (wParam == VK_RIGHT || wParam == VK_DOWN || wParam == VK_NEXT || wParam == VK_SPACE) {
                    if (LoadImagePage(m_imagePage + 1)) InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
                if (wParam == VK_LEFT || wParam == VK_UP || wParam == VK_PRIOR || wParam == VK_BACK) {
                    if (LoadImagePage(m_imagePage - 1)) InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // Comic view: arrows and page keys turn pages.
            if (m_docType == DocumentType::Comic) {
                if (wParam == VK_RIGHT || wParam == VK_DOWN || wParam == VK_NEXT || wParam == VK_SPACE) {
                    m_comic.NextPage();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
                if (wParam == VK_LEFT || wParam == VK_UP || wParam == VK_PRIOR || wParam == VK_BACK) {
                    m_comic.PreviousPage();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // Book view: Ctrl +/-/0 changes the reading size.
            if (m_docType == DocumentType::OfficeDoc && m_office.GetKind() == OfficeKind::Book &&
                ((GetKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_CONTROL) & 0x8000))) {
                const int vk = (int)wParam;
                if (vk == VK_OEM_PLUS || vk == VK_ADD || vk == 0xBB) {
                    m_office.SetBookFontSize(m_office.GetBookFontSize() + 1);
                    SaveBookFontSize();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
                if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT || vk == 0xBD) {
                    m_office.SetBookFontSize(m_office.GetBookFontSize() - 1);
                    SaveBookFontSize();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
                if (vk == L'0' || vk == VK_NUMPAD0) {
                    m_office.SetBookFontSize(1);
                    SaveBookFontSize();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            // Book view: PageDown / PageUp walk chapters.
            if (m_docType == DocumentType::OfficeDoc && m_office.GetKind() == OfficeKind::Book) {
                if (wParam == VK_NEXT || wParam == VK_PRIOR) {
                    int delta = (wParam == VK_NEXT) ? 1 : -1;
                    int target = m_office.ActiveChapter() + delta;
                    if (m_office.GoToChapter(target)) {
                        SaveBookProgress();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                }
            }

            // Archive list: arrows move the selection, Enter opens, Backspace goes up.
            if (m_docType == DocumentType::Folder && m_folder.IsArchive() && !m_folder.HasError()) {
                const int count = (int)m_folder.GetItems().size();
                if (wParam == VK_DOWN || wParam == VK_UP) {
                    int next = m_folder.GetSelection();
                    next += (wParam == VK_DOWN) ? 1 : -1;
                    if (next < 0) next = 0;
                    if (next >= count) next = count - 1;
                    if (count > 0) {
                        m_folder.SetSelection(next);
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                }
                if (wParam == VK_RETURN) {
                    int sel = m_folder.GetSelection();
                    if (sel >= 0 && m_folder.EnterFolder((size_t)sel)) {
                        m_formatBadgeText = m_folder.GetFormatBadge();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                }
                if (wParam == VK_BACK) {
                    if (m_folder.GoUp()) {
                        m_formatBadgeText = m_folder.GetFormatBadge();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                }
                if (wParam == VK_ESCAPE && !m_folder.GetSearchQuery().empty()) {
                    m_folder.SetSearch(L"");
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
            }

            bool isCtrl = ((GetKeyState(VK_CONTROL) & 0x8000) != 0) || ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
            bool isShift = ((GetKeyState(VK_SHIFT) & 0x8000) != 0) || ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
            bool isAlt = ((GetKeyState(VK_MENU) & 0x8000) != 0) || ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) || (msg == WM_SYSKEYDOWN);

            // -0.5 Keyboard focus for the floating dock. Tab never steals the
            // Tab key from a text editor (it inserts indentation there).
            if (!m_isRecordingKeybind) {
                const bool editorWantsTab =
                    (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) && !isCtrl;
                if (wParam == VK_TAB && !editorWantsTab) {
                    CycleDockFocus(isShift);
                    return 0;
                }
                if (wParam == VK_ESCAPE && m_keyboardFocusId != 0) {
                    m_keyboardFocusId = 0;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }
                if ((wParam == VK_RETURN || wParam == VK_SPACE) && m_keyboardFocusId != 0 &&
                    !isCtrl && !isAlt && m_dockOpacity > 0.02f) {
                    ActivateFocusedDockButton();
                    return 0;
                }
            }

            // -1. Keybind Recording Mode (Interactive Key Capture)
            if (m_isRecordingKeybind) {
                if (wParam == VK_CONTROL || wParam == VK_SHIFT || wParam == VK_MENU || wParam == VK_LWIN || wParam == VK_RWIN) {
                    return 0; // Pure modifier key down, wait for actual combination key
                }
                if (wParam == VK_ESCAPE) {
                    m_isRecordingKeybind = false;
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }

                HotkeyConfig newCfg;
                newCfg.ctrl = isCtrl;
                newCfg.alt = isAlt;
                newCfg.shift = isShift;
                newCfg.win = ((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_RWIN) & 0x8000) != 0);
                newCfg.vkCode = (UINT)wParam;

                std::wstring name;
                if (newCfg.ctrl) name += L"Ctrl + ";
                if (newCfg.alt) name += L"Alt + ";
                if (newCfg.shift) name += L"Shift + ";
                if (newCfg.win) name += L"Win + ";

                if (wParam == VK_SPACE) name += L"Space";
                else if (wParam >= VK_F1 && wParam <= VK_F24) name += L"F" + std::to_wstring(wParam - VK_F1 + 1);
                else if (wParam >= 'A' && wParam <= 'Z') name += (wchar_t)wParam;
                else if (wParam >= '0' && wParam <= '9') name += (wchar_t)wParam;
                else if (wParam == VK_TAB) name += L"Tab";
                else if (wParam == VK_OEM_3) name += L"`";
                else if (wParam == VK_RETURN) name += L"Enter";
                else {
                    WCHAR keyName[64] = {0};
                    UINT scanCode = MapVirtualKeyW((UINT)wParam, MAPVK_VK_TO_VSC);
                    if (scanCode > 0 && GetKeyNameTextW(scanCode << 16, keyName, 64) > 0) {
                        name += keyName;
                    } else {
                        name += L"Key " + std::to_wstring(wParam);
                    }
                }

                newCfg.name = name;
                ExplorerHook::SetHotkeyConfig(newCfg);
                ExplorerHook::SaveHotkeyConfig();
                ExplorerHook::ReapplyRegisteredHotkey(m_hwnd);
                m_isRecordingKeybind = false;
                std::wstring toast = L"Keybind set to " + name;
                ShowToast(toast.c_str());
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            // -0.5 Overflow Menu Escape
            if (m_showOverflowMenu && wParam == VK_ESCAPE) {
                CloseThemedMenu();
                InvalidateRect(m_hwnd, NULL, FALSE);
                return 0;
            }

            // 0. Update sheet Escape
            if (m_showUpdateSheet && wParam == VK_ESCAPE) {
                SetShowUpdateSheet(false);
                return 0;
            }

            // 0. Settings Modal Escape
            if (m_showSettings && wParam == VK_ESCAPE) {
                ToggleSettings();
                return 0;
            }

            // 0.1 Inspector Escape
            if (m_showInspector && wParam == VK_ESCAPE) {
                ToggleInspector();
                return 0;
            }

            // 1. Ctrl+, to open/toggle Settings Modal
            if (isCtrl && (wParam == VK_OEM_COMMA || wParam == ',' || wParam == 0xBC)) {
                ToggleSettings();
                return 0;
            }

            // If settings modal is open, consume all other key presses so background document is unaffected
            if (m_showSettings) {
                return 0;
            }

            // Global shortcut: Ctrl+Shift+C -> Copy Full File Path
            if (isCtrl && isShift && (wParam == 'C' || wParam == 'c')) {
                if (!m_currentFilePath.empty()) {
                    CopyTextToClipboard(m_hwnd, m_currentFilePath);
                    ShowToast(L"Copied file path");
                    return 0;
                }
            }

            // Global shortcut: Ctrl+O -> Open in Default System App
            if (isCtrl && !isShift && !isAlt && (wParam == 'O' || wParam == 'o')) {
                if (!m_currentFilePath.empty()) {
                    ShellExecuteW(NULL, L"open", m_currentFilePath.c_str(), NULL, NULL, SW_SHOWNORMAL);
                    HideMainWindow();
                    return 0;
                }
            }

            // Global shortcut: F5 or Ctrl+R -> Reload current preview and check for updates
            if ((wParam == VK_F5) || (isCtrl && !isShift && !isAlt && (wParam == 'R' || wParam == 'r'))) {
                CheckForUpdates(true);
                if (!m_currentFilePath.empty()) {
                    std::wstring cur = m_currentFilePath;
                    OpenFile(cur);
                    ShowToast(L"Reloaded. Checking for updates…");
                    return 0;
                }
                return 0;
            }

            // Global shortcut: Ctrl+Shift+U -> Simulate update notification (Test UX)
            if (isCtrl && isShift && !isAlt && (wParam == 'U' || wParam == 'u')) {
                m_updater.SimulateUpdateForTesting();
                ShowToast(L"Test update v1.1.0 is ready");
                ShowUpdatePopup();
                return 0;
            }

            // Global shortcut: Ctrl+U -> Check for updates (Production network query)
            if (isCtrl && !isShift && !isAlt && (wParam == 'U' || wParam == 'u')) {
                CheckForUpdates(true);
                return 0;
            }

            // =========================================================================
            // TEXT & SPREADSHEET EDITOR SHORTCUTS & NAVIGATION (MINI VS CODE)
            // =========================================================================
            if (m_docType == DocumentType::Text || (m_docType == DocumentType::Spreadsheet && !m_text.IsTableView())) {
                if (isCtrl) {
                    if (wParam == 'S') {
                        SaveCurrentTextFile();
                        return 0;
                    } else if (wParam == 'Z') {
                        if (isShift) {
                            if (m_text.Redo()) {
                                UpdateWindowTitle();
                                InvalidateRect(m_hwnd, NULL, FALSE);
                            }
                        } else {
                            if (m_text.Undo()) {
                                UpdateWindowTitle();
                                InvalidateRect(m_hwnd, NULL, FALSE);
                            }
                        }
                        return 0;
                    } else if (wParam == 'Y') {
                        if (m_text.Redo()) {
                            UpdateWindowTitle();
                            InvalidateRect(m_hwnd, NULL, FALSE);
                        }
                        return 0;
                    } else if (wParam == 'A') {
                        m_text.SelectAll();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    } else if (wParam == 'X') {
                        if (m_text.Cut(m_hwnd)) {
                            UpdateWindowTitle();
                            ShowToast(L"Cut to clipboard");
                            InvalidateRect(m_hwnd, NULL, FALSE);
                        }
                        return 0;
                    } else if (wParam == 'C') {
                        if (m_text.Copy(m_hwnd)) {
                            ShowToast(m_text.HasSelection() ? L"Copied selection" : L"Copied line");
                            InvalidateRect(m_hwnd, NULL, FALSE);
                        }
                        return 0;
                    } else if (wParam == 'V') {
                        if (m_text.Paste(m_hwnd)) {
                            UpdateWindowTitle();
                            ShowToast(L"Pasted");
                            InvalidateRect(m_hwnd, NULL, FALSE);
                        }
                        return 0;
                    } else if (wParam == 'I') {
                        ToggleInspector();
                        return 0;
                    }
                }

                // Alt+Z toggles word wrap in VS Code!
                if (isAlt && (wParam == 'Z' || wParam == 'z')) {
                    m_text.ToggleWordWrap();
                    ShowToast(m_text.IsWordWrap() ? L"Word wrap on" : L"Word wrap off");
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                }

                // Alt+Left / Alt+Right navigates files even while editing text
                if (isAlt && wParam == VK_LEFT) {
                    NavigateFolder(-1);
                    return 0;
                } else if (isAlt && wParam == VK_RIGHT) {
                    NavigateFolder(1);
                    return 0;
                }

                // Keyboard editing keys
                if (wParam == VK_RETURN) {
                    if (isCtrl) {
                        OpenCurrentFileInDefaultApp();
                        return 0;
                    }
                    if (m_text.InsertNewline()) {
                        UpdateWindowTitle();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                } else if (wParam == VK_BACK) {
                    if (m_text.DeleteChar(true)) {
                        UpdateWindowTitle();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                } else if (wParam == VK_DELETE) {
                    if (m_text.DeleteChar(false)) {
                        UpdateWindowTitle();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                } else if (wParam == VK_TAB) {
                    if (m_text.Indent(isShift)) {
                        UpdateWindowTitle();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    }
                    return 0;
                } else if (wParam == VK_LEFT) {
                    if (isCtrl) {
                        m_text.MoveWord(-1, isShift);
                    } else {
                        m_text.MoveCursor(0, -1, isShift);
                    }
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_RIGHT) {
                    if (isCtrl) {
                        m_text.MoveWord(1, isShift);
                    } else {
                        m_text.MoveCursor(0, 1, isShift);
                    }
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_UP) {
                    m_text.MoveCursor(-1, 0, isShift);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_DOWN) {
                    m_text.MoveCursor(1, 0, isShift);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_PRIOR) {
                    m_text.PageUp(600.0f);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_NEXT) {
                    m_text.PageDown(600.0f);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_HOME) {
                    m_text.MoveHome(isShift);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_END) {
                    m_text.MoveEnd(isShift);
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_F11) {
                    ToggleFullscreen();
                    InvalidateRect(m_hwnd, NULL, FALSE);
                    return 0;
                } else if (wParam == VK_ESCAPE) {
                    if (m_text.HasSelection()) {
                        m_text.ClearSelection();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (m_showInspector) {
                        ToggleInspector();
                        return 0;
                    }
                    if (m_isFullscreen) {
                        ToggleFullscreen();
                        return 0;
                    }
                    HideMainWindow();
                    return 0;
                }

                // Anything that produces a character must reach WM_CHAR, not the
                // global single-key shortcuts below (typing "f" used to toggle
                // fullscreen, Space paged the document, digits zoomed, ...).
                const bool isTypingKey =
                    wParam == VK_SPACE ||
                    (wParam >= '0' && wParam <= '9') ||
                    (wParam >= 'A' && wParam <= 'Z') ||
                    (wParam >= VK_NUMPAD0 && wParam <= VK_DIVIDE) ||
                    (wParam >= VK_OEM_1 && wParam <= VK_OEM_3) ||
                    (wParam >= VK_OEM_4 && wParam <= VK_OEM_7) ||
                    wParam == VK_OEM_102;
                if (isTypingKey && !isCtrl && !isAlt) {
                    return 0;
                }
            } else if (m_docType == DocumentType::Spreadsheet && m_text.IsTableView()) {
                if (isCtrl && wParam == 'C') {
                    CopyTextToClipboard(m_hwnd, m_text.GetAllText());
                    ShowToast(L"Table copied");
                    return 0;
                }
            }

            if (isCtrl) {
                if (wParam == 'C' || wParam == 'c') {
                    if (m_docType == DocumentType::Markdown && m_html.IsActive()) {
                        std::wstring pageText;
                        if (m_html.GetPageText(pageText) && !pageText.empty()) {
                            CopyTextToClipboard(m_hwnd, pageText);
                            ShowToast(L"Page text copied");
                        }
                        return 0;
                    }
                    if (m_docType == DocumentType::Rtf) {
                        CopyTextToClipboard(m_hwnd, m_rtf.GetPlainText());
                        ShowToast(L"Document text copied");
                        return 0;
                    }
                    if (m_docType == DocumentType::Pdf) {
                        CopySelectedText();
                        return 0;
                    } else if (!m_currentFilePath.empty()) {
                        CopyTextToClipboard(m_hwnd, m_currentFilePath);
                        ShowToast(L"Copied file path");
                        return 0;
                    }
                } else if (wParam == 'F' || wParam == 'f') {
                    ToggleSearch();
                    return 0;
                } else if (wParam == 'I' || wParam == 'i') {
                    ToggleInspector();
                    return 0;
                } else if (wParam == 'S' || wParam == 's') {
                    SaveImageFile(isShift);
                    return 0;
                }
            }

            switch (wParam) {
                case VK_SPACE:
                    if (m_docType == DocumentType::Media) {
                        m_media.TogglePlayPause();
                        EnsureAnimTimer();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
                    } else if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.PageDown(600.0f);
                    } else {
                        NextPage();
                    }
                    break;
                case VK_RETURN:
                    if (m_docType == DocumentType::Unsupported) {
                        ShellExecuteW(NULL, L"open", m_currentFilePath.c_str(), NULL, NULL, SW_SHOWNORMAL);
                        HideMainWindow();
                        return 0;
                    }
                    if (m_docType == DocumentType::Binary || m_docType == DocumentType::Shortcut || m_docType == DocumentType::Certificate) {
                        m_system.ExecutePrimaryAction();
                        HideMainWindow();
                        return 0;
                    }
                    if (m_showSearch) {
                        if (isShift) PrevSearchMatch();
                        else NextSearchMatch();
                        return 0;
                    } else if (m_isCropActive) {
                        ApplyCrop();
                        return 0;
                    }
                    OpenCurrentFileInDefaultApp();
                    return 0;
                case 'C':
                    if (m_docType == DocumentType::Image && !isCtrl) {
                        ToggleCrop();
                        return 0;
                    } else if (m_docType == DocumentType::Media && !isCtrl && !m_isAudioOnly) {
                        m_media.CycleLogTransform();
                        ShowToast(m_media.GetLogTransformStatusText());
                        if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
                        return 0;
                    }
                    break;
                case VK_LEFT:
                    if (isCtrl && m_docType == DocumentType::Media) {
                        m_media.SeekSeconds(-5);
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
                        return 0;
                    }
                    // Paged documents turn pages: every reader does, and Page
                    // Up/Down already agree. Files still change with Alt+arrows.
                    if (m_docType == DocumentType::Pdf || m_docType == DocumentType::Rtf) {
                        PrevPage();
                    } else if (m_arrowKeyNavEnabled) {
                        NavigateFolder(-1);
                    }
                    return 0;
                case VK_RIGHT:
                    if (isCtrl && m_docType == DocumentType::Media) {
                        m_media.SeekSeconds(5);
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
                        return 0;
                    }
                    if (m_docType == DocumentType::Pdf || m_docType == DocumentType::Rtf) {
                        NextPage();
                    } else if (m_arrowKeyNavEnabled) {
                        NavigateFolder(1);
                    }
                    return 0;
                case VK_PRIOR: // Page Up
                    if (m_docType == DocumentType::Font && m_font.GetFaceCount() > 1) {
                        if (m_font.StepFace(-1)) InvalidateRect(m_hwnd, NULL, FALSE);
                    } else if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.PageUp(600.0f);
                    } else {
                        PrevPage();
                    }
                    break;
                case VK_NEXT: // Page Down
                    if (m_docType == DocumentType::Font && m_font.GetFaceCount() > 1) {
                        if (m_font.StepFace(1)) InvalidateRect(m_hwnd, NULL, FALSE);
                    } else if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.PageDown(600.0f);
                    } else {
                        NextPage();
                    }
                    break;
                case VK_HOME:
                    if (m_docType == DocumentType::Pdf) {
                        SetPage(0);
                    } else if (m_docType == DocumentType::Media) {
                        m_media.Seek(0.0f);
                    } else if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.ScrollToTop();
                    }
                    break;
                case VK_END:
                    if (m_docType == DocumentType::Pdf && m_totalPages > 0) {
                        SetPage(m_totalPages - 1);
                    } else if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.ScrollToBottom(600.0f);
                    }
                    break;
                case VK_BACK:
                    PrevPage();
                    break;
                case VK_UP:
                    if (m_docType == DocumentType::Media) {
                        m_media.SetVolume(m_media.GetVolume() + 5);
                    } else if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.Scroll(-48.0f, 0.0f);
                    } else {
                        PrevPage();
                    }
                    break;
                case VK_DOWN:
                    if (m_docType == DocumentType::Media) {
                        m_media.SetVolume(m_media.GetVolume() - 5);
                    } else if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.Scroll(48.0f, 0.0f);
                    } else {
                        NextPage();
                    }
                    break;
                case 'M':
                    if (m_docType == DocumentType::Media) {
                        m_media.ToggleMute();
                        if (m_hudHwnd) InvalidateRect(m_hudHwnd, NULL, FALSE);
                    }
                    break;
                case 'R':
                    Rotate(90);
                    break;
                case 'L':
                    if (m_docType == DocumentType::Media) {
                        m_isLooping = !m_isLooping;
                        SaveLoopPref();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    } else {
                        Rotate(-90);
                    }
                    break;
                case 'W':
                    if (m_docType == DocumentType::Text && !isCtrl) {
                        m_text.ToggleWordWrap();
                        ShowToast(m_text.IsWordWrap() ? L"Word wrap on" : L"Word wrap off");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    break;
                case 'T':
                    if (isCtrl && m_docType == DocumentType::Image && m_hasDetectedContentBounds) {
                        m_trimBlackBars = !m_trimBlackBars;
                        int adaptW = (int)m_imageWidth;
                        int adaptH = (int)m_imageHeight;
                        if (m_trimBlackBars) {
                            adaptW = (int)(m_contentBounds.right - m_contentBounds.left + 0.5f);
                            adaptH = (int)(m_contentBounds.bottom - m_contentBounds.top + 0.5f);
                        }
                        AdaptWindowToMedia(adaptW, adaptH);
                        FitToWindow();
                        InvalidateRect(m_hwnd, NULL, FALSE);
                    } else if (m_docType == DocumentType::Spreadsheet && !isCtrl) {
                        m_text.ToggleTableView();
                        ShowToast(m_text.IsTableView() ? L"Table view" : L"Text view");
                        InvalidateRect(m_hwnd, NULL, FALSE);
                        return 0;
                    }
                    break;
                case 'I':
                    ToggleInspector();
                    break;
                case 'S':
                    if (m_docType == DocumentType::Pdf && m_totalPages > 1 && !isCtrl) {
                        m_showSidebar = !m_showSidebar;
                        SavePdfSidebarPref();
                        UpdateLayout();
                    }
                    break;
                case 'F':
                case VK_F11:
                    if (!isCtrl) {
                        ToggleFullscreen();
                    }
                    break;
                case '0':
                    if (m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) {
                        m_text.ResetZoom();
                    } else {
                        FitToWindow();
                    }
                    break;
                case '1':
                    ResetZoom();
                    break;
                case VK_OEM_PLUS:
                case VK_ADD:
                    ZoomIn();
                    break;
                case VK_OEM_MINUS:
                case VK_SUBTRACT:
                    ZoomOut();
                    break;
                case VK_ESCAPE:
                    if (m_showSearch) {
                        ToggleSearch();
                    } else if (m_isCropActive) {
                        CancelCrop();
                    } else if (m_showInspector) {
                        ToggleInspector();
                    } else if (m_isFullscreen) {
                        ToggleFullscreen();
                    } else {
                        HideMainWindow();
                    }
                    break;
            }
            if (msg == WM_SYSKEYDOWN) {
                return DefWindowProc(m_hwnd, msg, wParam, lParam);
            }
            InvalidateRect(m_hwnd, NULL, FALSE);
            return 0;
        }

        case WM_CLOSE: {
            if (!m_keepInMemory) {
                if (m_installOnClose && m_updater.GetState() == UpdateState::Downloaded) {
                    m_installOnClose = false;
                    SaveGeneralSettings();
                    m_updater.SetRelaunchBackground(true);
                    if (m_updater.LaunchInstallerAndExit(m_hwnd)) {
                        return 0;   // helper takes over from here
                    }
                }
                // "Keep resident in background" is off: actually exit instead of
                // silently ignoring the close request forever.
                if ((m_docType == DocumentType::Text || m_docType == DocumentType::Spreadsheet) &&
                    m_text.IsModified()) {
                    m_text.SaveFile();
                }
                DestroyWindow(m_hwnd);
                return 0;
            }
            HideMainWindow();
            return 0;
        }

        case WM_QUERYENDSESSION: {
            return TRUE;
        }

        case WM_ENDSESSION: {
            if (wParam) {
                RemoveTrayIcon();
                ExplorerHook::UninstallHook();
                DestroyHudWindow();
                DestroyUpdatePopupWindow();
                ExitProcess(0);
            }
            return 0;
        }

        case WM_DESTROY: {
            timeEndPeriod(1);
            // Stop raster workers before the window handle can be reused, and drain
            // any posted payloads that will never be handled now.
            if (m_pdfRasterCtx) {
                std::lock_guard<std::mutex> lock(m_pdfRasterCtx->mutex);
                m_pdfRasterCtx->alive = false;
                m_pdfRasterCtx->hwnd = nullptr;
            }
            MSG pending;
            while (PeekMessageW(&pending, m_hwnd, WM_PDF_RASTER_DONE, WM_PDF_RASTER_DONE, PM_REMOVE)) {
                delete (PdfRasterPayload*)pending.wParam;
            }
            while (PeekMessageW(&pending, m_hwnd, WM_UPDATE_UI_RESULT, WM_UPDATE_UI_RESULT, PM_REMOVE)) {
                delete (PendingUpdateResult*)pending.wParam;
            }
            RemoveTrayIcon();
            ExplorerHook::UninstallHook();
            DestroyHudWindow();
            DestroyUpdatePopupWindow();
            PostQuitMessage(0);
            return 0;
        }
    }

    if (msg == g_wmTaskbarCreated && g_wmTaskbarCreated != 0) {
        InitTrayIcon(false);
        ExplorerHook::EnsureHookActive(m_hwnd);
        return 0;
    }

    return DefWindowProc(m_hwnd, msg, wParam, lParam);
}

void AppWindow::InitTrayIcon(bool showNotification) {
    if (m_trayIconOwned) {
        DestroyIcon(m_trayIconOwned);
        m_trayIconOwned = nullptr;
    }
    ZeroMemory(&m_nid, sizeof(m_nid));
    m_nid.cbSize = sizeof(NOTIFYICONDATAW);
    m_nid.hWnd = m_hwnd;
    m_nid.uID = 1;
    m_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | (showNotification ? NIF_INFO : 0);
    m_nid.uCallbackMessage = WM_TRAYICON;
    m_nid.hIcon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(101), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (m_nid.hIcon) {
        m_trayIconOwned = m_nid.hIcon; // only destroy handles we loaded ourselves
    } else {
        m_nid.hIcon = (HICON)GetClassLongPtrW(m_hwnd, GCLP_HICONSM);
        if (!m_nid.hIcon) m_nid.hIcon = (HICON)GetClassLongPtrW(m_hwnd, GCLP_HICON);
        if (!m_nid.hIcon) m_nid.hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(101));
    }
    wcscpy_s(m_nid.szTip, L"WinPreview (Spacebar to preview)");
    if (showNotification) {
        wcscpy_s(m_nid.szInfoTitle, L"WinPreview Ready");
        wcscpy_s(m_nid.szInfo, L"WinPreview is running in background. Select any file in File Explorer or Desktop and press Spacebar to preview!");
        m_nid.dwInfoFlags = NIIF_INFO;
    }
    if (!Shell_NotifyIconW(NIM_ADD, &m_nid)) {
        Shell_NotifyIconW(NIM_MODIFY, &m_nid);
    }
    m_hasTrayIcon = true;
}

void AppWindow::RemoveTrayIcon() {
    if (m_hasTrayIcon) {
        Shell_NotifyIconW(NIM_DELETE, &m_nid);
        m_hasTrayIcon = false;
    }
    if (m_trayIconOwned) {
        DestroyIcon(m_trayIconOwned);
        m_trayIconOwned = nullptr;
        m_nid.hIcon = nullptr;
    }
}

void AppWindow::ShowTrayNotification(const wchar_t* title, const wchar_t* msg) {
    if (!m_hasTrayIcon) return;
    m_nid.uFlags |= NIF_INFO;
    wcscpy_s(m_nid.szInfoTitle, title ? title : L"WinPreview");
    wcscpy_s(m_nid.szInfo, msg ? msg : L"");
    m_nid.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &m_nid);
}

bool AppWindow::IsAutoStartEnabled() const {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD type = 0;
        LONG res = RegQueryValueExW(hKey, L"WinPreview", NULL, &type, NULL, NULL);
        RegCloseKey(hKey);
        return (res == ERROR_SUCCESS);
    }
    return false;
}

void AppWindow::SetAutoStartEnabled(bool enable) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &hKey) == ERROR_SUCCESS) {
        if (enable) {
            WCHAR exePath[MAX_PATH] = {};
            GetModuleFileNameW(NULL, exePath, MAX_PATH);
            WCHAR cmd[MAX_PATH + 32] = {};
            swprintf_s(cmd, L"\"%s\" --background", exePath);
            RegSetValueExW(hKey, L"WinPreview", 0, REG_SZ, (const BYTE*)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(WCHAR)));
        } else {
            RegDeleteValueW(hKey, L"WinPreview");
        }
        RegCloseKey(hKey);
    }
}

} // namespace WinPreview

