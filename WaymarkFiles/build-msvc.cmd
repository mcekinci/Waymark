@echo off
setlocal
cd /d "%~dp0"
call "%~dp0..\tools\release\build-identity.cmd"
set "OVERVIEW_DEFINITION="
set "OVERVIEW_SOURCE="
if not "%WAYMARK_PUBLIC_RELEASE%"=="1" if exist "src\private\system_overview.cpp" (
 set "OVERVIEW_DEFINITION=/DWAYMARK_SYSTEM_OVERVIEW"
 set "OVERVIEW_SOURCE=src\private\system_overview.cpp"
)
where cl >nul 2>nul
if errorlevel 1 (
  echo Open an x64 Native Tools Command Prompt for Visual Studio first.
  exit /b 1
)
if not exist build mkdir build
set "WAYMARK_BUILD_RESULT=0"
for %%P in (FileManager) do call :build_product %%P
exit /b %WAYMARK_BUILD_RESULT%

:build_product
if defined WAYMARK_BUILD_RESULT if not "%WAYMARK_BUILD_RESULT%"=="0" exit /b
set "WAYMARK_DEFINITION="
if "%~1"=="Toolkit" set "WAYMARK_DEFINITION=/DWAYMARK_TOOLKIT_BUILD"
rc /nologo %WAYMARK_IDENTITY_RC% %WAYMARK_DEFINITION% /I resources /fo build\waymark-%~1.res resources\waymark.rc
if errorlevel 1 (set "WAYMARK_BUILD_RESULT=1" & exit /b)
rem Use the CRT startup so static C++ state is initialized before WaymarkEntry.
cl /nologo /utf-8 /std:c++17 /EHsc /O2 /W4 /MT /GS- /GR- /Oi- /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 %OVERVIEW_DEFINITION% %WAYMARK_DEFINITION% /Fo:build\ /Febuild\Waymark%~1.exe src\core.cpp src\transfer.cpp src\folder_sizes.cpp src\settings.cpp src\shell_integration.cpp src\archive_engine.cpp src\file_commands.cpp src\tools.cpp src\toolkit.cpp src\app.cpp %OVERVIEW_SOURCE% src\icons.cpp src\selftest.cpp build\waymark-%~1.res /link /MANIFEST:NO /SUBSYSTEM:WINDOWS,6.01 /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /STACK:8388608 /SWAPRUN:CD /SWAPRUN:NET comctl32.lib gdi32.lib user32.lib kernel32.lib
if errorlevel 1 (set "WAYMARK_BUILD_RESULT=1" & exit /b)
set "WAYMARK_BUILD_RESULT=0"
echo Built build\Waymark%~1.exe
exit /b
