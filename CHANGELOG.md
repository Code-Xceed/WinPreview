# Changelog

All notable changes to **WinPreview** will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.3.34] - 2026-12-01

- PDFs and RTF documents now turn pages with the arrow keys, the way every reader does and the way the shortcut reference already described. Alt+arrow still moves to the previous/next file.
- Typing or deleting in the text editor now updates the horizontal scroll extent immediately, so a long line you just typed is fully reachable with the scrollbar (the widest-line measurement used to be taken once per file).
- Background update checks can be switched off with WINPREVIEW_NO_UPDATE_CHECK=1, so automation, CI and screen recordings never get an update sheet landing in the middle of their run.
- Removed a stale duplicate copy of app_window.cpp that was sitting in the source folder.

## [1.3.33] - 2026-11-30

- Fixed a black rectangle that could stay on screen after closing the three-dot menu (or the right-click menu) while a video or a web page was playing. The surface is now always restored, whichever way the menu is dismissed: clicking elsewhere, pressing the button again, Esc, switching files, entering fullscreen or resizing the window.
- The three-dot button now closes its own menu when pressed again.
- Menus opened over video still keep the video playing underneath, and closing them leaves no trace.

## [1.3.32] - 2026-11-30

- Every menu is now part of the app's own dark interface: the toolbar overflow, the player's "More actions" menu and the right-click menu share one rounded, blurred menu with icons, shortcuts and dividers. The native Windows popup is gone from the preview surface.
- Hover labels were moved out of the toolbar: the floating dock's tooltip now hangs below the pill, and the player's tooltips sit above its bar, so they never cover the controls you are reading about.
- Menus opened over a playing video or a live HTML page no longer blank it: the child surface is clipped around the menu, so the video keeps playing underneath.
- Labels are hidden while a menu is open, and Esc, a click elsewhere or losing capture closes the menu.

## [1.3.31] - 2026-11-29

- Toolbar clicks are more reliable: the short 'don't hide yet' grace now applies only when the pointer just moved, so a click after any other reveal (activation, a previous click) is never ignored.
- Hiding the toolbar can no longer be undone by the activation the same click causes, and the 60 fps pump re-arms itself, so a reveal can never freeze halfway and leave the toolbar invisible.
- The toolbar show/hide regression is now covered by dedicated tests for images, audio and videos (including VLC's own video window).

## [1.3.30] - 2026-11-27

- Fixed the toolbar not coming back when you click: on videos the player's own video window was swallowing clicks, so the controls could stay hidden forever. A transparent input layer over the video now catches them, and images and audio use the same, more reliable show/hide rule.
- The toolbar no longer gets stuck in a hidden state after auto-hide; clicking always brings it back, and clicking again hides it as expected.
- CI now reports the exact generated fixture that fails (build annotations) and uses the reader path for HTML, so the public matrix is deterministic.

## [1.3.29] - 2026-11-27

- HTML now renders in the real browser engine (WebView2) with page scripting switched off, so layouts, tables, images and CSS match the web. If WebView2 is not installed, the built-in reader view still opens the page.
- WebP and JPEG XL now decode with their own bundled decoders, so they work on a clean Windows install without Store extensions. Ctrl+C on a web page copies its text.
- A signing self-test tool proves the release signing path end to end with a temporary certificate.
- Public CI now also builds and checks the bundled WebP/JPEG XL decoders and the HTML paths.

## [1.3.27] - 2026-11-27

- HTML files open in a safe reader view: headings, paragraphs, lists, tables, code and links, with scripts and styles discarded and never run. Links are collected at the end.
- JPEG XL is recognised. With a JPEG XL codec installed it decodes like any other image; without one the app names the extension to install instead of showing a wrong or blank picture.
- Undecodable images no longer show the Windows file-type icon as if it were a preview. WebP, HEIF and AVIF explain a missing codec, and damaged images say so.
- Screen readers now get a real UI Automation document (file name, format, page position, shortcut help) and hear page changes. Tab moves a visible focus ring through the toolbar, Enter presses, Esc leaves.
- Public CI now runs a generated format matrix, and a signature gate can stop a release from publishing unsigned.

## [1.3.26] - 2026-11-27

- Rich Text (.rtf) now opens as a formatted document: headings, bold, italics, colours, lists, tables and images are laid out on a paper page, with Page Up / Page Down (or the wheel) to turn pages. Raw RTF markup is no longer shown.
- Font collections (.ttc) open with their faces enumerated; Page Up / Page Down switches between the faces in the file.
- Windows Installer packages (.msi) show a real package inspector: product, publisher, product/upgrade/package codes, language, install scope, feature and file counts, install size and signature — read from the MSI database instead of the executable header.
- Update manifests must now be signed: the app refuses an unsigned or tampered update manifest, closing a downgrade path on networks that can intercept downloads.

## [1.3.25] - 2026-11-27

- Uninstalling now removes everything the app created: preferences, reading progress, logs and the previous-version backup, instead of leaving them behind.
- Release builds can be code-signed: the publisher signs the app and the installer, timestamps them, and verifies the signature when a certificate is configured.
- Uninstall and reinstall are covered by an automated round-trip test.

## [1.3.24] - 2026-11-26

- Fixed a crash when opening a Word, Excel, PowerPoint or EPUB file that is empty or damaged: the app now shows its usual 'can't open this' card instead of closing.
- A damaged PDF no longer opens as gibberish text; it reports that it could not be read.
- The sample book that shipped with the previewer is now a real EPUB.

## [1.3.23] - 2026-11-26

- Compressed SVG (.svgz) previews like any other vector graphic.
- Certificate bundles (.p7b) open the certificate card, and a bundle reports how many certificates it holds.
- A password-protected certificate file (.pfx/.p12) says so instead of showing an empty card.
- Releases are now built with automatic retries, so a virus scanner holding a freshly built file can no longer fail a publish.

## [1.3.22] - 2026-11-24

- Animated GIFs play in the preview: frames advance at the file's own timing, and a still GIF simply stays still.
- Large animations are bounded: up to 240 frames and 48 megapixels, otherwise the first frame is shown.
- Multi-page TIFF files (from the previous release) keep their page navigation.

## [1.3.21] - 2026-11-23

- Multi-page TIFF files open as pages: the header shows PAGE 2 / 3 and the arrow keys or Page Up / Page Down move through the document.
- Single-page images behave exactly as before - no pager appears.
- Animated GIF playback is coming next.

## [1.3.20] - 2026-11-22

- EPUB books have a chapter rail: every chapter is a card you can click, and the one you are reading stays highlighted.
- Page Down / Page Up still turn chapters, and the rail keeps up when you scroll.
- Reading size is yours: Ctrl + makes the text larger, Ctrl - smaller, Ctrl 0 back to normal, and the choice is remembered.
- Book text is set to a comfortable line length instead of stretching across the window.

## [1.3.19] - 2026-11-21

- Comics read as comics: .cbz and .cbr open as full pages instead of a file list.
- Turn pages with the arrow keys, Page Up/Down, Space or the mouse wheel; the counter shows PAGE 3 / 40.
- Pages are sorted in reading order (page 2 before page 10) and scaled to fill the window, with only one page held in memory.

## [1.3.18] - 2026-11-20

- EPUB books read like books now: chapters flow as real text with headings, paragraphs, lists and tables instead of a file listing.
- Page Down / Page Up move between chapters, and the header shows where you are (CHAPTER 1 / 3).
- WinPreview remembers your chapter for a book, so reopening it picks up where you stopped.

## [1.3.17] - 2026-11-19

- Presentations open as decks: PowerPoint (.pptx) and OpenDocument (.odp) slides show a numbered slide strip beside the current slide, with its title and bullet points.
- Click any slide in the strip to jump to it; the header shows the deck size and your position (SLIDE 1 / 3).
- Office documents now load in one package pass, so large decks open several times faster.

## [1.3.16] - 2026-11-18

- Spreadsheets open as real grids: Excel (.xlsx) and OpenDocument (.ods) workbooks show their sheets, with column letters and row numbers.
- Click the sheet tabs to switch sheets; Shift+wheel scrolls across columns.
- Numbers are right-aligned, Excel dates show as dates (2025-01-01 rather than 45658), and the header counts rows and columns.
- Copy takes the whole active sheet as tab-separated text.

## [1.3.15] - 2026-11-18

- Word and OpenDocument files now show their real content instead of a Windows thumbnail: headings, paragraphs, bullet lists and tables, rendered at document sizes.
- The header shows the document title from the file's own metadata, plus paragraph, heading and table counts.
- Legacy .doc / .xls / .ppt files still use the system preview, and now say so: 'PREVIEW IMAGE â€¢ LEGACY FORMAT'.
- Sheets (.xlsx/.ods) and slides (.pptx/.odp) keep the thumbnail for now and get the same honest label until their viewer lands.

## [1.3.14] - 2026-11-17

- Files WinPreview can't decode no longer show a generic dead end. They say exactly what is missing: 'Not supported yet' (DDS textures, macOS icons) or 'Needs an additional codec' (Canon/Fuji/Samsung RAW, MIDI, camera RAW video) with one line on what to install.
- Unknown binaries keep the byte inspector; recognised formats now lead with the explanation.
- Removed the fake '.prores' extension - ProRes clips live in .mov and still play there.

## [1.3.13] - 2026-11-16

- The floating toolbar no longer pushes its buttons outside the pill when the window is narrow: it folds the extra actions into the overflow menu instead.
- Same fix for every viewer - images, text and code, spreadsheets, documents, fonts and archives.

## [1.3.12] - 2026-11-15

- Archives open for real: 7z, rar, zip, tar, gz, bz2, xz, iso, cab, lzh, cbr and their friends now list what's inside.
- Folders inside an archive open with a double-click or Enter; the breadcrumb and Backspace take you back up.
- .tar.gz and friends show the files inside the tarball, not just the tarball.
- Password-protected archives say so instead of showing an empty list.

## [1.3.11] - 2026-11-14

- Fixed the start-up check added in the previous release: it could be skipped while WinPreview sat idle, which could make the app offer to restore an older version it did not need.
- Rollback backups now also record their version in the backup folder, so recovery works even if the registry entry is missing.

## [1.3.10] - 2026-11-14

- If an update ever stops WinPreview from starting, the app notices after a few attempts and offers to bring back the previous version in one click.
- The previous version is kept on your PC before every update, so restoring takes seconds and works without a connection.
- A restore also stops that release from being offered again, so you are only asked when something newer is available.

## [1.3.9] - 2026-11-14

### Updates
- Portable copies are recognised by comparing the running executable's folder with the uninstall entry. They now get a **Download portable build** action (opens the release page) instead of installing a second copy, and never auto-download the installer.
- Stale `WinPreview-update-helper-*.exe` copies, downloaded `WinPreview-Setup-v*.exe` payloads and leftover manifest temp files are removed from `%TEMP%` at startup once they are six hours old; a successfully applied installer is deleted by the helper immediately.
- Update-window buttons size to their label, so "Download portable build" is never clipped.

## [1.3.8] - 2026-11-14

### Install handoff
- The update helper now runs from a copy in `%TEMP%` instead of the install directory. Installer regression found on a real upgrade: Inno's Restart Manager saw `WinPreview.exe` holding the files it had to replace and aborted with "unable to automatically close all applications".
- The helper and `--selftest-update` now run before the single-instance guard, so a still-running WinPreview can no longer swallow the helper invocation (it previously exited silently as a forwarded instance).
- The helper relaunches the installed executable explicitly (`--restart-exe`) rather than its temporary copy.
- The update notification window is topmost, so it is visible above the browser or any other foreground app.

## [1.3.7] - 2026-11-14

### Updates
- Settings → General now exposes the update behaviour: check automatically, download in the background, and install when I exit, alongside the existing startup/focus/background rows.
- "Install when I exit" is remembered across restarts and now applies on a real exit (window close with no tray, or tray → Exit), not when the window merely hides.
- Release notes in the update window scroll with the wheel and show a scrollbar for long notes.
- `update.log` is capped at 256 KB and starts fresh instead of growing forever.
- CI now runs an offline update self-test and a real Direct2D render smoke test on every push, so a release cannot ship with a broken engine or renderer.

## [1.3.6] - 2026-11-13

- Update checks fall back to the `curl.exe` built into Windows when WinINet times out (for example on networks that advertise an unreachable IPv6 route). The manifest, signature and installer all use the fallback.
- Fetch failures log the WinINet error code and HTTP status to `update.log`.

## [1.3.5] - 2026-11-13

- A finished background download now notifies from the tray when the window is hidden, and with a toast when it is visible.

## [1.3.4] - 2026-11-13

- Updates download automatically in the background once a check finds a release, leaving only Restart to install. The preference is `AutoDownloadUpdates` (default on).

## [1.3.3] - 2026-11-13


### Update system v2
- Updates are now one click: background download, signature verification, silent install and an automatic relaunch in the mode the app was running (window or background).
- A dedicated update window shows the version, download size, channel and release notes, with **Update now**, **Later**, **Skip this version**, and **Install when I close** once the download is ready.
- Update manifests are signed with ECDSA P-256 and verified against a pinned public key; downloads are restricted to GitHub hosts, and a manifest whose signature does not verify is rejected.
- Download pipeline: three attempts with backoff, disk-space pre-check, progress that never moves backwards, staged path under `%LOCALAPPDATA%\WinPreview\Update`, and cleanup on failure.
- The installer now upgrades silently (`/VERYSILENT /CLOSEAPPLICATIONS`), preserves the previous install location and tasks, and relaunches the app itself. A failure relaunches the old build with the exit code instead of leaving nothing running.
- Channels (`stable`, `beta`), staged rollout percentages, `paused` kill switch and `min_supported` security floor are supported by the manifest and the engine.
- Every update decision is written to `%LOCALAPPDATA%\WinPreview\logs\update.log`; the helper writes `update-result.json` with the installer exit code.

### Fixes
- Windows PowerShell no longer leaves a stray blank line in the generated installer script on every release (CI's generated-file check).
- TypeScript `.ts`/`.mts` files open as code, real MPEG transport streams stay video, and `.m4b` audiobooks use the audio layout (from 1.3.2).

## [1.3.2] - 2026-11-11

### Design system & iconography
- Replaced every hand-drawn toolbar glyph with a single Lucide-derived vector set (24×24 grid, shared stroke weight, round caps) rendered from cached geometry.
- One icon language now covers navigation, zoom, rotate, crop, search, file info, settings, fullscreen, overflow, editor actions, media transport, file types and the HUD.
- Redesigned Settings: iconed tabs, left-aligned titles and descriptions, clearer grouping, and a solid readable modal surface.
- File Info panel: corrected header (no stray glyph), consistent close icon, simpler “Copy details” action.
- Consistent sentence-case copy across tooltips, menus, toasts, empty state, About and unsupported-file screens; removed robotic marketing strings.

### Interaction & motion
- Controls now start visible on open, fade after 2.5 seconds idle, reappear on any mouse movement, and toggle on canvas click — identically for images, PDFs, SVG, Office, fonts, Markdown, notebooks, code, spreadsheets, audio and video.
- Media: the transport HUD gained a "More actions" button (file info, open with, show in folder, copy path, loop, fullscreen, settings) and the video surface now forwards right-clicks to the same menu.
- The HUD now takes its layout from its real window size in device pixels, and drops optional controls (log, loop, volume) in priority order instead of clipping them.
- A `More actions` menu opens on button press and is dismissed by the next click, Escape or WM_CANCELMODE like a normal popup menu.
- A click that follows a movement reveal keeps the controls instead of hiding them instantly.
- The auto-hide timer stays armed until the fade completes (previously it parked early, so toolbars sometimes never faded).
- Toolbar pills slide 6 px while fading; panels, overlays and HUD keep their existing short ease-out motion.
- Settings is now present on every full toolbar; responsive overflow appears only when an action cannot fit.
- Removed the accidental “fewer actions at large window sizes” behaviour: full toolbars always expose crop/search/rotate/info/open-with/settings/fullscreen as appropriate.

### Fixes
- `.ts` and `.mts` files were opened as video because they are also MPEG transport-stream extensions. The loader now sniffs the bytes: TypeScript opens in the code editor, real transport streams stay video.
- `.m4b` audiobooks now use the audio layout instead of the video path.
- Extensionless files that are plain text (README, LICENSE, notes) now open in the text viewer instead of showing a large generic file icon; extensionless images still open as images.
- Folders, archives, certificates and shortcuts now share the same File info / Open with / Settings / Fullscreen toolbar as every other format, with an overflow menu when the window is narrow.
- PDF, code, spreadsheet, SVG, font, Markdown and notebook toolbars no longer clip their rightmost action.
- Fixed the file-info title drawing two bytes past the string literal.
- Consistent close affordances (Settings, File Info, Search, Update popup) use the same X icon.
- Corrected document/editor tooltips and context-menu labels to match the new wording; the context menu gained Open with, Show in folder and Copy path on every format.
- Certificate and shortcut detail rows use sentence case labels ("Issued to", "Signature algorithm", "Working directory").

## [1.3.1] - 2026-11-11

### Stability & data safety
- Text and spreadsheet previews now auto-save on close, Escape, Alt+F4, file switching and focus loss instead of discarding edits. Saves are written to a sibling temp file and atomically replace the original.
- Files above the 16 MB editing cap open read-only with a visible notice; editing, undo/redo, cut and paste are disabled so a truncated buffer can never overwrite the untouched tail.
- UTF-16 BE files round-trip correctly; a UTF-8 file cut at the 16 MB boundary no longer falls back to ANSI decoding.
- Image saving is atomic, reports failures, and supports in-place `Ctrl+S` without truncating the source.
- Fixed duplicated `Ctrl+X` / `Ctrl+V` / `Ctrl+Z` execution (WM_KEYDOWN plus WM_CHAR), which could cut an extra line.
- Typing in the PDF search box no longer triggers global shortcuts (Space, S, F, I, R…).
- Typing in the code/table editor no longer triggers global single-key shortcuts (F used to toggle fullscreen, Space paged the document, digits zoomed); Left/Right now move the caret, with Alt+Left/Right navigating files.
- Keystrokes no longer leak into the document behind the Settings modal or hotkey recorder.
- Save dialogs no longer cause close-on-focus-loss to dismiss the preview.

### Rendering & correctness
- Fixed PDFium being called concurrently from the UI thread and the raster worker (text selection, search, outline).
- Removed the detached PDF raster thread's use-after-free window; renders serialize with teardown via a shared lifetime token, and queued results cannot land on a newly opened document.
- Fixed fit-to-window no longer refitting after a resize; rotation keeps fit mode.
- Toast and update-banner sizes no longer double-scale on HiDPI displays.
- Restored previews, thumbnails, album art and PDF pages after a GPU device reset/RDP reconnect; the HUD and update popup recreate their render targets.
- CSV parsing is bounded (columns, rows, cell length); a delimiter flood can no longer exhaust memory or hang the renderer.
- Markdown/notebook files are capped at 32 MB; notebook markdown cells preserve UTF-8 instead of mojibake.
- PNG/JPEG save no longer leaves a zero-byte file after an encoder failure.

### Security & platform
- Update manifests now carry `installer_sha256` and `installer_size`; the updater verifies both before offering and again before launching the installer, rejects non-HTTPS URLs and malformed hashes.
- Update engine rewritten as a serialized background job queue; the UI thread never joins a live network job, and startup uses one throttled check.
- Removed the raw-`main` manifest fallback that could advertise an unreleased version.
- LibHEIF is loaded only from the application directory with `LOAD_LIBRARY_SEARCH_*` flags.
- Hotkey configuration is read from a lock-free POD snapshot; the hook thread performs no registry I/O; no duplicate keyboard hooks after a failed shutdown.
- Space is no longer hijacked in shell dialogs, the taskbar/notification area, toolbar buttons or rename/search fields.
- Exif SubIFD and PDF bookmark recursion are depth/cycle limited; engine buffers are bounds-checked.
- Clipboard copy/paste handles allocation and unterminated clipboard data safely.

### Build & release engineering
- `publish.ps1` now stages every required runtime DLL (HEIC/HEIF stack), fails on missing dependencies, syncs installer `VersionInfoVersion`, builds the portable ZIP, generates a SHA-256 release manifest, and runs the verification suite.
- Deterministic rebuilds (`--no-insert-timestamp`), section GC and a smaller 1.49 MB executable.
- New `tests\production_check.ps1` renders 16 document types plus UI states and validates version/package/crash integrity; CI runs it on every push/PR and publishes only verified artifacts.

## [1.3.0] - 2026-10-29
- Content-derived dynamic toolbar sizing across all document types, eliminating icon clipping/overflow.
- State persistence wipe on dismiss, prevention of accidental canvas activations, bottom-centered notifications.

## [1.2.9] - 2026-10-27
- Clean media showcase and click-to-toggle GUI.

## [1.2.8] - 2026-10-26
- Crash prevention, COM/RPC caching and rapid-interaction hardening.

## [1.2.7] - 2026-10-24
- Background-first service architecture and close-to-tray lifecycle.

## [1.2.6] / [1.2.5]
- Seamless left/right arrow folder navigation across all document types.

## [1.2.4] - 2026-10-20
- Lucide-style vector icon system across the app.

## [1.2.3] - 2026-10-19
- Removed decorative corner crosshairs from cards and panels.

## [1.2.2] - 2026-10-18
- Restored smooth vinyl closing/rotation animation.

## [1.2.1] - 2026-10-18
- 60 FPS vinyl animation, global `Ctrl+,` settings, dock cleanup.

## [1.0.0] - 2026-10-19


### Added
- **Native Direct2D / D3D11 Engine**: Ultra-fast pure C++20 rendering pipeline achieving <35ms cold launches and <20MB idle memory.
- **Universal Folder Navigation**:
  - Left / Right arrow navigation (`←` / `→`) to switch between adjacent items in the same folder seamlessly.
  - Interactive toolbar pill capsule with Prev/Next buttons (`[ ◀ | ▶ ]`) and exact index indicator e.g. `(3/14)`.
- **Quick Open with Default App**:
  - `Enter` key shortcut and dedicated toolbar button (`[ ↗ ]`) to open the currently previewed file with its default system application.
- **Universal File Type Support**:
  - **Images**: PNG, JPG, JPEG, WEBP, GIF, TIFF, BMP, HEIC, ICO via hardware-accelerated WIC.
  - **Documents**: High-fidelity PDF rendering via Chromium PDFium engine with thumbnail sidebar support.
  - **Audio & Video**: Universal playback HUD with play/pause, scrub slider, and volume control.
  - **Code & Text**: Built-in DirectWrite text engine supporting syntax highlighting for 50+ languages, line numbers, search, and editable mini VS Code capabilities.
  - **Spreadsheets**: Automatic grid layout parser for CSV, TSV, TAB, and PSV pipe-delimited files.
  - **Vector Graphics**: Native Direct2D SVG rasterizer and DirectWrite font previewer (`.ttf`, `.otf`).
  - **System & Archives**: ZIP file inspection, Windows Registry script viewer, certificate viewer (`.cer`), and binary hex inspection.
- **Explorer Spacebar Hook**: Responsive background low-level hook with 30ms debouncing for instant previews from Windows Explorer and Desktop.
- **Windows Integration**:
  - Comprehensive Inno Setup installer script (`WinPreview.iss`).
  - Windows Explorer right-click context menu integration ("Preview with WinPreview").
  - `App Paths` registration allowing instant launch via `Win + R` or command line.
  - High-DPI auto-scaling and Windows 11 dark mode aesthetic.
