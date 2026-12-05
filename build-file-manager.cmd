@echo off
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else if /i "%ARCH%"=="ARM64" (set "VCARCH=amd64_arm64") else (exit /b 2)
if /i "%ARCH%"=="ARM64" (
 call tools\init-arm64-build.cmd
) else (
 call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
)
if errorlevel 1 exit /b 1
set "OUT=%CD%\build\Explorer\%ARCH%"
if defined WAYMARK_FIX_OUTPUT set "OUT=%WAYMARK_FIX_OUTPUT%\%ARCH%"
if not exist "%OUT%" mkdir "%OUT%"
pushd "%~dp0WaymarkFiles"
call "%~dp0tools\release\build-identity.cmd"
set "OVERVIEW_DEFINITION="
set "OVERVIEW_SOURCE="
if not "%WAYMARK_PUBLIC_RELEASE%"=="1" if exist "src\private\system_overview.cpp" (
 set "OVERVIEW_DEFINITION=/DWAYMARK_SYSTEM_OVERVIEW"
 set "OVERVIEW_SOURCE=src\private\system_overview.cpp"
)
set "OVERVIEW_OBJECT="
if defined OVERVIEW_SOURCE set OVERVIEW_OBJECT="%OUT%\system_overview.obj"
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /fo "%OUT%\files.res" resources\waymark.rc
if errorlevel 1 (popd & exit /b 1)
cl /nologo /utf-8 /std:c++17 /EHsc /O2 /W4 /MT /GS- /GR- /Oi- /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 %OVERVIEW_DEFINITION% /Fo"%OUT%\\" /Fe"%OUT%\WaymarkFileManager.exe" src\core.cpp src\transfer.cpp src\folder_sizes.cpp src\settings.cpp src\shell_integration.cpp src\archive_engine.cpp src\file_commands.cpp src\tools.cpp src\toolkit.cpp src\app.cpp %OVERVIEW_SOURCE% src\icons.cpp src\selftest.cpp "%OUT%\files.res" /link /ENTRY:wWinMainCRTStartup /SUBSYSTEM:WINDOWS /DYNAMICBASE /NXCOMPAT /STACK:8388608 comctl32.lib gdi32.lib user32.lib kernel32.lib libucrt.lib libvcruntime.lib
set "RESULT=%errorlevel%"
if not "%RESULT%"=="0" (popd & exit /b %RESULT%)
rc /nologo %WAYMARK_IDENTITY_RC% /D WAYMARK_UI_TEST /I resources /fo "%OUT%\files-test.res" resources\waymark.rc
if errorlevel 1 (popd & exit /b 1)
link /nologo /ENTRY:wWinMainCRTStartup /SUBSYSTEM:WINDOWS /DYNAMICBASE /NXCOMPAT /STACK:8388608 /out:"%OUT%\WaymarkFileManager-test.exe" "%OUT%\core.obj" "%OUT%\transfer.obj" "%OUT%\folder_sizes.obj" "%OUT%\settings.obj" "%OUT%\shell_integration.obj" "%OUT%\archive_engine.obj" "%OUT%\file_commands.obj" "%OUT%\tools.obj" "%OUT%\toolkit.obj" "%OUT%\app.obj" %OVERVIEW_OBJECT% "%OUT%\icons.obj" "%OUT%\selftest.obj" "%OUT%\files-test.res" comctl32.lib gdi32.lib user32.lib kernel32.lib libucrt.lib libvcruntime.lib
if errorlevel 1 (popd & exit /b 1)
cl /nologo /utf-8 /std:c++17 /EHsc /O2 /W4 /MT /GS- /GR- /Oi- /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601 %OVERVIEW_DEFINITION% /DWAYMARK_TOOLKIT_BUILD /c /Fo"%OUT%\app.obj" src\app.cpp
if errorlevel 1 (popd & exit /b 1)
rc /nologo %WAYMARK_IDENTITY_RC% /D WAYMARK_TOOLKIT_BUILD /I resources /fo "%OUT%\toolkit.res" resources\waymark.rc
if errorlevel 1 (popd & exit /b 1)
link /nologo /ENTRY:wWinMainCRTStartup /SUBSYSTEM:WINDOWS /DYNAMICBASE /NXCOMPAT /STACK:8388608 /out:"%OUT%\WaymarkToolkit.exe" "%OUT%\core.obj" "%OUT%\transfer.obj" "%OUT%\folder_sizes.obj" "%OUT%\settings.obj" "%OUT%\shell_integration.obj" "%OUT%\archive_engine.obj" "%OUT%\file_commands.obj" "%OUT%\tools.obj" "%OUT%\toolkit.obj" "%OUT%\app.obj" %OVERVIEW_OBJECT% "%OUT%\icons.obj" "%OUT%\selftest.obj" "%OUT%\toolkit.res" comctl32.lib gdi32.lib user32.lib kernel32.lib libucrt.lib libvcruntime.lib
set "RESULT=%errorlevel%"
if not "%RESULT%"=="0" (popd & exit /b %RESULT%)
cl /nologo /utf-8 /std:c++17 /EHsc /O2 /W4 /MT /Fo"%OUT%\archive_engine-tests.obj" tests\archive_engine_tests.cpp "%OUT%\archive_engine.obj" /link /SUBSYSTEM:CONSOLE /out:"%OUT%\archive_engine-tests.exe"
if errorlevel 1 (popd & exit /b 1)
cl /nologo /utf-8 /std:c++17 /EHsc /O2 /W4 /MT /Fo"%OUT%\archive_engine_recovery-tests.obj" tests\archive_engine_recovery_tests.cpp /link /SUBSYSTEM:CONSOLE /out:"%OUT%\archive_engine_recovery-tests.exe"
if errorlevel 1 (popd & exit /b 1)
popd
exit /b 0

