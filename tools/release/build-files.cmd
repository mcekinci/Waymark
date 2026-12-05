@echo off
rem Builds WayFile for one architecture (its Toolkit page is WaymarkFileManager.exe --toolkit). Usage: build-files.cmd X64^|X86 output-folder
setlocal
if "%~2"=="" (echo Usage: build-files.cmd X64^|X86 output-folder & exit /b 1)
set "VCARCH=amd64" & set "HEVA=/HIGHENTROPYVA"
if /i "%~1"=="X86" (set "VCARCH=x86" & set "HEVA=")
cd /d "%~dp0..\..\WaymarkFiles"
call "%~dp0build-identity.cmd"
set "OVERVIEW_DEFINITION="
set "OVERVIEW_SOURCE="
if not "%WAYMARK_PUBLIC_RELEASE%"=="1" if exist "src\private\system_overview.cpp" (
 set "OVERVIEW_DEFINITION=/DWAYMARK_SYSTEM_OVERVIEW"
 set "OVERVIEW_SOURCE=src\private\system_overview.cpp"
)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
set "FILE_OUT=%~2"
where cl >nul 2>nul
if errorlevel 1 (
  echo Open an x64 Native Tools Command Prompt for Visual Studio first.
  exit /b 1
)
if not exist "%FILE_OUT%" mkdir "%FILE_OUT%"
set "WAYMARK_BUILD_RESULT=0"
call :build_product FileManager
exit /b %WAYMARK_BUILD_RESULT%

:build_product
if defined WAYMARK_BUILD_RESULT if not "%WAYMARK_BUILD_RESULT%"=="0" exit /b
set "WAYMARK_DEFINITION="
if "%~1"=="Toolkit" set "WAYMARK_DEFINITION=/DWAYMARK_TOOLKIT_BUILD"
rc /nologo %WAYMARK_IDENTITY_RC% %WAYMARK_DEFINITION% /I resources /fo "%FILE_OUT%/waymark-%~1.res" resources\waymark.rc
if errorlevel 1 (set "WAYMARK_BUILD_RESULT=1" & exit /b)
rem Use the CRT startup so static C++ state is initialized before WaymarkEntry.
cl /nologo /utf-8 /std:c++17 /EHsc /O2 /W4 /MT /GS- /GR- /Oi- /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 %OVERVIEW_DEFINITION% %WAYMARK_DEFINITION% /Fo"%FILE_OUT%/" /Fe"%FILE_OUT%/Waymark%~1.exe" src\core.cpp src\transfer.cpp src\folder_sizes.cpp src\settings.cpp src\shell_integration.cpp src\archive_engine.cpp src\file_commands.cpp src\tools.cpp src\toolkit.cpp src\app.cpp %OVERVIEW_SOURCE% src\icons.cpp src\selftest.cpp "%FILE_OUT%/waymark-%~1.res" /link /MANIFEST:NO /SUBSYSTEM:WINDOWS,6.01 /DYNAMICBASE /NXCOMPAT %HEVA% /STACK:8388608 /SWAPRUN:CD /SWAPRUN:NET comctl32.lib gdi32.lib user32.lib kernel32.lib
if errorlevel 1 (set "WAYMARK_BUILD_RESULT=1" & exit /b)
set "WAYMARK_BUILD_RESULT=0"
echo Built "%FILE_OUT%/Waymark%~1.exe"
exit /b
