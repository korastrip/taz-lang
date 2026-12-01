@echo off
rem Builds build\taz.exe with MSVC. Run from a "Developer Command Prompt"
rem (or after vcvarsall.bat). Usage: build.bat [build-dir]
setlocal enabledelayedexpansion
set BUILD=%1
if "%BUILD%"=="" set BUILD=build
if not exist %BUILD%\obj mkdir %BUILD%\obj

set CFLAGS=/nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Isrc

rem 1. the embedding tool, then runtime\ and lib\tz\ as a C file
cl %CFLAGS% /Fo%BUILD%\obj\ /Fe%BUILD%\embed.exe src\tools\embed.c || exit /b 1
set FILES=
for %%f in (runtime\*.c runtime\*.h lib\tz\*.tz) do set FILES=!FILES! %%f
%BUILD%\embed.exe %BUILD%\embedded.c . !FILES! || exit /b 1

rem 2. the compiler
cl %CFLAGS% /Fo%BUILD%\obj\ /Fe%BUILD%\taz.exe ^
    src\util.c src\diag.c src\lexer.c src\parser.c src\types.c src\check.c ^
    src\codegen.c src\toml.c src\bind.c src\lsp.c src\sys.c src\main.c %BUILD%\embedded.c || exit /b 1
echo built %BUILD%\taz.exe
