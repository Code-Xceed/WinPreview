# Code signing policy

WinPreview releases are built by the public GitHub Actions workflow in this
repository ([`.github/workflows/ci-cd.yml`](.github/workflows/ci-cd.yml)) and are
signed so that Windows can tie a downloaded binary back to this source tree.

## What is signed

| Artifact | Signed |
| :--- | :--- |
| `WinPreview-Setup-x64.exe` (installer) | Yes |
| `WinPreview-Portable-x64.zip` (contents: `WinPreview.exe`) | Yes |
| `version.json` (update manifest) | Yes — detached signature, verified by the app before any update |
| Third-party runtime DLLs shipped beside the app | No. They are unmodified upstream binaries and are covered by their own projects and licences; see `THIRD_PARTY_NOTICES.md`. |

## Who signs

Signing is performed by **SignPath.io** on behalf of the **SignPath Foundation**
under its free Open Source Code Signing programme. The Authenticode certificate
is issued to the SignPath Foundation, which therefore appears as the publisher in
the Windows file properties and SmartScreen. The SignPath Foundation certificate
is the publisher of the project; it does not transfer any rights in the software.

If a different certificate is used (for example an organisation certificate), the
signer is named in the release notes of that release.

## Third-party components and eligibility

Everything WinPreview signs is built from this repository's source. The package
also contains unmodified upstream runtimes, all of which are open source except
one:

- PDFium (BSD-3-Clause), 7-Zip (LGPL-2.1 + unRAR), libjxl + dependencies (BSD/MIT),
  libheif with libde265 linked in (LGPL-3.0), libwebp (BSD-3-Clause) — prebuilt
  upstream binaries, signed by nobody here, listed in `THIRD_PARTY_NOTICES.md`.
- `WebView2Loader.dll` — Microsoft's redistributable shim that locates the
  WebView2 runtime, which itself ships with Windows 11. It is the documented
  access module for a Windows system component, it is not modified, and it is
  used only when the runtime is installed and an HTML file is previewed. Its
  licence is the Microsoft Edge WebView2 SDK licence; see `THIRD_PARTY_NOTICES.md`.

No encoder covered by the GPL is shipped: HEIC/HEIF decoding uses an LGPL-3.0
libheif built with every encoder disabled (`WITH_X265=OFF`), and the build flags
are published in `THIRD_PARTY_NOTICES.md`.

## Roles

The project is maintained by a single maintainer, who acts in all three roles:

| Role | Responsibility | Who |
| :--- | :--- | :--- |
| **Author** | May modify the source code in this repository without additional review | `@Code-Xceed` |
| **Reviewer** | Reviews changes proposed by anyone outside the committer list (pull requests) | `@Code-Xceed` |
| **Approver** | Decides that a given release may be signed, and approves each signing request | `@Code-Xceed` |

All team members use multi-factor authentication for GitHub and for SignPath.

## Build provenance

- Every signed artifact is produced by GitHub Actions from a tagged commit in
  this repository — never on a developer machine.
- `publish.ps1` is the only packaging path; it derives `src/version.h` and
  `installer/WinPreview.iss` from `version.json`, so a release cannot advertise a
  version that is not in the source tree. CI fails if those generated files are
  out of sync.
- The build verifies itself before signing: update-engine and archive
  self-tests, a real Direct2D render smoke test, a dock-geometry sweep, a
  generated format matrix, an end-to-end HEIC decode, version consistency, and
  the presence/absence of specific runtime libraries.
- The release workflow refuses to publish if the update manifest signature is
  missing, and re-verifies each Authenticode signature before uploading.

## What is signed is what was built

Tags are created from `main` after the same commit has passed the workflow, and
the release job downloads the artifacts produced by that run. There is no manual
upload step and no rebuild between signing and publication.

## Privacy

Signing itself processes no user data. The only data involved is the release
artifact and the identity of the approver recorded by SignPath in its audit log.
WinPreview as an application collects no telemetry; see the *About the Windows
warning* section of the [README](README.md#about-the-windows-warning).

## Verification

```powershell
Get-AuthenticodeSignature .\WinPreview-Setup-x64.exe | Format-List Status, SignerCertificate
signtool verify /pa /v .\WinPreview-Setup-x64.exe
```

A valid signature means the binary was signed by the certificate named above and
has not changed since. The signature is timestamped (RFC 3161), so it stays valid
after the certificate expires.
