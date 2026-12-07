@echo off
rem Sets up the Visual C++ build environment: call "<this file>" x86 | amd64 | amd64_arm64 ...
rem Finds vcvarsall.bat through vswhere (any Visual Studio 2022 or later edition with the C++ tools),
rem then falls back to the default Build Tools folder. No setlocal: the caller needs the environment.
set "WAYMARK_VCVARS="
rem Visual Studio's documented switch to skip its telemetry helper (vctip.exe), which can outlive the build and hold it open.
set "VSCMD_SKIP_SENDTELEMETRY=1"
set "WAYMARK_VSINSTALLER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
if not exist "%WAYMARK_VSINSTALLER%\vswhere.exe" goto fallback
for /f "usebackq delims=" %%i in (`""%%WAYMARK_VSINSTALLER%%\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath"`) do if exist "%%~i\VC\Auxiliary\Build\vcvarsall.bat" set "WAYMARK_VCVARS=%%~i\VC\Auxiliary\Build\vcvarsall.bat"
:fallback
if not defined WAYMARK_VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" set "WAYMARK_VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if not defined WAYMARK_VCVARS (
 echo Visual C++ build tools were not found. Install Visual Studio 2022 Build Tools with "Desktop development with C++". 1>&2
 exit /b 1
)
call "%WAYMARK_VCVARS%" %*
