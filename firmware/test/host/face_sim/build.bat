@echo off
setlocal
set CLANG="C:\Program Files\LLVM\bin\clang++.exe"
set SRC1=host_canvas.cpp
set SRC2=host_face.cpp
set OUT=face_sim.exe
set RAYLIB_DIR=raylib_msvc/raylib-6.2_win64_msvc16

%CLANG% -std=c++17 -O2 -Wall -Wextra -Wshadow -Werror=return-type -Wno-unused-parameter ^
  -I"..\..\..\src" ^
  -I"..\..\..\lib\RoboEyes\src" ^
  -I"%RAYLIB_DIR%\include" ^
  %SRC1% %SRC2% ^
  "%RAYLIB_DIR%\lib\raylib.lib" ^
  -lopengl32 ^
  -lgdi32 ^
  -lwinmm ^
  -luser32 ^
  -lshell32 ^
  -o %OUT%

if %ERRORLEVEL% equ 0 (
  echo BUILD SUCCESS
  echo Copying raylib.dll next to executable...
  copy "%RAYLIB_DIR%\lib\raylib.dll" raylib.dll
) else (
  echo BUILD FAILED
)

endlocal
