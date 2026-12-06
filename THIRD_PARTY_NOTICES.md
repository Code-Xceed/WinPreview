# Third-Party Notices

WinPreview's own source code is licensed under the MIT License (see `LICENSE`).
The release package also contains the native components below. Their licenses
apply to those files, not to WinPreview's source.

| Component | File(s) | License | Upstream |
| :--- | :--- | :--- | :--- |
| PDFium | `pdfium.dll` | BSD-3-Clause | https://pdfium.googlesource.com/pdfium |
| libheif 1.23.7 (decode-only build) | `libheif.dll` | LGPL-3.0 | https://github.com/strukturag/libheif |
| libde265 (HEVC decode, linked into `libheif.dll`) | bundled inside `libheif.dll` | LGPL-3.0 | https://github.com/strukturag/libde265 |
| libstdc++ / libgcc / libwinpthread (LLVM-MinGW runtime) | `libstdc++-*.dll`, `libgcc_s_*.dll`, `libwinpthread-*.dll` | GPL-3.0 with GCC Runtime Library Exception | https://github.com/mstorsjo/llvm-mingw |
| libwebp (WebP decode) | compiled into the executable | BSD-3-Clause | https://chromium.googlesource.com/webm/libwebp |
| Draco (KHR_draco_mesh_compression, glTF) | `draco_bridge.dll` | Apache-2.0 | https://github.com/google/draco |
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

## libheif build

WinPreview ships a decode-only libheif (1.23.7, LGPL-3.0), built from upstream
source with libde265 linked in statically and every encoder disabled:

```
-DWITH_LIBDE265=ON -DWITH_X265=OFF
-DWITH_AOM_DECODER=OFF -DWITH_AOM_ENCODER=OFF -DWITH_DAV1D=OFF
-DWITH_RAV1E=OFF -DWITH_SVTVP=OFF
-DWITH_JPEG_DECODER=OFF -DWITH_JPEG_ENCODER=OFF
-DWITH_OpenJPEG_DECODER=OFF -DWITH_OpenJPEG_ENCODER=OFF
-DENABLE_PLUGIN_LOADING=OFF -DCMAKE_SHARED_LINKER_FLAGS="-static-libstdc++ -static-libgcc"
```

`libheif.dll` therefore imports only KERNEL32 and the Universal CRT: it needs no
libx265, no separate libde265 and no C++ runtime DLL. No GPL-2.0 encoder ships
with WinPreview, and the whole HEIC/HEIF path is LGPL-3.0. The LGPL requires that
you can relink the library, which is satisfied because it is loaded at runtime
from the application folder; the exact build flags above reproduce the binary.

The LGPL-3.0 text ships with the installer in `LICENSES/`, together with per-component
notes (`LICENSES/libheif.txt`, `LICENSES/libde265.txt`).

VLC/libVLC is **not** bundled. Media playback uses an existing VLC 3.x
installation when available; see https://www.videolan.org/legal.html.
