@echo off
setlocal enabledelayedexpansion

echo ========================================================
echo   cifrotronika VST3 - Windows x64 Build Script (CMake + MSVC)
echo ========================================================
echo.

if "%JUCE_DIR%"=="" (
    echo [!] JUCE_DIR environment variable not set.
    echo Searching for local JUCE installations...
    if exist "C:\JUCE" (
        set "JUCE_DIR=C:\JUCE"
    ) else if exist "%USERPROFILE%\JUCE" (
        set "JUCE_DIR=%USERPROFILE%\JUCE"
    ) else (
        echo [ERROR] JUCE not found. Please set JUCE_DIR or clone JUCE to C:\JUCE
        echo git clone --depth 1 https://github.com/juce-framework/JUCE.git C:\JUCE
        pause
        exit /b 1
    )
)

echo Using JUCE from: %JUCE_DIR%
echo.

if not exist build (
    mkdir build
)

cd build
cmake .. -G "Visual Studio 17 2022" -A x64 -DJUCE_DIR="%JUCE_DIR%"
if %errorlevel% neq 0 (
    echo [ERROR] CMake configuration failed.
    pause
    exit /b %errorlevel%
)

cmake --build . --config Release --target cifrotronika_VST3 cifrotronika_Standalone -j8
if %errorlevel% neq 0 (
    echo [ERROR] Build failed.
    pause
    exit /b %errorlevel%
)

echo.
echo ========================================================
echo   BUILD SUCCEEDED!
echo   VST3:       build\cifrotronika_artefacts\Release\VST3\cifrotronika.vst3
echo   Standalone: build\cifrotronika_artefacts\Release\Standalone\cifrotronika.exe
echo ========================================================
pause
