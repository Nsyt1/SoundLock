@echo off
setlocal
set MINGW=C:\mingw64\bin
set PATH=%MINGW%;%PATH%

echo Compiling resources...
windres.exe -c 65001 -i src\SoundLock.rc -o src\SoundLock.res -O coff
if errorlevel 1 exit /b 1

echo Compiling Sound Lock.exe...
g++.exe -std=c++17 -O2 -s -Wall -Wextra -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 -municode ^
    src\main.cpp src\AudioEngine.cpp src\Settings.cpp src\SoundLock.res ^
    -o _build_soundlock.exe ^
    -mwindows -static-libgcc -static-libstdc++ ^
    -lole32 -luuid -lcomctl32 -lcomdlg32 -lmsimg32 -lgdi32 -lgdiplus -ldwmapi -luser32 -ladvapi32 -lshell32
if errorlevel 1 exit /b 1

move /Y _build_soundlock.exe "Sound Lock.exe" >nul
if errorlevel 1 exit /b 1

echo Build succeeded: Sound Lock.exe
endlocal
