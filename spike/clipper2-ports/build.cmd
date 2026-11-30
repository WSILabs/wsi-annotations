@echo off
rem Build every harness into bin\ (run fetch_data.py first):
rem   harness_cpp-<version>.exe   C++ Clipper2, one per version in data\clipper2-<version> (MSVC /O2)
rem   harness_go.exe              go-clipper2, pinned in go\go.mod
rem   harness_rust.exe            the Rust options, pinned in rust\Cargo.toml (cargo on PATH or in
rem                               %USERPROFILE%\.cargo\bin)
setlocal enabledelayedexpansion
cd /d "%~dp0"
if not exist data\clipper2-2.0.1\src\clipper.engine.cpp (echo data\ is missing: run python fetch_data.py & exit /b 1)
if not exist bin mkdir bin

if defined VSCMD_VER goto :cpp
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_DIR=%%i"
if not defined VS_DIR (echo Visual Studio C++ tools not found & exit /b 1)
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VS_DIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

:cpp
for /d %%d in (data\clipper2-*) do (
  set "NAME=%%~nxd"
  set "VER=!NAME:clipper2-=!"
  if not exist bin\obj-!VER! mkdir bin\obj-!VER!
  cl /nologo /O2 /DNDEBUG /std:c++17 /EHsc /utf-8 /W1 /I%%d\include cpp\harness.cpp ^
     %%d\src\clipper.engine.cpp %%d\src\clipper.offset.cpp %%d\src\clipper.rectclip.cpp ^
     /Fobin\obj-!VER!\ /Febin\harness_cpp-!VER!.exe >bin\build-!VER!.log || (type bin\build-!VER!.log & exit /b 1)
  echo built bin\harness_cpp-!VER!.exe
)

pushd go
go build -o ..\bin\harness_go.exe . || (popd & exit /b 1)
popd
echo built bin\harness_go.exe

set "PATH=%PATH%;%USERPROFILE%\.cargo\bin"
pushd rust
cargo build --release --quiet || (popd & exit /b 1)
popd
copy /y rust\target\release\harness_rust.exe bin\ >nul
echo built bin\harness_rust.exe
