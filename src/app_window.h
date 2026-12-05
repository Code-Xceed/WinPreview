#pragma once
#include "d2d_engine.h"
#include "model_engine.h"
#include "wic_decoder.h"
#include "pdf_engine.h"
#include "media_engine.h"
#include "text_engine.h"
#include "svg_engine.h"
#include "font_engine.h"
#include "rtf_engine.h"
#include "accessibility.h"
#include "html_view.h"
#include "folder_engine.h"
#include "markdown_engine.h"
#include "office_engine.h"
#include "comic_engine.h"
#include "system_engine.h"
#include "explorer_hook.h"
#include "update_engine.h"
#include <string>
#include <vector>
#include <atomic>
#include <memory>
#include <mutex>

namespace WinPreview {

// Why a recognised file has no preview. Two honest variants instead of one
// generic "unsupported" screen.
enum class UnsupportedKind {
    None = 0,
    NotSupportedYet = 1,   // WinPreview has no decoder for the container
    NeedsCodec = 2,        // a system / vendor codec is required
    PasswordProtected = 3  // the file needs a password we don't have
};

enum class DocumentType {
    None,
    Image,
    Pdf,
    Media,
    Text,
    Spreadsheet,
    Office,
    Svg,
    Font,
    Folder,
    Markdown,
    Notebook,
    Binary,
    Shortcut,
    Certificate,
    Unsupported,
    OfficeDoc,
    Comic,
    Rtf,
    Model     // 3D meshes: OBJ/STL/PLY/OFF/AMF/3DS/3MF/GLB/glTF
};

struct ThumbnailItem {
    int pageIndex = 0;
    std::wstring label;
    ID2D1Bitmap* bitmap = nullptr;
    D2D1_RECT_F rect = {};
    bool attempted = false; // a failed pdfium thumbnail must not re-rasterize every paint
};

enum IconType {
    ICON_SIDEBAR,
    ICON_CHEVRON_LEFT,
    ICON_CHEVRON_RIGHT,
    ICON_ZOOM_OUT,
    ICON_ZOOM_IN,
    ICON_ZOOM_FIT,
    ICON_ROTATE_LEFT,
    ICON_ROTATE_RIGHT,
    ICON_PLAY,
    ICON_PAUSE,
    ICON_VOLUME,
    ICON_FULLSCREEN,
    ICON_SKIP_BACK,
    ICON_SKIP_FORWARD,
    ICON_LOOP,
    ICON_FILE_PDF,
    ICON_FILE_IMAGE,
    ICON_FILE_VIDEO,
    ICON_SEARCH,
    ICON_CROP,
    ICON_INFO,
    ICON_OUTLINE,
    ICON_COPY,
    ICON_WRAP,
    ICON_TABLE,
    ICON_SAVE,
    ICON_UNDO,
    ICON_REDO,
    ICON_CUT,
    ICON_PASTE,
    ICON_SETTINGS,
    ICON_OPEN_WITH,
    ICON_MORE,
    ICON_FOLDER
};

enum ContextMenuCommand {
    IDM_CTX_UNDO = 1001,
    IDM_CTX_REDO,
    IDM_CTX_CUT,
    IDM_CTX_COPY,
    IDM_CTX_PASTE,
    IDM_CTX_SELECT_ALL,
    IDM_CTX_SAVE,
    IDM_CTX_WORD_WRAP,
    IDM_CTX_TABLE_VIEW,
    IDM_CTX_ZOOM_IN,
    IDM_CTX_ZOOM_OUT,
    IDM_CTX_ZOOM_RESET,
    IDM_CTX_ROTATE_LEFT,
    IDM_CTX_ROTATE_RIGHT,
    IDM_CTX_FULLSCREEN,
    IDM_CTX_INFO,
    IDM_CTX_SETTINGS,
    IDM_CTX_CHECK_UPDATES,
    IDM_CTX_SIMULATE_UPDATE,
    IDM_CTX_OPEN_WITH,
    IDM_CTX_REVEAL,
    IDM_CTX_COPY_PATH,
    IDM_CTX_PLAY_PAUSE,
    IDM_CTX_LOOP
};

class AppWindow {
public:
    AppWindow();
    ~AppWindow();

    bool Create(HINSTANCE hInstance, int nCmdShow, bool showTrayNotification = false);
    bool OpenFile(const std::wstring& filePath);
    void CloseCurrentPreview();
    bool SaveScreenshot(const std::wstring& outPath);
    void SetShowOverflowMenu(bool show) { m_showOverflowMenu = show; m_overflowMenuAnim = show ? 1.0f : 0.0f; }
    void SetShowInspector(bool show) { m_showInspector = show; m_inspectorAnim = show ? 1.0f : 0.0f; }
    void SetShowSettings(bool show) { m_showSettings = show; m_settingsAnim = show ? 1.0f : 0.0f; }
    void SetSettingsActiveTab(int tab) { m_settingsActiveTab = tab; }
    UpdateEngine& GetUpdater() { return m_updater; }
    void SetForceInstalled(bool force) { m_forceInstalled = force; }
    // Update helper relaunch hooks.
    void NotifyUpdateApplied();
    void NotifyRolledBack();
    void SaveBookProgress();
    void RestoreBookProgress(const std::wstring& filePath);
    void SaveBookFontSize();
    void RestoreBookFontSize();
    void NotifyUpdateFailed(const std::wstring& code);
    // Deterministic update-flow hooks used by tests/update_flow_test.ps1.
    void StartUpdateCheckForTesting();
    void DownloadUpdateForTesting();
    // Update sheet ("what's new" + consent + install-on-close).
    void SetShowUpdateSheet(bool show);
    void RenderUpdateSheet(const D2D1_RECT_F& canvasRect);
    void StartUpdateDownload();
    void SetInstallOnClose(bool enable);
    bool m_showUpdateSheet = false;
    float m_updateSheetAnim = 0.0f;
    D2D1_RECT_F m_updateSheetRect = {};
    D2D1_RECT_F m_updateSheetPrimary = {};
    D2D1_RECT_F m_updateSheetSecondary = {};
    D2D1_RECT_F m_updateSheetTertiary = {};
    D2D1_RECT_F m_updateSheetClose = {};
    D2D1_RECT_F m_updateSheetNotes = {};
    float m_updateNotesScroll = 0.0f;
    float m_updateNotesMaxScroll = 0.0f;
    bool m_installOnClose = false;
    bool m_autoDownloadUpdates = true;   // Discord-style: fetch in the background, then ask to restart
    bool m_isPortable = false;           // unpacked copy: offer the portable build, never run an installer
    UINT m_imagePageCount = 1;          // multipage TIFF pages (1 for stills)
    UINT m_imagePage = 0;
    bool LoadImagePage(UINT index);
    void UpdateImageBadge();
    bool LoadAnimation(const std::wstring& filePath);
    void ReleaseImageBitmap();

    std::vector<ID2D1Bitmap*> m_animFrames;
    std::vector<float> m_animDelays;
    size_t m_animFrame = 0;
    float m_animElapsed = 0.0f;

    bool m_forceInstalled = false;       // tests drive the installed update path from a staged build
    int m_bootAttempts = 0;              // consecutive starts without reaching a healthy state
    bool m_healthyMarked = false;
    int m_dockTier = 1;                   // 0 compact, 1 standard, 2 full
    float m_dockOverflowPx = 0.0f;         // painted dock content past the pill

    bool m_testAutoDownload = false;   // starts the download as soon as the check finds an update
    void RunMessageLoop();

    HWND GetHwnd() const { return m_hwnd; }
    bool IsCursorVisible() const { return m_cursorVisible; }
    // Test hook: writes a browser-rendered HTML page to a PNG.
    bool CaptureHtmlPreview(const std::wstring& path) { return m_html.CapturePreview(path); }
    // Headless CI hook: writes the same diagnostics the WM_APP messages expose.
    void WriteDiagnostics(const std::wstring& path);

private:
    HINSTANCE m_hInstance = nullptr;
    HWND m_hwnd = nullptr;

    D2DEngine m_d2d;
    PdfEngine m_pdf;
    MediaEngine m_media;
    TextEngine m_text;
    SvgEngine m_svg;
    FontEngine m_font;
    Accessibility m_a11y;
    HtmlView m_html;
    D2D1_RECT_F m_htmlBounds = {};
    bool m_imageDecodeFailed = false;
    bool m_imageDecodeMissingCodec = false;
    RtfEngine m_rtf;
    FolderEngine m_folder;
    MarkdownEngine m_md;
    OfficeEngine m_office;
    ComicEngine m_comic;
    SystemEngine m_system;

    // Current State
    DocumentType m_docType = DocumentType::None;
    std::wstring m_currentFilePath;
    std::wstring m_fileName;
    std::wstring m_fileInfoText;
    std::wstring m_formatBadgeText;
    int m_keyboardFocusId = 0;
    LRESULT m_leftDownCount = 0;
    bool m_dockWasVisibleOnMouseDown = false;
    bool m_guiRevealedByMouseMove = false;
    bool m_guiRevealedByMouseOnDown = false;
    int m_lastToggleOutcome = 0;
    float m_lastToggleAgeMs = 0.0f;
    ULONGLONG m_lastChromeToggleTick = 0;
    // Transient chrome (tooltips) lives in its own layered window so it is
    // never hidden by the video/WebView child windows.
    HWND m_tipHwnd = nullptr;
    ID2D1Factory* m_tipFactory = nullptr;
    std::wstring m_tipText;
    POINT m_tipAnchor = {};
    bool m_tipAbove = false;
    bool m_tipVisible = false;
    bool m_menuClipActive = false;
    D2D1_RECT_F m_menuClipRect = {};
    RECT m_menuClipChildRect = {};   // guarded child placement when clipped
    HWND m_menuClipVideo = nullptr;  // surfaces that actually carry a hole
    HWND m_menuClipWeb = nullptr;
    // 3D preview: geometry, orbit camera and the cached rasterised frame.
    ModelEngine m_model;
    ModelCamera m_modelCam;
    ID2D1Bitmap* m_modelBitmap = nullptr;
    int m_modelBitmapW = 0;
    int m_modelBitmapH = 0;
    bool m_modelDirty = true;
    bool m_modelDragging = false;
    bool m_modelPanning = false;
    POINT m_modelDragLast = {};
    ULONGLONG m_modelLastInteraction = 0;
    bool m_modelWireframe = false;
    bool m_modelSmooth = true;
    bool m_modelGrid = true;
    bool m_modelStudio = true;
    bool m_modelAutoRotate = false;
    float m_modelAutoRotateSpeed = 12.0f;
    HWND m_videoInputHwnd = nullptr;
    LRESULT m_videoClickCount = 0;
    bool m_isAudioOnly = false;

    // Image document
    ID2D1Bitmap* m_imageBitmap = nullptr;
    UINT m_imageWidth = 0;
    UINT m_imageHeight = 0;
    D2D1_RECT_F m_contentBounds = {};
    bool m_hasDetectedContentBounds = false;
    bool m_trimBlackBars = true;
    bool m_flipH = false;
    bool m_flipV = false;
    ImageMetadata m_imageMeta = {};

    // Office / Presentation Slide document
    ID2D1Bitmap* m_officeBitmap = nullptr;
    UINT m_officeWidth = 0;
    UINT m_officeHeight = 0;

    // Audio Rich UI & Animation
    ID2D1Bitmap* m_audioAlbumArt = nullptr;
    ID2D1BitmapBrush* m_audioAlbumBrush = nullptr;
    float m_audioDiscAngle = 0.0f;
    float m_audioAnimTime = 0.0f;
    float m_audioVisualizerBars[64] = {};
    float m_audioVisualizerBottom[64] = {};
    std::wstring m_audioArtist;
    std::wstring m_audioAlbum;
    D2D1_RECT_F m_audioArtworkRect = {};
    D2D1_RECT_F m_audioWaveformRect = {};
    bool m_isWaveformSeeking = false;
    float m_audioVinylSlide = 0.0f;
    float m_audioHoverFrac = -1.0f;

    // Text & Spreadsheet UI
    D2D1_RECT_F m_btnSaveTextRect = {};
    D2D1_RECT_F m_btnUndoRect = {};
    D2D1_RECT_F m_btnRedoRect = {};
    D2D1_RECT_F m_btnCutTextRect = {};
    D2D1_RECT_F m_btnCopyTextRect = {};
    D2D1_RECT_F m_btnPasteTextRect = {};
    D2D1_RECT_F m_btnWrapTextRect = {};
    D2D1_RECT_F m_btnTableViewRect = {};
    float m_toastOpacity = 0.0f;
    std::wstring m_toastMessage;
    ULONGLONG m_toastStartTime = 0;
    void ShowToast(const std::wstring& msg);
    void RenderToast(const D2D1_RECT_F& rect);
    void UpdateWindowTitle();
    // Accessibility (MSAA document provider) + keyboard focus for the dock.
    void RefreshAccessibility();
    void SyncAccessibilityValue();
    std::vector<int> VisibleDockButtons() const;
    void CycleDockFocus(bool backwards);
    void ActivateFocusedDockButton();
    bool LoadModel(const std::wstring& path);
    void RenderModel(const D2D1_RECT_F& rect);
    void RenderModelFrame(int pixelW, int pixelH, bool interactive);
    void ResetModelView();
    void InvalidateModelFrame();
    void CloseModel();
    void LayoutHtmlView();
    void UpdateTooltipOverlay();
    void DestroyTooltipOverlay();
    static LRESULT CALLBACK TipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    // Chrome show/hide from a canvas click, based on what is actually on screen.
    void HandleCanvasChromeClick();
    void EnsureVideoInputOverlay();
    void PositionVideoInputOverlay(int x, int y, int width, int height);
    static LRESULT CALLBACK VideoInputWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void SaveCurrentTextFile();
    void SyncSpaceSuppression();

    // In-App Auto-Update System
    UpdateEngine m_updater;
    D2D1_RECT_F m_updateBannerRect = {};
    D2D1_RECT_F m_updateActionBtnRect = {};
    D2D1_RECT_F m_updateDismissBtnRect = {};
    bool m_updateActionBtnHover = false;
    bool m_updateDismissBtnHover = false;

    // Persisted UI preferences (same registry key as the update throttle).
    static const wchar_t* REG_VAL_UI_LOOP;          // media loop toggle
    static const wchar_t* REG_VAL_UI_PDF_SIDEBAR;   // PDF sidebar shown on open
    void LoadPersistedUiState();
    void SaveLoopPref();
    void SavePdfSidebarPref();
    void SaveGeneralSettings();
    static const UINT UPDATE_CHECK_INTERVAL_MS = 2 * 60 * 60 * 1000; // 2 hours
    static const wchar_t* REG_VAL_LAST_UPDATE_CHECK;
    static const wchar_t* REG_VAL_DISMISSED_UPDATE;
    void RegWriteUpdateCheckTick();
    void RenderUpdateBanner(const D2D1_RECT_F& rect);
    void CheckForUpdates(bool isUserInitiated);
    void DismissUpdateNag();
    bool ShouldAutoCheckForUpdates();

    // Update-engine results are marshaled to the UI thread with these messages.
    // The engine's callbacks run on its worker thread and must never touch UI state.
    static const UINT WM_UPDATE_UI_RESULT  = WM_USER + 556;
    static const UINT WM_UPDATE_DL_PROGRESS = WM_USER + 557;
    static const UINT WM_UPDATE_DL_DONE    = WM_USER + 558;
    struct PendingUpdateResult {
        bool userInitiated = false;
        bool available = false;
        bool failed = false;
        std::wstring message;
    };

    // PDF document
    int m_currentPage = 0;
    int m_totalPages = 0;
    ID2D1Bitmap* m_pdfPageBitmap = nullptr;
    float m_pdfPageWidth = 0.0f;
    float m_pdfPageHeight = 0.0f;

    // Background rasterization: pdfium renders into CPU memory on a worker
    // thread; only the cheap CreateBitmap hop happens on the UI thread, so page
    // flips and zoom re-rasterization never block input.
    static const UINT TIMER_PDF_RASTER    = 7003;
    static const UINT TIMER_SEARCH_DEBOUNCE = 7004;
    static const UINT TIMER_BOOT_HEALTHY   = 7005;
    static const UINT WM_PDF_RASTER_DONE  = WM_USER + 559;
    struct PdfRasterPayload {
        unsigned int gen = 0;
        int page = -1;
        float sampleScale = 1.0f;  // device-pixel scale this bitmap was rendered at
        float pageWidth = 0.0f;
        float pageHeight = 0.0f;
        int width = 0;
        int height = 0;
        int stride = 0;
        bool ok = false;
        std::vector<unsigned char> pixels;
    };
    float m_pdfRasterScale = 0.0f;       // sample scale of the bitmap currently on-screen
    unsigned int m_pdfRasterGen = 0;     // bump to cancel stale renders
    int m_pdfRasterPendingPage = -1;     // debounced request
    float m_pdfRasterPendingScale = 1.0f;

    // Shared lifetime token for detached raster workers. The worker only holds
    // this object (never `this`), so window/app teardown can serialize against an
    // in-flight render instead of racing a freed PdfEngine.
    struct PdfRasterContext {
        std::mutex mutex;
        PdfEngine* engine = nullptr;
        HWND hwnd = nullptr;
        bool alive = true;
        std::atomic<unsigned int> requestedGen{ 0 }; // newest requested raster
    };
    std::shared_ptr<PdfRasterContext> m_pdfRasterCtx;

    void RequestPdfRaster(int page, float sampleScale, UINT delayMs = 0);
    void RenderPdfPageAsync(int page, float sampleScale);
    void EnsurePdfSharpness();

    // Viewport transform
    float m_zoom = 1.0f;
    float m_targetZoom = 1.0f;
    bool m_isFitMode = true; // true while "Fit to Window" is the active view state
    bool m_modalDialogOpen = false; // native file dialog owns focus; never auto-hide
    bool m_guiVisibleOnMouseDown = false; // click-to-toggle must use pre-click state
    ULONGLONG m_guiRevealedAt = 0;        // suppress immediate hide after movement reveals chrome
    float m_lastDownDipX = 0.0f;     // diagnostic: last WM_LBUTTONDOWN in DIP
    float m_lastDownDipY = 0.0f;
    float m_panX = 0.0f;
    float m_panY = 0.0f;
    float m_targetPanX = 0.0f;
    float m_targetPanY = 0.0f;
    float m_dragVelX = 0.0f;
    float m_dragVelY = 0.0f;
    bool m_isMomentumActive = false;
    int m_rotation = 0; // 0, 90, 180, 270
    float m_dpiScale = 1.0f;

    // Sidebar & Layout
    bool m_showSidebar = true;
    bool m_hasPdfSidebarPref = false; // false until the user explicitly toggles it
    bool m_pdfSidebarPref = true;
    int m_sidebarTab = 0; // 0: Thumbnails, 1: Outline
    float m_sidebarWidth = 220.0f;
    bool m_sidebarAutoCollapsed = false; // transient narrow-window collapse (not persisted)
    float m_sidebarScrollY = 0.0f;
    float m_targetSidebarScrollY = 0.0f;
    float m_outlineScrollY = 0.0f;
    float m_targetOutlineScrollY = 0.0f;
    std::vector<ThumbnailItem> m_thumbnails;
    std::vector<PdfOutlineItem> m_outline;

    // Text Selection (PDF)
    int m_selStartIndex = -1;
    int m_selEndIndex = -1;
    bool m_isSelectingText = false;
    void CopySelectedText();

    // In-Document Search (Ctrl+F)
    bool m_showSearch = false;
    float m_searchAnim = 0.0f;
    std::wstring m_searchQuery;
    std::vector<PdfSearchMatch> m_searchMatches;
    int m_currentMatchIndex = -1;
    D2D1_RECT_F m_searchBarRect = {};
    D2D1_RECT_F m_searchPrevBtn = {};
    D2D1_RECT_F m_searchNextBtn = {};
    D2D1_RECT_F m_searchCloseBtn = {};
    void ToggleSearch();
    void ExecuteSearch();
    void NextSearchMatch();
    void PrevSearchMatch();

    // Image Crop & Manipulation
    bool m_isCropActive = false;
    D2D1_RECT_F m_cropRect = {}; // Image coordinate space
    int m_cropDragHandle = 0;    // 0: none, 1: LT, 2: RT, 3: RB, 4: LB, 5: body
    D2D1_POINT_2F m_lastCropMouse = {};
    void ToggleCrop();
    void ApplyCrop();
    void CancelCrop();
    void SaveImageFile(bool promptSaveAs);

    // Inspector HUD (Ctrl+I)
    bool m_showInspector = false;
    float m_inspectorAnim = 0.0f;
    D2D1_RECT_F m_inspectorRect = {};
    D2D1_RECT_F m_inspectorCloseRect = {};
    D2D1_RECT_F m_inspectorCopyRect = {};
    void ToggleInspector();
    void CopyInspectorMetadata();

    // Preferences & Keybind Settings Modal (Ctrl+,)
    bool m_showSettings = false;
    float m_settingsAnim = 0.0f;
    bool m_isRecordingKeybind = false;
    int m_settingsActiveTab = 0; // 0 = General, 1 = Hotkeys, 2 = Viewer & Media, 3 = About

    // Configurable Settings Variables
    bool m_closeOnFocusLoss = false;
    bool m_keepInMemory = true;
    bool m_autoCheckUpdates = true;
    bool m_arrowKeyNavEnabled = true;
    bool m_loopFolderNav = true;
    bool m_autoPlayMedia = true;
    bool m_autoDetectLog = true;
    bool m_showFormatBadge = true;
    bool m_rememberWindowSize = false;
    bool m_cleanShowcaseMode = true;
    bool m_guiVisible = false;
    D2D1_POINT_2F m_mouseDownPos = {};
    bool m_hasDraggedDistance = false;

    // Settings Modal Hit Rectangles
    D2D1_RECT_F m_settingsModalRect = {};
    D2D1_RECT_F m_settingsCloseBtn = {};
    D2D1_RECT_F m_settingsRecordBtn = {};
    D2D1_RECT_F m_settingsResetBtn = {};
    D2D1_RECT_F m_settingsDoneBtn = {};
    D2D1_RECT_F m_settingsAutostartBtn = {};
    D2D1_RECT_F m_settingsPresetRects[5] = {};
    D2D1_RECT_F m_settingsTabRects[4] = {};
    D2D1_RECT_F m_settingsToggleFocusLossRect = {};
    D2D1_RECT_F m_settingsToggleKeepMemoryRect = {};
    D2D1_RECT_F m_settingsToggleUpdateCheckRect = {};
    D2D1_RECT_F m_settingsToggleAutoDownloadRect = {};
    D2D1_RECT_F m_settingsToggleInstallOnCloseRect = {};
    D2D1_RECT_F m_settingsToggleArrowNavRect = {};
    D2D1_RECT_F m_settingsToggleLoopFolderRect = {};
    D2D1_RECT_F m_settingsToggleAutoplayRect = {};
    D2D1_RECT_F m_settingsToggleLoopMediaRect = {};
    D2D1_RECT_F m_settingsToggleLogDetectRect = {};
    D2D1_RECT_F m_settingsToggleFormatBadgeRect = {};
    D2D1_RECT_F m_settingsToggleRememberSizeRect = {};
    D2D1_RECT_F m_settingsToggleCleanShowcaseRect = {};
    D2D1_RECT_F m_settingsAboutUpdateBtn = {};
    D2D1_RECT_F m_settingsAboutGithubBtn = {};
    D2D1_RECT_F m_emptyStateKeybindBtn = {};

    void ToggleSettings();
    void RenderSettingsModal(const D2D1_RECT_F& canvasRect);
    void DrawToggleSwitch(const D2D1_RECT_F& rect, bool isOn, int buttonId);
    void TogglePreviewFromHook();
    DWORD m_lastHookToggleTime = 0;
    DWORD m_lastHideTime = 0;

    // Unsupported File Inspector state
    std::wstring m_unsupportedTypeName;
    UnsupportedKind m_unsupportedKind = UnsupportedKind::None;
    std::wstring m_unsupportedDetail;
    std::wstring m_unsupportedSizeStr;
    std::wstring m_unsupportedDateStr;
    std::wstring m_unsupportedHexDump;
    ID2D1Bitmap* m_unsupportedIconBitmap = nullptr;
    ID2D1Bitmap* m_appLogoBitmap = nullptr;
    D2D1_RECT_F m_unsupportedOpenBtnRect = {};
    D2D1_RECT_F m_unsupportedRevealBtnRect = {};
    D2D1_RECT_F m_unsupportedCopyBtnRect = {};
    void RenderUnsupportedState(const D2D1_RECT_F& rect);
    void LoadUnsupportedFileInfo(const std::wstring& filePath);

    // Mouse Interaction
    bool m_isDragging = false;
    D2D1_POINT_2F m_lastMousePos = {};
    bool m_isScrubbing = false;
    bool m_isVolDragging = false;
    bool m_isFullscreen = false;
    bool m_isLooping = false;
    bool m_wasEnded = false;
    bool m_cursorVisible = true;
    bool m_isMouseTracking = false;
    POINT m_lastGlobalMousePos = {};
    POINT m_lastActiveMousePos = { -9999, -9999 };
    ULONGLONG m_lastTimerTick = 0;
    RECT m_preFullscreenRect = {};
    LONG m_preFullscreenStyle = 0;

    // Top Floating Dock & Toolbar buttons hitboxes
    D2D1_RECT_F m_topDockRect = {};
    D2D1_RECT_F m_btnSidebarRect = {};
    D2D1_RECT_F m_btnPrevPageRect = {};
    D2D1_RECT_F m_btnNextPageRect = {};
    D2D1_RECT_F m_btnZoomOutRect = {};
    D2D1_RECT_F m_btnZoomResetRect = {};
    D2D1_RECT_F m_btnZoomInRect = {};
    D2D1_RECT_F m_btnZoomFitRect = {};
    D2D1_RECT_F m_btnRotateLeftRect = {};
    D2D1_RECT_F m_btnRotateRightRect = {};
    D2D1_RECT_F m_btnToolbarPlayPauseRect = {};
    D2D1_RECT_F m_btnLoopRect = {};
    D2D1_RECT_F m_btnToolbarMuteRect = {};
    D2D1_RECT_F m_btnToolbarFsRect = {};
    D2D1_RECT_F m_btnSearchRect = {};
    D2D1_RECT_F m_btnCropRect = {};
    D2D1_RECT_F m_btnInfoRect = {};
    D2D1_RECT_F m_btnOpenWithRect = {};
    D2D1_RECT_F m_btnSettingsRect = {};
    D2D1_RECT_F m_btnOverflowRect = {};
    D2D1_RECT_F m_overflowMenuRect = {};
    bool m_showOverflowMenu = false;
    float m_overflowMenuAnim = 0.0f;
    int m_overflowHoveredIndex = -1;
    float m_overflowScrollY = 0.0f;
    float m_targetOverflowScrollY = 0.0f;
    float m_overflowTotalH = 0.0f;
    D2D1_RECT_F m_tabThumbsRect = {};
    D2D1_RECT_F m_tabOutlineRect = {};
    std::wstring m_openWithAppName;
    mutable std::wstring m_openWithTooltip;

    // Media HUD Window (Owned Layered Floating Window)
    HWND m_hudHwnd = nullptr;
    ID2D1HwndRenderTarget* m_hudRenderTarget = nullptr;
    ID2D1SolidColorBrush* m_hudBrushBg = nullptr;
    ID2D1SolidColorBrush* m_hudBrushBorder = nullptr;
    ID2D1SolidColorBrush* m_hudBrushText = nullptr;
    ID2D1SolidColorBrush* m_hudBrushTextMuted = nullptr;
    ID2D1SolidColorBrush* m_hudBrushAccent = nullptr;
    ID2D1SolidColorBrush* m_hudBrushAccentGlow = nullptr;
    ID2D1SolidColorBrush* m_hudBrushHover = nullptr;
    ID2D1SolidColorBrush* m_hudBrushActive = nullptr;
    ID2D1SolidColorBrush* m_hudBrushTrack = nullptr;
    ID2D1SolidColorBrush* m_hudBrushTooltipBg = nullptr;
    ID2D1SolidColorBrush* m_hudBrushTooltipBorder = nullptr;

    // Top-Right Minimal Update Popup Overlay (Guaranteed on top of all media)
    HWND m_updateHwnd = nullptr;
    ID2D1HwndRenderTarget* m_updateRenderTarget = nullptr;
    ID2D1SolidColorBrush* m_updateBrushBg = nullptr;
    ID2D1SolidColorBrush* m_updateBrushBorder = nullptr;
    ID2D1SolidColorBrush* m_updateBrushText = nullptr;
    ID2D1SolidColorBrush* m_updateBrushTextMuted = nullptr;
    ID2D1SolidColorBrush* m_updateBrushBtn = nullptr;
    ID2D1SolidColorBrush* m_updateBrushBtnHover = nullptr;
    ID2D1SolidColorBrush* m_updateBrushDot = nullptr;
    ID2D1SolidColorBrush* m_updateBrushTrack = nullptr;

    D2D1_RECT_F m_updateBtnRect = {};
    D2D1_RECT_F m_updateCloseBtnRect = {};
    bool m_updateBtnHover = false;
    bool m_updateCloseHover = false;

    bool CreateUpdatePopupWindow();
    void DestroyUpdatePopupWindow();
    void UpdatePopupPosition();
    void ShowUpdatePopup();
    void HideUpdatePopup();
    void RenderUpdatePopup();
    static LRESULT CALLBACK UpdatePopupWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);






    float m_hudOpacity = 0.0f;
    float m_hudTargetOpacity = 0.0f;
    float m_dockOpacity = 0.0f;
    float m_dockTargetOpacity = 0.0f;
    ID2D1Layer* m_dockLayer = nullptr;
    ID2D1Layer* m_inspectorLayer = nullptr;
    ID2D1Layer* m_searchLayer = nullptr;
    ID2D1Layer* m_overflowMenuLayer = nullptr;
    ID2D1Layer* m_settingsLayer = nullptr;
    int m_inactivityMs = 0;

    // HUD buttons hitboxes (local coordinates in HUD)
    D2D1_RECT_F m_hudBtnPlayPause = {};
    D2D1_RECT_F m_hudBtnSkipBack = {};
    D2D1_RECT_F m_hudBtnSkipForward = {};
    D2D1_RECT_F m_hudScrubber = {};
    D2D1_RECT_F m_hudBtnLoop = {};
    D2D1_RECT_F m_hudBtnLog = {};
    D2D1_RECT_F m_hudBtnMute = {};
    D2D1_RECT_F m_hudVolSlider = {};
    D2D1_RECT_F m_hudBtnFullscreen = {};
    D2D1_RECT_F m_hudBtnMore = {};
    D2D1_POINT_2F m_hudMousePos = {};
    bool m_isHudMouseTracking = false;

    // UI hover & pressed state
    int m_hoveredButtonId = 0;
    int m_pressedButtonId = 0;
    int m_hudHoveredButtonId = 0;
    int m_hudPressedButtonId = 0;
    int m_hoveredThumbnailIndex = -1;

    // Tooltip state
    int m_hoverTimeMs = 0;
    float m_tooltipAlpha = 0.0f;
    const WCHAR* GetButtonTooltip(int buttonId) const;
    D2D1_RECT_F GetButtonRect(int buttonId) const;

    // Rendering methods
    void Render(HDC outHdc = nullptr);
    void RenderToolbar(const D2D1_RECT_F& rect);
    void RenderSidebar(const D2D1_RECT_F& rect);
    void RenderCanvas(const D2D1_RECT_F& rect);
    void RenderEmptyState(const D2D1_RECT_F& rect);
    void RenderSearchBar(const D2D1_RECT_F& canvasRect);
    void RenderCropOverlay(const D2D1_RECT_F& canvasRect);
    void RenderInspector(const D2D1_RECT_F& canvasRect);
    void DrawIconButton(const D2D1_RECT_F& rect, IconType icon, int buttonId, bool enabled = true);
    void DrawTextButton(const D2D1_RECT_F& rect, const WCHAR* label, int buttonId, bool enabled = true);

    // Overflow Menu for Responsive Compact Toolbars
    struct OverflowMenuItem {
        int id = 0;
        IconType icon = ICON_MORE;
        std::wstring label;
        std::wstring shortcut;
        bool isDivider = false;
        bool isChecked = false;
        bool isEnabled = true;
    };
    // Themed menu state: items are snapshotted when it opens, so the menu stays
    // consistent while the document state changes underneath it.
    std::vector<OverflowMenuItem> m_menuItems;
    D2D1_RECT_F m_menuAnchor = {};
    bool m_menuAbove = false;
    bool m_menuContext = false;
    std::vector<OverflowMenuItem> GetCurrentOverflowItems() const;
    std::vector<OverflowMenuItem> GetHudMoreItems() const;
    std::vector<OverflowMenuItem> GetContextMenuItems() const;
    void OpenThemedMenu(std::vector<OverflowMenuItem> items, const D2D1_RECT_F& anchor,
                        bool above, bool context);
    void CloseThemedMenu();
    // Child windows (VLC's surface, WebView2) always paint above the
    // parent's Direct2D canvas. While a menu is open we clip a hole in
    // them instead of hiding them, so playing media keeps playing.
    void UpdateMenuChildClip();
    void ClearMenuChildClip();
    void ExecuteContextCommand(int commandId);
    void RenderOverflowMenu(const D2D1_RECT_F& canvasRect);
    void DrawMenuIcon(float cx, float cy, float size, IconType icon, ID2D1Brush* brush);
    int GetOverflowItemIndexAt(const D2D1_POINT_2F& pt) const;
    void HandleOverflowMenuClick(const D2D1_POINT_2F& pt);
    void ExecuteOverflowCommand(int buttonId);

    // Media HUD & UI wake methods
    bool CreateHudWindow();
    void DestroyHudWindow();
    void UpdateHudPosition();
    void RenderHud();
    void DrawHudIconButton(const D2D1_RECT_F& rect, IconType icon, int buttonId, bool enabled = true);
    void SetCursorVisibility(bool visible);
    void WakeAllUiAndCursor(const char* reason = "unknown");
    // Diagnostics: prove which input wakes the idle timer (used by ui_flow_test).
    int m_wakeCount = 0;
    int m_wakeCode = 0;
    ULONGLONG m_lastWakeTick = 0;
    int m_activateCount = 0;
    int m_contextMenuCount = 0;
    float m_lastHudDipX = 0.0f;
    float m_lastHudDipY = 0.0f;
    void WakeHudAndCursor() { WakeAllUiAndCursor("WakeHud"); }
    void ToggleGuiVisibility();
    void SetGuiVisibility(bool visible);
    bool IsGuiVisible() const { return m_guiVisible; }


    // Layout updates
    void UpdateLayout();
    void FitToWindow();
    void ZoomIn();
    void ZoomOut();
    void ResetZoom();
    void NextPage();
    void PrevPage();
    void SetPage(int page);
    void Rotate(int angleDelta);
    void ToggleFullscreen();
    void ShowContextMenu(int screenX, int screenY);
    void NavigateFolder(int delta);
    void OpenCurrentFileInDefaultApp();
    void AdaptWindowToMedia(int mediaW, int mediaH);
    void HideMainWindow();

    bool m_hasAdaptedVideoWindow = false;
    int m_videoWidth = 0;
    int m_videoHeight = 0;

    // Thumbnails & Outline
    void LoadThumbnails();
    void ClearThumbnails();
    void LoadOutline();

    // Coordinate and DPI conversion
    inline D2D1_POINT_2F ClientToDip(POINT pt) const {
        float scale = (m_dpiScale > 0.05f) ? m_dpiScale : 1.0f;
        return D2D1::Point2F((float)pt.x / scale, (float)pt.y / scale);
    }
    inline D2D1_POINT_2F ClientToDip(int x, int y) const {
        float scale = (m_dpiScale > 0.05f) ? m_dpiScale : 1.0f;
        return D2D1::Point2F((float)x / scale, (float)y / scale);
    }
    inline float DipToPx(float dip) const {
        float scale = (m_dpiScale > 0.05f) ? m_dpiScale : 1.0f;
        return dip * scale;
    }
    inline float PxToDip(int px) const {
        float scale = (m_dpiScale > 0.05f) ? m_dpiScale : 1.0f;
        return (float)px / scale;
    }
    D2D1_SIZE_F GetClientSizeDip() const;
    D2D1_RECT_F GetCanvasRectDip() const;
    POINT WindowToCanvas(const POINT& pt, const D2D1_RECT_F& canvasRect);
    D2D1_POINT_2F CanvasToPageCoords(float canvasX, float canvasY, const D2D1_RECT_F& canvasRect);

    // System Tray & Background Residency

    // Idle animation timer management: the 30ms render-pump timer is parked (killed)
    // whenever nothing is animating, and re-armed by any input that can start an
    // animation. Zero wakeups while a static document sits on screen.
    bool m_animTimerRunning = false;
    void EnsureAnimTimer();
    void MaybeSleepAnimTimer(bool animationsActive);
    static const UINT TIMER_EXPLORER_NAV = 7001;
    static const UINT TIMER_PERIODIC_UPDATE = 7002;
    static const UINT WM_TRAYICON = WM_USER + 200;
    static const UINT IDM_TRAY_OPEN = 2001;
    static const UINT IDM_TRAY_AUTOSTART = 2002;
    static const UINT IDM_TRAY_EXIT = 2003;
    static const UINT IDM_TRAY_SETTINGS = 2004;
    static const UINT IDM_TRAY_CHECK_UPDATES = 2005;

    void InitTrayIcon(bool showNotification = false);
    void RemoveTrayIcon();
    void ShowTrayNotification(const wchar_t* title, const wchar_t* msg);
    bool IsAutoStartEnabled() const;
    void SetAutoStartEnabled(bool enable);

    NOTIFYICONDATAW m_nid = {};
    bool m_hasTrayIcon = false;
    HICON m_trayIconOwned = nullptr; // handle from LoadImage (must be DestroyIcon'd)
    HICON m_hIconBig = NULL;
    HICON m_hIconSmall = NULL;

    // Message handlers
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    static LRESULT CALLBACK HudWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleHudMessage(UINT msg, WPARAM wParam, LPARAM lParam);

};

} // namespace WinPreview
