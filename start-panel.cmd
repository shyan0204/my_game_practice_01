@echo off
setlocal
cd /d "%~dp0"
gcc -Wall -Wextra -Werror panel.c clicker.c recorder.c marker.c -o automouse.exe -municode -mwindows -lcomctl32 -lgdi32
if errorlevel 1 (
    echo.
    echo Build failed. Check GCC and close automouse.exe before rebuilding.
    pause
    exit /b 1
)
start "" "%~dp0automouse.exe"
