@echo off
REM Builds and installs Canopy Keys on Windows: VST3 (Ableton, Studio One, Cubase, Reaper, FL Studio...) and the standalone app.
REM Right-click this file and choose "Run as administrator" (needed to copy the VST3 into Program Files).
REM First run takes 10-20 minutes.
setlocal
cd /d "%~dp0"

echo ============================================================
echo   Canopy Keys - Windows build
echo ============================================================

REM 1. Visual Studio 2022 Build Tools (free). Installs the C++ compiler + CMake if missing.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
)
if "%VSPATH%"=="" (
    echo Installing Visual Studio 2022 Build Tools with the C++ workload. Accept the prompts, wait for it to finish,
    echo then run this file again.
    powershell -Command "Invoke-WebRequest -Uri 'https://aka.ms/vs/17/release/vs_BuildTools.exe' -OutFile '%TEMP%\vs_BuildTools.exe'"
    "%TEMP%\vs_BuildTools.exe" --passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --add Microsoft.VisualStudio.Component.VC.CMake.Project
    echo Build Tools installed. Please run this file again.
    pause
    exit /b 0
)
echo Using Visual Studio at %VSPATH%
call "%VSPATH%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
where cmake >nul 2>nul || set "PATH=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%PATH%"
where cmake >nul 2>nul || ( echo CMake not found. Install it from https://cmake.org/download/ and run again. & pause & exit /b 1 )

REM 2. JUCE framework, downloaded once into .\JUCE (reused from ..\canopy-pads if you built that already)
if not exist "JUCE\CMakeLists.txt" (
    if exist "..\canopy-pads\JUCE\CMakeLists.txt" (
        echo Reusing the JUCE checkout from ..\canopy-pads
        mklink /J JUCE "..\canopy-pads\JUCE" >nul
    ) else (
        echo Downloading JUCE 8.0.4 ^(about 100 MB^)...
        if exist JUCE rmdir /s /q JUCE
        powershell -Command "Invoke-WebRequest -Uri 'https://github.com/juce-framework/JUCE/archive/refs/tags/8.0.4.zip' -OutFile '%TEMP%\juce.zip'"
        powershell -Command "Expand-Archive -Force '%TEMP%\juce.zip' '%TEMP%\juce-unzip'"
        move "%TEMP%\juce-unzip\JUCE-8.0.4" JUCE >nul
        rmdir /s /q "%TEMP%\juce-unzip"
        del "%TEMP%\juce.zip"
    )
)

REM 3. ASIO SDK (optional, gives the lowest latency with an audio interface). Steinberg doesn't allow
REM    redistributing it, so we download it straight from them into .\ASIOSDK. Skip = WASAPI only.
if not exist "ASIOSDK\common\iasiodrv.h" (
    echo.
    echo ASIO gives the lowest latency with an audio interface. The SDK comes from Steinberg ^(free, their licence^).
    set /p ASIOYN="Download the ASIO SDK now? [Y/n] "
    if /i not "%ASIOYN%"=="n" (
        powershell -Command "Invoke-WebRequest -Uri 'https://www.steinberg.net/asiosdk' -OutFile '%TEMP%\asiosdk.zip'"
        powershell -Command "Expand-Archive -Force '%TEMP%\asiosdk.zip' '%TEMP%\asiosdk-unzip'"
        for /d %%d in ("%TEMP%\asiosdk-unzip\asiosdk*") do move "%%d" ASIOSDK >nul
        rmdir /s /q "%TEMP%\asiosdk-unzip" 2>nul
        del "%TEMP%\asiosdk.zip" 2>nul
        if exist "ASIOSDK\common\iasiodrv.h" (echo ASIO SDK ready.) else (echo Could not fetch the ASIO SDK - building without ASIO. Download it from steinberg.net/asiosdk, unzip as .\ASIOSDK and rebuild to add it.)
    )
)

REM 4. Build (Release, 64-bit)
echo Building... this is the slow part.
cmake -B build -G "Visual Studio 17 2022" -A x64
if errorlevel 1 ( echo CMake configuration failed. & pause & exit /b 1 )
cmake --build build --config Release --target CanopyKeys_VST3 CanopyKeys_Standalone
if errorlevel 1 ( echo Build failed - scroll up for the error. & pause & exit /b 1 )

REM 5. Install.
set "APPDIR=%LOCALAPPDATA%\Programs\Canopy Keys"
mkdir "%APPDIR%" 2>nul
copy /y "build\CanopyKeys_artefacts\Release\Standalone\Canopy Keys.exe" "%APPDIR%\" >nul
echo Copying VST3 to Program Files...
if exist "%ProgramFiles%\Common Files\VST3\Canopy Keys.vst3" rmdir /s /q "%ProgramFiles%\Common Files\VST3\Canopy Keys.vst3"
xcopy /e /i /y "build\CanopyKeys_artefacts\Release\VST3\Canopy Keys.vst3" "%ProgramFiles%\Common Files\VST3\Canopy Keys.vst3" >nul || echo Could not copy the VST3 - run this file as administrator, or copy build\CanopyKeys_artefacts\Release\VST3\Canopy Keys.vst3 to "C:\Program Files\Common Files\VST3" yourself.
powershell -Command "$s=(New-Object -ComObject WScript.Shell).CreateShortcut([Environment]::GetFolderPath('Desktop')+'\Canopy Keys.lnk'); $s.TargetPath='%APPDIR%\Canopy Keys.exe'; $s.Save()"

echo.
echo ============================================================
echo   Done!
echo   App:   %APPDIR%\Canopy Keys.exe  (shortcut on your Desktop)
echo   VST3:  C:\Program Files\Common Files\VST3\Canopy Keys.vst3
echo.
echo   For Canopy Link on Windows, install loopMIDI (free) and create a port called "Canopy Link".
echo ============================================================
pause
