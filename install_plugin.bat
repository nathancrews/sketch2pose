@echo off
setlocal
set "SRC=D:\Projects\sketch2pose\cpp_plugin\build\RelWithDebInfo\dsp_sketch2pose.dll"
set "DST=C:\Program Files\DAZ 3D\DAZStudio6\plugins\dsp_sketch2pose.dll"

if not exist "%SRC%" (
    echo [ERROR] Built DLL not found at: "%SRC%"
    pause
    exit /b 1
)

net session >nul 2>&1
if %errorLevel% neq 0 (
    echo Requesting Administrator permission to copy dsp_sketch2pose.dll into DAZ Studio 6 plugins...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs -Wait"
    exit /b %errorLevel%
)

copy /Y "%SRC%" "%DST%"
if %errorLevel% equ 0 (
    echo.
    echo [SUCCESS] Installed dsp_sketch2pose.dll to:
    echo   "%DST%"
    echo.
    echo Please restart DAZ Studio 6, then open: Window ^> Panes ^(Tabs^) ^> Sketch2Pose AI Host
) else (
    echo.
    echo [ERROR] Failed to copy dsp_sketch2pose.dll ^(is DAZ Studio 6 currently running and locking it?^).
)
pause
