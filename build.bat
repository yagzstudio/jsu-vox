@echo off
setlocal
title JSU-VOX Derleyici
color 0B

where g++ >nul 2>&1
if errorlevel 1 (
    echo [HATA] g++ bulunamadi.
    echo        TDM-GCC veya MinGW-w64 kurup PATH'e ekleyin.
    pause
    exit /b 1
)

set FLAGS=-std=c++17 -O2 -DUNICODE -D_UNICODE -static -mwindows -I.. -lws2_32 -lole32 -luser32 -lwinmm

echo [1/3] VoxV1 - Vox Pro (tek cihaz) derleniyor...
pushd VoxV1
g++ main.cpp -o Vox.exe %FLAGS%
if errorlevel 1 goto :hata
popd

echo [2/3] VoxV2 - Vox Pro Multi (ag kesfi) derleniyor...
pushd VoxV2
g++ main.cpp -o VoxV2.exe %FLAGS%
if errorlevel 1 goto :hata
popd

echo [3/3] VoxV3 - Vox v3 Pro Multi (sahne + TTS + popup) derleniyor...
pushd VoxV3
g++ main.cpp -o VoxV3.exe %FLAGS%
if errorlevel 1 goto :hata
popd

echo.
echo ====================================================
echo Derleme tamamlandi!
echo   VoxV1\Vox.exe
echo   VoxV2\VoxV2.exe
echo   VoxV3\VoxV3.exe
echo ====================================================
pause
exit /b 0

:hata
echo.
echo [HATA] Derleme basarisiz oldu. Hata mesajini yukarida bulabilirsin.
popd
pause
exit /b 1
