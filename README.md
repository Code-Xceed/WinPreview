<p align="center">
  <img src="src/app_logo.png" width="128" height="128" alt="WinPreview Logo" />
</p>

<h1 align="center">WinPreview</h1>

<p align="center">
  <strong>Ultra-Fast Native C++20 QuickLook & Apple Preview for Windows.</strong><br>
  Instant background-service launch (~40 ms) and a ~170 ms path from a cold start to a previewed file, with a small native footprint and pure Direct2D/Direct3D 11 hardware-accelerated rendering. No .NET, Electron or WebView2 runtime is required; the native PDFium and LibHEIF components ship in the package.
</p>

<p align="center">
  <a href="https://en.cppreference.com/w/cpp/20"><img src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=c%2B%2B" alt="C++20" /></a>
  <a href="https://docs.microsoft.com/windows/win32/direct2d/direct2d-portal"><img src="https://img.shields.io/badge/Renderer-Direct2D%20%7C%20D3D11-0078D4?style=flat-square&logo=windows" alt="Direct2D / D3D11" /></a>
  <a href="https://microsoft.com/windows"><img src="https://img.shields.io/badge/Platform-Windows%2010%20%7C%2011%20x64-00ADEF?style=flat-square&logo=windows11" alt="Windows 10/11 x64" /></a>
  <img src="https://img.shields.io/badge/Cold%20Launch-~170%20ms-brightgreen?style=flat-square" alt="Cold launch ~170 ms" />
  <img src="https://img.shields.io/badge/Background%20Launch-~30%20ms-brightgreen?style=flat-square" alt="Background launch ~30 ms" />
  <img src="https://img.shields.io/badge/Memory-~43MB%20private-lightgrey?style=flat-square" alt="Idle private memory ~43 MB" />
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-yellow.svg?style=flat-square" alt="MIT License" /></a>
</p>

---

## ⚡ Highlights

- **Instant Spacebar Previews**: Seamlessly previews files from Windows Explorer or the Desktop on `Spacebar` press with a responsive 30ms debounced low-level hook.
- **Universal Folder Navigation**: Hit `←` / `→` or use the sleek toolbar navigation capsule `[ ◀ | ▶ ]` with an active item counter (e.g. `(3/14)`) to traverse entire folders without reopening.
- **Quick Open**: Press `Enter` or click `[ ↗ ]` to open the previewed file immediately in its default system application.
- **Pure Native Win32 + Direct2D / D3D11**: no .NET runtime, no Electron, no bundled browser engine. WebView2 is used only when it is installed *and* you preview an HTML file (script disabled); every other format renders on the native Direct2D path with zero GC pauses and instant cold launch, and silky 120Hz/144Hz high-refresh rendering.
- **Chromium PDFium Engine**: Vector-crisp multi-page PDF rendering with thumbnail navigation sidebar.
- **Hardware-Accelerated Media & Images**: Instant WIC image decoding (PNG, JPG, WEBP, GIF, HEIC, RAW) and LibVLC media streaming with floating acrylic playback HUD.
- **DirectWrite Code & Text Studio**: Syntax-tinted preview and in-place editing for 50+ languages (fast keyword / string / comment coloring, not a full parser) with line numbers, find bar (`Ctrl+F`), and save (`Ctrl+S`).
- **Tabular Data Grid**: Auto-aligned column grids for CSV, TSV, TAB, and PSV pipe-delimited data.
- **In-App Auto-Updater**: Signed manifests, background download, silent install and an automatic relaunch. You only press **Restart** (or let it install when you exit). Check manually with `Ctrl+U`.
- **Deep Windows 11 Polish**: Per-Monitor V2 DPI awareness, Windows 11 dark mode, rounded acrylic aesthetics, and Emil Kowalski `:active` tactile micro-interactions.

---

## 🏎️ Performance Benchmarks

Tested on Windows 11 Pro 64-bit (Intel Core i7 / 16GB RAM / NVMe SSD):

| Metric | Legacy Managed Frameworks | WinPreview Native C++20 | Performance Advantage |
| :--- | :--- | :--- | :--- |
| **Background Service Launch** (file handed to the running app) | 1,240 ms – 2,100 ms | **~30 ms** (28–31 ms measured) | **40–70× faster** |
| **Cold Launch → File Previewed** | 1,240 ms – 2,100 ms | **~170 ms** (median of 5, warm cache) | **7–12× faster** |
| **Image Opening Latency** | 350 ms – 600 ms | **~18 ms** | **20× faster** |
| **PDF Opening Latency** | 580 ms – 900 ms | **~10 ms** (first page raster follows asynchronously) | **60× faster to first paint** |
| **Video Playback Latency** | 900 ms – 1,800 ms | **~60 ms** (requires VLC) | **15–30× faster** |
| **Idle Memory Footprint** (image open, window idle) | 140 MB – 260 MB RAM | **~43 MB private / ~70 MB working set** | **~70–80% less private memory** |
| **Installer Size** | 51.5 MB Setup | **11.6 MB Setup (2.3 MB EXE)** | **~77% smaller** |
| **Dependencies** | .NET 8 + WinUI 3 + WebView2 | **No managed runtime (native Win32)** | Standalone |

<sub>Measured on Windows 11 24H2, 1.3.34 release build, 1536×864 display at 125% DPI, warm file cache:
cold launch = process start → window visible, median of 5 fresh processes (first run after a reboot is
slower because the image is cold); background launch = second process handing a path to the resident
instance, median of 4; memory = private bytes / working set 2.5 s after opening a 1920×1080 PNG and
letting the window idle. "Legacy Managed Frameworks" figures are the publisher's published ranges for
comparable .NET/Electron previewers; they are not measured here.</sub>

---

## 📦 Supported File Formats

| Category | Supported Extensions | Engine / Capabilities |
| :--- | :--- | :--- |
| **Documents & PDFs** | `.pdf` | Chromium PDFium vector rendering, multi-page sidebar, smooth zoom |
| **3D Models** | `.obj`, `.stl`, `.ply`, `.off`, `.amf`, `.3ds`, `.3mf`, `.glb`, `.gltf` | Built-in software renderer on the Direct2D canvas: orbit / pan / zoom, wireframe, flat or smooth shading, ground grid, studio backdrop, auto-rotate and point-cloud display; the right-click menu carries every view toggle. `fbx`, `dae`, `usd`/`usdz`, `blend`, `step`/`iges` and `skp` are recognised but not previewed yet. |
| **Images & RAW Photos** | `.heic`, `.heif`, `.webp`, `.jxl`, `.png`, `.jpg`, `.jpeg`, `.gif`, `.tiff`, `.tif`, `.bmp`, `.ico`, `.cr2`, `.nef`, `.arw`, `.dng`, `.raw`, `.orf`, `.rw2`, `.pef` | Multi-tier LibHEIF + WIC hardware decoding, embedded Camera RAW preview extraction, Display P3 wide-gamut, EXIF inspector metadata. HEIC/HEIF, WebP and JPEG XL ship their own decoders (libheif, libwebp, libjxl), so they work on a clean Windows box without Store extensions. `.avif` needs an AV1 decoder: install the *AV1 Video Extension* from the Microsoft Store, or it shows as unsupported |
| **Video & Audio** | `.mov`, `.mp4`, `.mkv`, `.m4v`, `.webm`, `.avi`, `.wmv`, `.flv`, `.ts`*, `.m2ts`, `.mts`*, `.mxf`, `.vob`, `.3gp`, `.ogv`, `.mp3`, `.wav`, `.flac`, `.m4a`, `.m4b`, `.aac`, `.ogg`, `.opus`, `.wma`, `.aiff`, `.ac3`, `.mka`, `.ape` | LibVLC playback when VLC 3.x is installed (or a portable `libvlc` folder next to the EXE); real-time Log-to-Rec.709 tone-mapping, acrylic transport HUD. `*` `.ts`/`.mts` are byte-sniffed: TypeScript opens in the code editor, transport streams play as video. |
| **Programming Languages** | `.cpp`, `.c`, `.h`, `.hpp`, `.cs`, `.py`, `.rs`, `.go`, `.js`, `.ts`, `.tsx`, `.jsx`, `.swift`, `.kt`, `.zig`, `.lua`, `.php`, `.rb`, `.java`, `.r`, `.sql`, `.dart` | DirectWrite hardware text rendering, fast keyword/string/comment tinting, line numbers, caret navigation, editing & save (`Ctrl+S`) |
| **Scripts & Shells** | `.ps1`, `.bat`, `.cmd`, `.sh`, `.bash`, `.zsh` | Shell syntax highlighting, line wrapping toggle |
| **Web & Stylesheets** | `.html`, `.htm`, `.xhtml`, `.css`, `.scss`, `.less` | HTML renders in the installed WebView2 engine with page script **disabled**; when the runtime is absent it falls back to a dependency-free reader view (headings, lists, tables, links). Stylesheets open as highlighted source |
| **Data & Configs** | `.json`, `.yaml`, `.yml`, `.toml`, `.xml`, `.ini`, `.env`, `.conf`, `.properties` | Key-value formatting, bracket matching |
| **Spreadsheets & Tables**| `.csv`, `.tsv`, `.tab`, `.psv` | Automatic column alignment, alternating row zebra striping |
| **Documentation** | `.md`, `.markdown`, `.diff`, `.patch`, `.txt`, `.log`, `.ipynb` | Markdown structure parser, unified diff highlighting, Jupyter JSON parsing |
| **Office, Books & Rich Text** | `.docx`, `.odt`, `.xlsx`, `.ods`, `.pptx`, `.odp`, `.epub`, `.rtf` | Block reader for Word/ODF, sheet grid with tabs, slide deck, EPUB chapters with reading progress, and RichEdit-formatted RTF laid out on pages |
| **Comics** | `.cbz`, `.cbr` | Page-by-page comic viewer with keyboard, wheel and rail navigation |
| **Vector & Fonts** | `.svg`, `.svgz`, `.ttf`, `.otf`, `.ttc`, `.woff`, `.woff2` | Direct2D SVG vector geometry rasterizer, typography previewer with font metrics; `.ttc` collections enumerate their faces (Page Up / Page Down switches) |
| **Archives** | `.zip`, `.7z`, `.rar`, `.tar`, `.gz`, `.tgz`, `.bz2`, `.tbz2`, `.xz`, `.txz`, `.z`, `.lzma`, `.zst`, `.iso`, `.img`, `.cab`, `.lzh`, `.lha`, `.cbr`, and zip-based packages (`.jar`, `.apk`, `.nupkg`, `.vsix`, `.cbz`, `.epub`, `.xpi`, `.crx`, `.whl`, `.msix`, `.appx`) | Entry listing with nested folder navigation, breadcrumbs, keyboard selection, archive/compressed totals; `.tar.gz`-style streams are unwrapped so the files inside the tar can be browsed; header-encrypted archives show a password state instead of an empty list |
| **System & Binaries** | `.exe`, `.dll`, `.sys`, `.lnk`, `.url`, `.reg`, `.cer`, `.crt`, `.der`, `.pem`, `.p7b`, `.pfx`, `.p12`, `.msi`, `[Binary / Unknown]` | PE version/architecture cards, shortcut and certificate viewers (including bundles), a Windows Installer inspector (product, codes, language, scope, file/feature counts), fallback Direct2D hex inspector |

---

## 🏛️ Architecture Overview

```mermaid
flowchart TD
    Hook["Windows Explorer & Desktop Hook<br/>(Spacebar / Context Menu / CLI)"] --> Router{"Format Router"}
    
    Router -->|PDF| PDF["Chromium PDFium Vector Engine"]
    Router -->|Images| WIC["WIC Hardware Decoder"]
    Router -->|Media| VLC["LibVLC Media Streaming"]
    Router -->|Code & Text| DW["DirectWrite Syntax Engine"]
    Router -->|SVG & Vectors| SVG["Direct2D SVG Geometry"]
    Router -->|Spreadsheets| CSV["Tabular Grid Parser"]
    Router -->|Archives & System| SYS["Archive / Cert / Hex Engine"]
    
    PDF --> D2D["Direct2D 1.1 / Direct3D 11 Surface"]
    WIC --> D2D
    VLC --> D2D
    DW --> D2D
    SVG --> D2D
    CSV --> D2D
    SYS --> D2D
    
    D2D --> Display["120Hz/144Hz Smooth Display Output"]
```

---

## ⌨️ Keyboard Shortcuts

| Shortcut | Action |
| :--- | :--- |
| `Space` | Quick Look (Preview selected file) / Play & Pause Media |
| `←` / `→` | Previous / Next Item in Folder (or Previous / Next Page in PDF) |
| `Enter` | Open Current Item with Default System Application |
| `Ctrl + Scroll` | Smooth Zoom In / Zoom Out |
| `Ctrl + 0` | Fit to Window / Reset Zoom |
| `R` | Rotate 90° Clockwise |
| `L` | Rotate 90° Counter-Clockwise |
| `F` or `F11` | Toggle Fullscreen |
| `Ctrl + F` | Toggle Search & Find Bar (in Text/Code) |
| `Ctrl + S` | Save File Edits (in Text/Code) |
| `Ctrl + O` | Open File Dialog |
| `Ctrl + Shift + S` | Toggle PDF Thumbnail Sidebar |
| `Ctrl + U` | Check for Updates & Install |
| `Escape` | Close Preview Window / Exit Fullscreen |

---

## ♿ Accessibility & Verification

- **Screen readers:** the Direct2D surface exposes one UI Automation document with the file name, current format/page position and shortcut help; page turns raise status notifications. Old MSAA clients are covered by UI Automation's bridge.
- **Keyboard:** `Tab` / `Shift+Tab` move a visible focus ring through every toolbar button, `Enter` presses the focused one, and `Esc` leaves focus mode. All actions also keep their direct shortcuts.
- **Local gate:** `tests/production_check.ps1` runs the UI flow, dock geometry, release audit (every sample file), scenario audit (empty/truncated/unicode/huge inputs), per-format suites, accessibility and a silent uninstall/reinstall round-trip.
- **Public CI:** `tools/ci_probe.py` generates its own fixtures (images, SVG, text, archives, DOCX/XLSX/PPTX/EPUB/CBZ, RTF, HTML, TTC) so the repository can verify every format family without shipping third-party samples.

## 📚 Third-party components

| Component | Used for | Licence |
| :--- | :--- | :--- |
| [PDFium](https://pdfium.googlesource.com/pdfium/) | PDF rendering | BSD-3-Clause |
| [7-Zip](https://www.7-zip.org/) | Archive engine | LGPL / unRAR restriction |
| [libheif](https://github.com/strukturag/libheif) 1.23.7 (decode-only, libde265 linked in) | HEIF/HEIC images | LGPL-3.0 |
| [libwebp](https://github.com/webmproject/libwebp) | WebP images | BSD-3-Clause + PATENTS |
| [libjxl](https://github.com/libjxl/libjxl) + highway / brotli | JPEG XL images | BSD-3-Clause |
| [WebView2 SDK](https://learn.microsoft.com/microsoft-edge/webview2/) | HTML rendering | Microsoft redistributable |
| LibVLC (optional, user-installed) | Media playback | LGPL |

Licence texts ship beside each component (`src/webp/COPYING`, `src/jxl/licenses/`,
`src/webview2/LICENSE.txt`, `NOTICE`).

## 🚀 Installation

### Option 1: Standalone Installer (Recommended)
Download the latest `WinPreview-Setup-x64.exe` from [Releases](https://github.com/Code-Xceed/WinPreview/releases):
- Automatically configures the **Windows Explorer Context Menu** ("*Preview with WinPreview*").
- Registers in Windows **`App Paths`** (launch anywhere by typing `WinPreview` in `Win + R` or terminal).
- Optional file association handling for instant double-click viewing.
- Clean, per-user uninstaller that leaves zero registry clutter.

### Option 2: Portable Release
Download the portable ZIP bundle, extract to your preferred directory, and launch `WinPreview.exe`.

### Code signing policy

Releases are signed through the [SignPath Foundation](https://signpath.org) free
Open Source Code Signing programme. Roles, build provenance, what is and is not
signed, and how to verify a download are documented in
[`CODE_SIGNING_POLICY.md`](CODE_SIGNING_POLICY.md).

### About the Windows warning

Releases up to **1.3.36** are **not Authenticode-signed**, so Windows SmartScreen may show *"Windows protected your PC"*
the first time you run the setup or the portable exe. Signed builds name their publisher in the file properties —
check it before running anything. Choose **More info → Run anyway**; the binaries are
built by the public workflow in this repository ([`ci-cd.yml`](.github/workflows/ci-cd.yml)), and the update
manifest itself **is** signed and verified before any update is applied. Code signing is the next release
milestone; the signing step is already wired (`publish.ps1 -Sign`) and turns on the moment a certificate is
configured.

WinPreview sends no telemetry. The app itself makes no network requests except the update check (which can
be disabled in Settings, or entirely with `WINPREVIEW_NO_UPDATE_CHECK=1`). One exception worth knowing: when
the WebView2 runtime is installed, HTML files are previewed by it with **script disabled** — if the page
itself references remote images or stylesheets, WebView2 will fetch those.

---

## 🛠️ Building from Source

### Prerequisites
- **Compiler**: [LLVM-MinGW / Clang](https://github.com/mstorsjo/llvm-mingw) (recommended) or MSVC 2022 with C++20 support.
- **Installer (Optional)**: [Inno Setup 6](https://jrsoftware.org/isinfo.php).

### One-Click Build
```cmd
build.bat
```

### Full Packaging & Installer Generation
```powershell
powershell -ExecutionPolicy Bypass -File publish.ps1
```

The compiled binaries will be placed in `dist\WinPreview\` and the self-contained installer will be generated at `dist\Installer\WinPreview-Setup-x64.exe`.

`publish.ps1` is the single release entry point. It synchronises the version from `version.json` into `src\version.h` and `installer\WinPreview.iss`, stages every runtime DLL, runs the production verification suite, builds the portable ZIP and installer, and writes `dist\Installer\version.json` with the installer SHA-256 used by the in-app updater.

### Production Verification

`publish.ps1` runs the local verification suite when it is present in the development tree: version consistency across `version.json`, `version.h`, the installer script and the release manifest; the x64 PE and every required runtime library; 16 representative documents rendered through the real Direct2D pipeline (`--screenshot` mode) plus Settings, Inspector and update-banner states; the scripted interaction suite; and a crash-log / orphan-process check.

CI (`.github/workflows/ci-cd.yml`) builds the installer with LLVM-MinGW and Inno Setup, verifies that the generated version files are committed, validates the artifacts and uploads them. Tagging `v*` publishes them as a GitHub Release with the installer, portable ZIP and updater manifest.

### Update Integrity

Checks run at launch (at most once every two hours) and on demand via `Ctrl+U`. The release manifest (`version.json`) is signed with **ECDSA P-256** and verified against a public key compiled into the app; a manifest whose signature does not verify is rejected. Downloads are restricted to GitHub hosts, and the installer must match the manifest's SHA-256 and byte size (re-checked immediately before execution), with Authenticode validated when a signature is present. A downloaded update installs silently through a helper process that waits for the app to exit, records the installer exit code and relaunches WinPreview in the mode it was running. `Install when I exit` applies it on the next real exit instead. Every decision is written to `%LOCALAPPDATA%\WinPreview\logs\update.log`.

If WinINet stalls on a network (for example a broken IPv6 route), the updater falls back to the `curl.exe` shipped with Windows for the manifest, signature and installer.

Automatic checks run at most once every two hours (manual checks via `F5` / `Ctrl+U`). The updater downloads the installer over HTTPS and verifies it against the SHA-256 and byte size published in the release manifest before executing it, rejects non-HTTPS download URLs, and validates the PE headers and Authenticode status as a second layer. A dismissed release is remembered so it cannot nag again, while a newer release re-arms normally.

---

## 📄 License

WinPreview is open-source software licensed under the **[MIT License](LICENSE)**.
Copyright &copy; 2026 Code-Xceed.

### Bundled components

| Component | Purpose | License |
|---|---|---|
| [PDFium](https://pdfium.googlesource.com/pdfium/) | PDF rendering (`pdfium.dll`) | BSD-3-Clause |
| [libheif](https://github.com/strukturag/libheif) (decode-only, libde265 linked in) | HEIC/HEIF decoding | LGPL-3.0 |
| [7-Zip](https://www.7-zip.org/) | Archive listing for `7z`, `rar`, `tar`, `gz`, `bz2`, `xz`, `iso`, `cab`, `lzh`, `cbr` and friends (`7z.exe`, `7z.dll`) | LGPL-2.1+ with the unRAR restriction, see [LICENSES/7-Zip-LGPL.txt](LICENSES/7-Zip-LGPL.txt) |

The archive engine only lists entries; it never extracts an archive while
previewing (a `.tar.gz` stream is expanded to a temporary tar so its contents can
be browsed, and that temporary file is deleted when the view closes).
