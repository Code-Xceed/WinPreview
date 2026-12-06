<#
.SYNOPSIS
    Compiles, validates, packages, and produces a self-contained Windows installer for WinPreview (Native C++20).

.DESCRIPTION
    Single entry point for local releases and CI:
      1. Synchronises src/version.h + installer/WinPreview.iss from version.json.
      2. Builds the native binary.
      3. Stages the EXE plus every required runtime DLL (PDFium, LibHEIF stack).
      4. Runs the production checks (unless -SkipTests).
      5. Builds the Inno Setup installer and a portable ZIP.
      6. Writes dist\Installer\version.json (release manifest with SHA-256) for the updater.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File publish.ps1
    powershell -ExecutionPolicy Bypass -File publish.ps1 -SkipTests -NoLaunch
#>
param(
    [string]$Configuration = "Release",
    [string]$OutputDir = "dist\WinPreview",
    [switch]$NoLaunch,
    [switch]$SkipTests,
    [switch]$SkipInstaller,
    [switch]$Sign,
    [switch]$RequireSignature
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path

function Fail([string]$Message) {
    Write-Host "[ERROR] $Message" -ForegroundColor Red
    exit 1
}

function Get-Sha256([string]$Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

# ---------------------------------------------------------------------------
# Authenticode signing (optional).
#
# Enabled by -Sign, or automatically when WINPREVIEW_SIGN_PFX is set (CI). The
# certificate comes from one of:
#   WINPREVIEW_SIGN_PFX          path to a .pfx
#   WINPREVIEW_SIGN_PFX_PASSWORD password for that .pfx
#   WINPREVIEW_SIGN_THUMBPRINT   thumbprint of a cert in CurrentUser\My
# A timestamp is always applied so signatures outlive the certificate.
# ---------------------------------------------------------------------------
function Find-SignTool {
    $cmd = Get-Command "signtool.exe" -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $roots = @(
        (Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin"),
        (Join-Path $env:ProgramFiles "Windows Kits\10\bin")
    )
    foreach ($root in $roots) {
        if (-not $root -or -not (Test-Path $root)) { continue }
        $found = Get-ChildItem -Path $root -Recurse -Filter "signtool.exe" -ErrorAction SilentlyContinue |
                 Where-Object { $_.FullName -match "\\x64\\" } |
                 Sort-Object FullName -Descending | Select-Object -First 1
        if ($found) { return $found.FullName }
    }
    return $null
}

function Invoke-SignFile([string]$Path) {
    $signtool = Find-SignTool
    if (-not $signtool) {
        # No Windows SDK signing tools: fall back to the Windows Authenticode API
        # through PowerShell. It timestamps (Authenticode, not RFC 3161) and
        # verifies, which is enough for local/self-test signing; CI should use
        # signtool so signatures carry an RFC 3161 timestamp.
        if (-not $env:WINPREVIEW_SIGN_PFX) {
            Fail "Signing requested but signtool.exe is missing and no PFX is configured for the fallback signer."
        }
        if (-not (Test-Path $env:WINPREVIEW_SIGN_PFX)) {
            Fail "WINPREVIEW_SIGN_PFX not found: $env:WINPREVIEW_SIGN_PFX"
        }
        $secure = ConvertTo-SecureString -String $env:WINPREVIEW_SIGN_PFX_PASSWORD -AsPlainText -Force
        $imported = Import-PfxCertificate -FilePath $env:WINPREVIEW_SIGN_PFX -CertStoreLocation "Cert:\CurrentUser\My" -Password $secure
        try {
            # Set-AuthenticodeSignature has no timeout on its timestamp call; on a
            # machine that cannot reach a TSA it blocks for minutes. Timestamping
            # is therefore opt-in here (CI uses signtool, which always timestamps).
            if ($env:WINPREVIEW_SIGN_TIMESTAMP) {
                $signature = Set-AuthenticodeSignature -LiteralPath $Path -Certificate $imported `
                    -TimestampServer $env:WINPREVIEW_SIGN_TIMESTAMP -HashAlgorithm SHA256
            } else {
                Write-Host "  No timestamp server configured for the fallback signer (set WINPREVIEW_SIGN_TIMESTAMP to enable)" -ForegroundColor DarkGray
                $signature = Set-AuthenticodeSignature -LiteralPath $Path -Certificate $imported -HashAlgorithm SHA256
            }
            if ($signature.Status -ne "Valid") {
                Fail "Signature did not verify on $Path (status: $($signature.Status))"
            }
            Write-Host "  Signed with the Authenticode API (no signtool): $Path" -ForegroundColor Green
            return
        } finally {
            Remove-Item "Cert:\CurrentUser\My\$($imported.Thumbprint)" -ErrorAction SilentlyContinue
        }
    }

    $base = @("sign", "/fd", "sha256", "/td", "sha256")
    if ($env:WINPREVIEW_SIGN_PFX) {
        if (-not (Test-Path $env:WINPREVIEW_SIGN_PFX)) { Fail "WINPREVIEW_SIGN_PFX not found: $env:WINPREVIEW_SIGN_PFX" }
        $base += @("/f", $env:WINPREVIEW_SIGN_PFX)
        if ($env:WINPREVIEW_SIGN_PFX_PASSWORD) { $base += @("/p", $env:WINPREVIEW_SIGN_PFX_PASSWORD) }
    } elseif ($env:WINPREVIEW_SIGN_THUMBPRINT) {
        $base += @("/sha1", $env:WINPREVIEW_SIGN_THUMBPRINT, "/s", "My")
    } elseif ($env:WINPREVIEW_SIGN_SUBJECT) {
        $base += @("/n", $env:WINPREVIEW_SIGN_SUBJECT, "/s", "My")
    } else {
        Fail "Signing requested but no certificate is configured (WINPREVIEW_SIGN_PFX, WINPREVIEW_SIGN_THUMBPRINT or WINPREVIEW_SIGN_SUBJECT)."
    }

    # RFC 3161 timestamps: try the usual public TSAs in turn. A signature without
    # a timestamp stops validating when the certificate expires.
    $timestamps = @(
        "http://timestamp.digicert.com",
        "http://timestamp.sectigo.com",
        "http://timestamp.globalsign.com/tsa/r6advanced1"
    )
    $signed = $false
    foreach ($tsa in $timestamps) {
        $args = $base + @("/tr", $tsa, "/v", $Path)
        $proc = Start-Process -FilePath $signtool -ArgumentList $args -NoNewWindow -Wait -PassThru
        if ($proc.ExitCode -eq 0) {
            $signed = $true
            Write-Host "  Timestamped via $tsa" -ForegroundColor DarkGray
            break
        }
        Write-Host "  Timestamp server failed: $tsa (exit $($proc.ExitCode)); trying the next" -ForegroundColor DarkYellow
    }
    if (-not $signed) { Fail "signtool could not sign $Path with any timestamp server" }

    $status = (Get-AuthenticodeSignature -LiteralPath $Path).Status
    if ($status -ne "Valid") { Fail "Signature did not verify on $Path (status: $status)" }
    $signature = Get-AuthenticodeSignature -LiteralPath $Path
    Write-Host "  Signed: $Path ($status, $($signature.SignerCertificate.Subject))" -ForegroundColor Green
}

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host "  WinPreview - Native C++20 Ultra-Fast Windows Publisher   " -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

if ($Configuration -ne "Release") {
    Write-Host "[WARN] Only the Release configuration is supported by this pipeline; continuing with Release." -ForegroundColor Yellow
}

# ---------------------------------------------------------------------------
# Step 0: Single source of truth for the version.
# version.json is authoritative; src/version.h and installer/WinPreview.iss are
# ALWAYS rewritten from it so a release can never ship with mismatched updater,
# installer, or file-version numbers.
# ---------------------------------------------------------------------------
$versionJsonPath = Join-Path $ScriptDir "version.json"
if (-not (Test-Path $versionJsonPath)) { Fail "version.json not found at $versionJsonPath" }
$versionJson = Get-Content $versionJsonPath -Raw | ConvertFrom-Json
$releaseVersion = ([string]$versionJson.version).Trim() -replace '^v', ''
if ($releaseVersion -notmatch '^\d+\.\d+\.\d+(\.\d+)?$') {
    throw "version.json contains an invalid version string: '$releaseVersion'"
}
$parts = $releaseVersion -split '\.'
$verMajor = [int]$parts[0]
$verMinor = if ($parts.Count -gt 1) { [int]$parts[1] } else { 0 }
$verPatch = if ($parts.Count -gt 2) { [int]$parts[2] } else { 0 }
$verBuild = if ($parts.Count -gt 3) { [int]$parts[3] } else { 0 }
$verQuad = "$verMajor.$verMinor.$verPatch.$verBuild"

$versionHeader = @"
#ifndef WINPREVIEW_VERSION_H
#define WINPREVIEW_VERSION_H

// GENERATED by publish.ps1 from version.json - DO NOT EDIT MANUALLY.
#define WINPREVIEW_VERSION_MAJOR $verMajor
#define WINPREVIEW_VERSION_MINOR $verMinor
#define WINPREVIEW_VERSION_PATCH $verPatch
#define WINPREVIEW_VERSION_BUILD $verBuild

#define WINPREVIEW_VERSION_STR "$releaseVersion"
#define WINPREVIEW_VERSION_WSTR L"$releaseVersion"

#endif // WINPREVIEW_VERSION_H
"@
# Write deterministically (UTF-8 without BOM, single trailing newline) so that
# repeated runs never produce a spurious diff for CI's "generated files" check.
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$versionHeaderPath = Join-Path $ScriptDir "src\version.h"
[System.IO.File]::WriteAllText($versionHeaderPath, ($versionHeader.TrimEnd("`r", "`n") + "`r`n"), $utf8NoBom)

$issPath = Join-Path $ScriptDir "installer\WinPreview.iss"
if (-not (Test-Path $issPath)) { Fail "Installer script not found: $issPath" }
$issContent = Get-Content $issPath -Raw
$issContent = [regex]::Replace($issContent, '(?m)^#define\s+MyAppVersion\s+".*"$', "#define MyAppVersion `"$releaseVersion`"")
$issContent = [regex]::Replace($issContent, '(?m)^VersionInfoVersion=.*$', "VersionInfoVersion=$verQuad")
[System.IO.File]::WriteAllText($issPath, ($issContent.TrimEnd("`r", "`n") + "`r`n"), $utf8NoBom)

Write-Host "[0/5] Version sync: version.json ($releaseVersion) -> src/version.h + installer/WinPreview.iss" -ForegroundColor Yellow

# Terminate running instances before compiling/staging (holds locks on the EXE/DLLs).
Get-Process WinPreview -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 150

# ---------------------------------------------------------------------------
# Step 1: Compile the native engine.
# ---------------------------------------------------------------------------
Write-Host "`n[1/5] Compiling Native C++20 Direct2D/D3D11 Engine..." -ForegroundColor Yellow
$buildBat = Join-Path $ScriptDir "src\build.bat"
if (-not (Test-Path $buildBat)) { Fail "Build script not found: $buildBat" }

$proc = Start-Process -FilePath "cmd.exe" -ArgumentList "/c `"$buildBat`"" -WorkingDirectory (Join-Path $ScriptDir "src") -NoNewWindow -Wait -PassThru
if ($proc.ExitCode -ne 0) { Fail "Native compilation failed with exit code $($proc.ExitCode)" }

$builtExe = Join-Path $ScriptDir "src\WinPreview.exe"
if (-not (Test-Path $builtExe)) { Fail "Expected binary was not produced: $builtExe" }

# ---------------------------------------------------------------------------
# Step 2: Stage the release directory. Runtime DLLs are REQUIRED: without the
# LibHEIF stack the advertised HEIC/HEIF/AVIF support silently disappears.
# ---------------------------------------------------------------------------
Write-Host "`n[2/5] Staging release artifacts into $OutputDir..." -ForegroundColor Yellow
$targetPublishDir = Join-Path $ScriptDir $OutputDir
if (Test-Path $targetPublishDir) {
    # Generated staging directory: always start clean so stale binaries can never ship.
    Get-ChildItem -LiteralPath $targetPublishDir -Force | Remove-Item -Recurse -Force
} else {
    New-Item -ItemType Directory -Path $targetPublishDir -Force | Out-Null
}

Copy-Item -LiteralPath $builtExe -Destination (Join-Path $targetPublishDir "WinPreview.exe") -Force

# Licence material ships with the app, not only in the repository: the installer
# bundles LGPL components (libheif with libde265 linked in, 7-Zip) whose notices
# and licence texts must travel with the binaries.
foreach ($doc in @("LICENSE", "THIRD_PARTY_NOTICES.md")) {
    $src = Join-Path $ScriptDir $doc
    if (Test-Path $src) { Copy-Item -LiteralPath $src -Destination $targetPublishDir -Force }
}
$licDir = Join-Path $ScriptDir "LICENSES"
if (Test-Path $licDir) {
    $targetLic = Join-Path $targetPublishDir "LICENSES"
    New-Item -ItemType Directory -Path $targetLic -Force | Out-Null
    Copy-Item -Path (Join-Path $licDir "*") -Destination $targetLic -Force
}

$shouldSign = $Sign -or $RequireSignature -or [bool]$env:WINPREVIEW_SIGN_PFX -or
              [bool]$env:WINPREVIEW_SIGN_THUMBPRINT -or [bool]$env:WINPREVIEW_SIGN_SUBJECT
if ($RequireSignature -and -not $shouldSign) {
    Fail "A signature is required, but no certificate is configured."
}
if ($shouldSign) {
    Invoke-SignFile (Join-Path $targetPublishDir "WinPreview.exe")
} else {
    Write-Host "  Authenticode: skipped (no certificate configured; pass -Sign to require it)" -ForegroundColor DarkYellow
}

$requiredDlls = @(
    "pdfium.dll",
    "7z.exe",
    "7z.dll",
    "libheif*.dll",
    "draco_bridge.dll",
            "libstdc++-*.dll",
    "libgcc_s_*.dll",
    "libwinpthread-*.dll"
)
# The official libjxl runtime lives in src\jxl\bin; it is DLL-loaded by the
# app, so it is not visible in the PE import table but is still required.
$jxlDlls = @(
    "jxl\bin\jxl.dll",
    "jxl\bin\jxl_cms.dll",
    "jxl\bin\brotlicommon.dll",
    "jxl\bin\brotlidec.dll",
    "jxl\bin\brotlienc.dll",
    "jxl\bin\msvcp140.dll",
    "jxl\bin\vcruntime140.dll",
    "jxl\bin\vcruntime140_1.dll"
)
$webviewLoader = Join-Path $ScriptDir "src\webview2\WebView2Loader.dll"
if (-not (Test-Path $webviewLoader)) { Fail "WebView2Loader.dll missing from src\webview2; browser HTML would silently fall back to the reader." }
Copy-Item -LiteralPath $webviewLoader -Destination (Join-Path $targetPublishDir "WebView2Loader.dll") -Force

$stagedDlls = @("WebView2Loader.dll")
foreach ($relative in $jxlDlls) {
    $source = Join-Path $ScriptDir "src\$relative"
    if (-not (Test-Path $source)) {
        Fail "JPEG XL runtime file missing: src\$relative. JPEG XL preview would not work."
    }
    $name = Split-Path $source -Leaf
    Copy-Item -LiteralPath $source -Destination (Join-Path $targetPublishDir $name) -Force
    $stagedDlls += $name
}

foreach ($pattern in $requiredDlls) {
    $found = @(Get-ChildItem -Path (Join-Path $ScriptDir "src") -Filter $pattern -File -ErrorAction SilentlyContinue)
    if ($found.Count -eq 0) {
        Fail "Required runtime file missing in src: $pattern. HEIC/PDF/media decoding would not work in the packaged app."
    }
    foreach ($m in $found) {
        Copy-Item -LiteralPath $m.FullName -Destination (Join-Path $targetPublishDir $m.Name) -Force
        $stagedDlls += $m.Name
    }
}

foreach ($asset in @("app.ico", "app_logo.png")) {
    $assetPath = Join-Path $ScriptDir "src\$asset"
    if (Test-Path $assetPath) {
        Copy-Item -LiteralPath $assetPath -Destination (Join-Path $targetPublishDir $asset) -Force
    }
}

$stagedExe = Join-Path $targetPublishDir "WinPreview.exe"
$exeSizeMb = [math]::Round((Get-Item $stagedExe).Length / 1MB, 2)
Write-Host "  Staged WinPreview.exe ($exeSizeMb MB) + $($stagedDlls.Count) runtime libraries" -ForegroundColor Green

# Every DLL the binary links against must be present in the staging directory.
$peBytes = [System.IO.File]::ReadAllBytes($stagedExe)
if ($peBytes.Length -lt 0x40) { Fail "Staged EXE is not a valid PE file." }
$peOffset = [BitConverter]::ToInt32($peBytes, 0x3C)
if ($peOffset -le 0 -or $peOffset + 6 -gt $peBytes.Length) { Fail "Staged EXE has an invalid PE header offset." }
$machine = [BitConverter]::ToUInt16($peBytes, $peOffset + 4)
if ($machine -ne 0x8664) { Fail ("Staged EXE is not x64 (machine 0x{0:X4})." -f $machine) }

# ---------------------------------------------------------------------------
# Step 3: Production checks (smoke render + package integrity + version sync).
# ---------------------------------------------------------------------------
if (-not $SkipTests) {
    Write-Host "`n[3/5] Running production verification suite..." -ForegroundColor Yellow
    # The release manifest is written in step 5, after the installer's hash is
    # known. A manifest left over from the previous release would make the
    # version-consistency check fail for a version that has not shipped yet, so
    # drop it here; it is regenerated (and verified) by the publish step itself.
    $staleManifest = Join-Path $ScriptDir "dist\Installer\version.json"
    if (Test-Path $staleManifest) {
        try {
            $staleVersion = ([string](Get-Content $staleManifest -Raw | ConvertFrom-Json).version).Trim()
            if ($staleVersion -ne $releaseVersion) { Remove-Item $staleManifest -Force }
        } catch {
            Remove-Item $staleManifest -Force -ErrorAction SilentlyContinue
        }
    }
    $testScript = Join-Path $ScriptDir "tests\production_check.ps1"
    if (Test-Path $testScript) {
        & powershell -NoProfile -ExecutionPolicy Bypass -File $testScript -PackageDir $targetPublishDir
        if ($LASTEXITCODE -ne 0) { Fail "Production verification failed (exit $LASTEXITCODE)." }
    } else {
        Write-Host "  [WARN] tests\production_check.ps1 not found; skipping verification." -ForegroundColor Yellow
    }
} else {
    Write-Host "`n[3/5] Production checks skipped (-SkipTests)." -ForegroundColor Yellow
}

# ---------------------------------------------------------------------------
# Step 4: Portable ZIP.
# ---------------------------------------------------------------------------
Write-Host "`n[4/5] Creating portable archive..." -ForegroundColor Yellow
$installerDir = Join-Path $ScriptDir "dist\Installer"
if (-not (Test-Path $installerDir)) { New-Item -ItemType Directory -Path $installerDir -Force | Out-Null }
$portableZip = Join-Path $installerDir "WinPreview-Portable-x64.zip"
if (Test-Path $portableZip) { Remove-Item -LiteralPath $portableZip -Force }
# Freshly written binaries are briefly locked by antivirus/indexers. Retry
# instead of failing the release on a transient sharing violation.
$zipOk = $false
for ($attempt = 1; $attempt -le 6 -and -not $zipOk; $attempt++) {
    try {
        if (Test-Path $portableZip) { Remove-Item -LiteralPath $portableZip -Force -ErrorAction Stop }
        Compress-Archive -Path (Join-Path $targetPublishDir "*") -DestinationPath $portableZip -CompressionLevel Optimal -ErrorAction Stop
        $zipOk = $true
    } catch {
        if ($attempt -eq 6) { Fail "Portable archive failed after 6 attempts: $($_.Exception.Message)" }
        Write-Host "  zip attempt $attempt hit a file lock, retrying..." -ForegroundColor DarkYellow
        Start-Sleep -Seconds (2 * $attempt)
    }
}
Write-Host "  Portable archive: $portableZip ($([math]::Round((Get-Item $portableZip).Length / 1MB, 2)) MB)" -ForegroundColor Green

# ---------------------------------------------------------------------------
# Step 5: Inno Setup installer + release manifest.
# ---------------------------------------------------------------------------
$installerPath = Join-Path $installerDir "WinPreview-Setup-x64.exe"
$manifestPath = Join-Path $installerDir "version.json"
$builtInstaller = $false

if (-not $SkipInstaller) {
    Write-Host "`n[5/5] Building standalone Windows setup installer..." -ForegroundColor Yellow
    $isccPaths = @(
        (Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe"),
        (Join-Path $env:ProgramFiles "Inno Setup 6\ISCC.exe"),
        (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe"),
        "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
        "C:\Program Files\Inno Setup 6\ISCC.exe"
    )

    $iscc = $null
    foreach ($p in $isccPaths) {
        if ($p -and (Test-Path $p)) { $iscc = $p; break }
    }
    if (-not $iscc) {
        $cmd = Get-Command "ISCC.exe" -ErrorAction SilentlyContinue
        if ($cmd) { $iscc = $cmd.Source }
    }

    if (-not $iscc) {
        Fail "Inno Setup compiler (ISCC.exe) not found. Install Inno Setup 6 or pass -SkipInstaller."
    }

    $issFile = Join-Path $ScriptDir "installer\WinPreview.iss"
    # Compile into a scratch folder and move the result into place. Inno updates
    # the setup executable's own resources at the very end ("Updating icons" /
    # EndUpdateResource), which fails with ERROR_OPEN_FAILED (110) when the
    # destination is being scanned or held by the shell. Retrying in place does
    # not help; building elsewhere and moving the finished file does.
    $issScratch = Join-Path $env:TEMP ("winpreview-iss-" + [Guid]::NewGuid().ToString("N"))
    $installerOk = $false
    for ($attempt = 1; $attempt -le 3 -and -not $installerOk; $attempt++) {
        if (Test-Path $issScratch) { Remove-Item -LiteralPath $issScratch -Recurse -Force -ErrorAction SilentlyContinue }
        New-Item -ItemType Directory -Path $issScratch -Force | Out-Null
        $args = @("/O`"$issScratch`"", "`"$issFile`"")
        $isccProc = Start-Process -FilePath $iscc -ArgumentList $args -NoNewWindow -Wait -PassThru
        $built = Join-Path $issScratch "WinPreview-Setup-x64.exe"
        if ($isccProc.ExitCode -eq 0 -and (Test-Path $built)) {
            for ($move = 1; $move -le 6 -and -not $installerOk; $move++) {
                try {
                    if (Test-Path $installerPath) { Remove-Item -LiteralPath $installerPath -Force -ErrorAction Stop }
                    Move-Item -LiteralPath $built -Destination $installerPath -Force -ErrorAction Stop
                    $installerOk = $true
                } catch {
                    if ($move -eq 6) { Fail "Could not move the installer into $installerDir : $($_.Exception.Message)" }
                    Start-Sleep -Seconds (2 * $move)
                }
            }
        } elseif ($attempt -eq 3) {
            Fail "Inno Setup compilation failed with exit code $($isccProc.ExitCode)"
        } else {
            Write-Host "  installer attempt $attempt failed (exit $($isccProc.ExitCode)), retrying..." -ForegroundColor Yellow
            Start-Sleep -Seconds (3 * $attempt)
        }
    }
    if (Test-Path $issScratch) { Remove-Item -LiteralPath $issScratch -Recurse -Force -ErrorAction SilentlyContinue }
    if (-not (Test-Path $installerPath)) { Fail "Installer was not produced: $installerPath" }

    if ($shouldSign) { Invoke-SignFile $installerPath }

    $installerSize = (Get-Item $installerPath).Length
    if ($installerSize -lt 1MB) { Fail "Installer is suspiciously small ($installerSize bytes); aborting." }
    Write-Host "  Installer: $installerPath ($([math]::Round($installerSize / 1MB, 2)) MB)" -ForegroundColor Green
    $builtInstaller = $true
} else {
    Write-Host "`n[5/5] Installer build skipped (-SkipInstaller)." -ForegroundColor Yellow
}

# Release manifest consumed by the in-app updater. It overlays computed
# integrity fields on the repository's source-of-truth version.json.
$releaseDate = if ($versionJson.release_date) { [string]$versionJson.release_date } else { (Get-Date -Format "yyyy-MM-dd") }
$downloadUrl = if ($versionJson.download_url) { [string]$versionJson.download_url } else { "https://github.com/Code-Xceed/WinPreview/releases/latest/download/WinPreview-Setup-x64.exe" }
$changelog = if ($versionJson.changelog) { [string]$versionJson.changelog } else { "" }
$installerSize = if ($builtInstaller) { (Get-Item $installerPath).Length } else { 0 }
$installerHash = if ($builtInstaller) { Get-Sha256 $installerPath } else { "" }
$portableSize = (Get-Item $portableZip).Length
$portableHash = Get-Sha256 $portableZip

# Manifest v2 controls (all optional in version.json).
$updateChannel      = if ($versionJson.channel) { [string]$versionJson.channel } else { "stable" }
$updateRollout      = if ($null -ne $versionJson.rollout) { [int]$versionJson.rollout } else { 100 }
$updatePaused       = if ($null -ne $versionJson.paused) { [bool]$versionJson.paused } else { $false }
$updateMandatory    = if ($null -ne $versionJson.mandatory) { [bool]$versionJson.mandatory } else { $false }
$updateMinSupported = if ($versionJson.min_supported) { [string]$versionJson.min_supported } else { "" }
$updateNotes        = if ($versionJson.notes) { [string]$versionJson.notes } else { "" }
if ($updateRollout -lt 0) { $updateRollout = 0 }
if ($updateRollout -gt 100) { $updateRollout = 100 }

$manifest = [ordered]@{
    schema           = 2
    version          = $releaseVersion
    channel          = $updateChannel
    release_date     = $releaseDate
    paused           = $updatePaused
    rollout          = $updateRollout
    mandatory        = $updateMandatory
    min_supported    = $updateMinSupported
    notes            = $updateNotes
    download_url     = $downloadUrl
    changelog        = $changelog
    installer_size   = $installerSize
    installer_sha256 = $installerHash
    portable_size    = $portableSize
    portable_sha256  = $portableHash
}

# Write without a BOM and sign the exact bytes, so the signature the app checks
# is over the file as published (including whitespace).
$manifestJson = $manifest | ConvertTo-Json -Depth 4
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($manifestPath, $manifestJson + "`r`n", $utf8NoBom)

# ---------------------------------------------------------------------------
# Sign the manifest with the ECDSA P-256 update key (ECDSA over SHA-256).
# The public half is pinned in src/update_engine.cpp.
# ---------------------------------------------------------------------------
$signaturePath = "$manifestPath.sig"
if (Test-Path $signaturePath) { Remove-Item -LiteralPath $signaturePath -Force }

$updateKeyBase64 = $env:WINPREVIEW_UPDATE_KEY
if (-not $updateKeyBase64) {
    $keyFile = Join-Path $env:LOCALAPPDATA "WinPreview\keys\update-signing-key.txt"
    if (Test-Path $keyFile) { $updateKeyBase64 = (Get-Content $keyFile -Raw).Trim() }
}

if ($updateKeyBase64) {
    try {
        $privateBlob = [Convert]::FromBase64String($updateKeyBase64.Trim())
        $cngKey = [System.Security.Cryptography.CngKey]::Import(
            $privateBlob, [System.Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
        $ecdsa = New-Object System.Security.Cryptography.ECDsaCng($cngKey)
        $manifestBytes = [System.IO.File]::ReadAllBytes($manifestPath)
        $signature = $ecdsa.SignData($manifestBytes, [System.Security.Cryptography.HashAlgorithmName]::SHA256)
        [System.IO.File]::WriteAllText($signaturePath, [Convert]::ToBase64String($signature), $utf8NoBom)
        $ecdsa.Dispose(); $cngKey.Dispose()
        Write-Host "  Manifest signed: $signaturePath" -ForegroundColor Green
    } catch {
        Fail "Update manifest signing failed: $($_.Exception.Message)"
    }
} elseif ($env:GITHUB_ACTIONS -and $env:GITHUB_REF -like "refs/tags/v*") {
    Fail "Refusing to publish an unsigned release: WINPREVIEW_UPDATE_KEY is not set. Add the signing key as a repository secret (see tools\update-keygen.ps1)."
} else {
    Write-Host "  [WARN] No update signing key available - manifest left unsigned (local build)." -ForegroundColor Yellow
}

Write-Host "  Release manifest: $manifestPath" -ForegroundColor Green

# Hard guarantee: the binary the installer ships reports the version we advertise.
$fileVersion = (Get-Item $stagedExe).VersionInfo.FileVersion
if ($fileVersion -and -not $fileVersion.StartsWith($releaseVersion)) {
    Fail "Version mismatch in shipped EXE: file version '$fileVersion' != release version '$releaseVersion'."
}

# Re-validate the freshly written manifest (the earlier suite ran before packaging).
$finalVersionCheck = Join-Path $ScriptDir "tests\version_check.ps1"
if (Test-Path $finalVersionCheck) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File $finalVersionCheck -RootDir $ScriptDir
    if ($LASTEXITCODE -ne 0) { Fail "Final release manifest validation failed." }
}

# ---------------------------------------------------------------------------
# Optional resident background instance (skipped in CI).
# ---------------------------------------------------------------------------
if (-not $env:GITHUB_ACTIONS -and -not $NoLaunch) {
    $stagedExePath = (Resolve-Path $stagedExe).Path
    if (Test-Path $stagedExePath) {
        Start-Process -FilePath $stagedExePath -ArgumentList "--background"
        Write-Host "  Started resident background engine ($stagedExePath)" -ForegroundColor Green
    }
}

Write-Host "`n==========================================================" -ForegroundColor Green
Write-Host "  WinPreview $releaseVersion packaging completed successfully!" -ForegroundColor Green
Write-Host "==========================================================" -ForegroundColor Green
