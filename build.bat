@echo off
setlocal enabledelayedexpansion

echo =======================================================
echo Building WinPreview Native Release Engine
echo =======================================================

cd /d "%~dp0src"
call build.bat
if %ERRORLEVEL% neq 0 (
    echo [ERROR] Native build failed!
    exit /b %ERRORLEVEL%
)

cd /d "%~dp0"
if not exist "dist\WinPreview" mkdir "dist\WinPreview"
rem Purge stale runtime DLLs: a removed dependency (e.g. the GPL x265 encoder)
rem must not linger in dist and be loaded by the next local test run.
del /q "dist\WinPreview\*.dll" >nul 2>&1
copy /y "src\WinPreview.exe" "dist\WinPreview\WinPreview.exe" >nul
copy /y "src\pdfium.dll" "dist\WinPreview\pdfium.dll" >nul
copy /y "src\jxl\bin\*.dll" "dist\WinPreview\" >nul 2>&1
copy /y "src\webview2\WebView2Loader.dll" "dist\WinPreview\" >nul 2>&1
copy /y "src\7z.exe" "dist\WinPreview\7z.exe" >nul
copy /y "src\7z.dll" "dist\WinPreview\7z.dll" >nul
copy /y "src\*heif*.dll" "dist\WinPreview\" >nul 2>&1
copy /y "src\draco_bridge.dll" "dist\WinPreview\" >nul 2>&1
copy /y "src\libwinpthread*.dll" "dist\WinPreview\" >nul 2>&1
copy /y "src\libstdc++*.dll" "dist\WinPreview\" >nul 2>&1
copy /y "src\libgcc_s*.dll" "dist\WinPreview\" >nul 2>&1

echo.
echo [SUCCESS] WinPreview packaged in dist\WinPreview:
dir "dist\WinPreview"
