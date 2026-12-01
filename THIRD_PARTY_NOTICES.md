# Third-Party Notices

WinPreview's own source code is licensed under the MIT License (see `LICENSE`).
The release package also contains the native components below. Their licenses
apply to those files, not to WinPreview's source.

| Component | File(s) | License | Upstream |
| :--- | :--- | :--- | :--- |
| PDFium | `pdfium.dll` | BSD-3-Clause | https://pdfium.googlesource.com/pdfium |
| libheif | `libheif-*.dll` | LGPL-3.0 | https://github.com/strukturag/libheif |
| libde265 (HEVC decode) | `libde265-*.dll` | LGPL-3.0 | https://github.com/strukturag/libde265 |
| x265 (HEVC encode) | `libx265-*.dll` | GPL-2.0 (or commercial x265 license) | https://www.x265.org |
| libstdc++ / libgcc / libwinpthread (LLVM-MinGW runtime) | `libstdc++-*.dll`, `libgcc_s_*.dll`, `libwinpthread-*.dll` | GPL-3.0 with GCC Runtime Library Exception | https://github.com/mstorsjo/llvm-mingw |
| libwebp (WebP decode) | compiled into the executable | BSD-3-Clause | https://chromium.googlesource.com/webm/libwebp |
| libjxl (JPEG XL decode) | `jxl.dll`, `jxl_cms.dll` | BSD-3-Clause | https://github.com/libjxl/libjxl |
| libjxl bundled dependencies: Brotli, Highway, skcms, libpng, libjpeg-turbo, zlib, giflib, sjpeg, libwebp | `brotli*.dll`, linked into `jxl.dll` | MIT / Apache-2.0 / BSD-3-Clause / libpng / IJG / zlib / MIT / Apache-2.0 / BSD-3-Clause, verbatim in `src/jxl/licenses/` | https://github.com/libjxl/libjxl |
| 7-Zip (archive reading, `.7z`, `.rar`, `.iso`, `.cab`, `.lzma`, `.zst` payloads) | `7z.exe`, `7z.dll` | LGPL-2.1-or-later **plus** the unRAR restriction | https://www.7-zip.org/ |
| Microsoft WebView2 SDK | `WebView2Loader.dll` | Microsoft Edge WebView2 SDK license | https://learn.microsoft.com/microsoft-edge/webview2/ |
| Microsoft Visual C++ runtime | `msvcp140.dll`, `vcruntime140.dll`, `vcruntime140_1.dll` | Microsoft Visual C++ Redistributable terms | https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist |
| Lucide icon geometry | compiled into the executable | ISC | https://lucide.dev |

## Important note about 7-Zip

`7z.dll` is LGPL-2.1 and additionally carries the unRAR restriction, which means
it may not be used to recreate the RAR compression algorithm. WinPreview only
reads archives with it. If you modify or rebuild `7z.dll`, the LGPL requires you
to publish the corresponding source for that DLL; shipping the unmodified
binary (as this repository does) satisfies it, and the licence text is available
from https://www.7-zip.org/license.txt.

## Important note about x265

The prebuilt LibHEIF DLL used by WinPreview links against `libx265`, the GPL-2.0
HEVC encoder. HEIC/HEIF decoding itself is performed by libde265; x265 is present
only because this particular LibHEIF build imports it unconditionally.

If you redistribute WinPreview (including the installer or portable ZIP), review
the GPL-2.0 obligations that come with shipping x265, or replace `libheif.dll`
with a build configured with `WITH_X265=OFF` (decode-only, LGPL) and remove
`libx265-*.dll`. A decode-only build is the recommended long-term distribution.

VLC/libVLC is **not** bundled. Media playback uses an existing VLC 3.x
installation when available; see https://www.videolan.org/legal.html.
