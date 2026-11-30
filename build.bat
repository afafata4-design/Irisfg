@echo off
rem Run from "x64 Native Tools Command Prompt for VS" (needs Visual Studio with Desktop C++ and CMake)
cmake -B build -A x64 || exit /b 1
cmake --build build --config Release || exit /b 1
echo.
echo Done: build\Release\irisfg.exe  (keep frame.hlsl next to it)
pause
