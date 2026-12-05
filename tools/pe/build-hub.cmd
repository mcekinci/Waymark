@echo off
setlocal
rem Builds the x64 Waymark PE Hub (WaymarkPE.exe). Usage: build-hub.cmd work-folder output-exe
if "%~1"=="" exit /b 1
if not exist "%~f1\" exit /b 1
if "%~2"=="" exit /b 1
set "WAYMARK_HUB_WORK=%~f1"
set "WAYMARK_HUB_OUTPUT=%~f2"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" amd64 >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0..\.."
call tools\release\build-identity.cmd
rc /nologo /I resources %WAYMARK_IDENTITY_RC% /D WAYMARK_APP_ICON=\"icons/winpe.ico\" /D WAYMARK_ICON_GALLERY /D "WAYMARK_APP_NAME=\"Waymark PE Hub\"" /fo "%WAYMARK_HUB_WORK%\pe-hub.res" resources\app-icons.rc
if errorlevel 1 exit /b 2
cl /nologo /utf-8 /std:c++17 /MT /EHsc /O2 /W4 %WAYMARK_IDENTITY_CL% /Fo"%WAYMARK_HUB_WORK%\pe-hub.obj" src\pe_hub.cpp "%WAYMARK_HUB_WORK%\pe-hub.res" /link /subsystem:windows /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%WAYMARK_HUB_OUTPUT%"
exit /b %errorlevel%
