@echo off
setlocal
rem Builds the x64 native Waymark PE Builder (WaymarkPEBuilder.exe). Usage: build-pe-builder.cmd work-folder output-exe
if "%~1"=="" exit /b 1
if not exist "%~f1\" exit /b 1
if "%~2"=="" exit /b 1
set "WAYMARK_PEB_WORK=%~f1"
set "WAYMARK_PEB_OUTPUT=%~f2"
call "%~dp0..\vcvars.cmd" amd64 >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0..\.."
call tools\release\build-identity.cmd
rc /nologo /I resources %WAYMARK_IDENTITY_RC% /D WAYMARK_APP_ICON=\"icons/winpe.ico\" /D "WAYMARK_APP_NAME=\"Waymark PE Builder\"" /fo "%WAYMARK_PEB_WORK%\pe-builder.res" resources\app-icons.rc
if errorlevel 1 exit /b 2
rem asInvoker: Waymark (already administrator) starts it; started alone it explains and stops. dependentloadflag 0x800: DLLs load from System32 only.
cl /nologo /utf-8 /std:c++17 /MT /EHsc /O1 /W4 /WX %WAYMARK_IDENTITY_CL% /Fo"%WAYMARK_PEB_WORK%\pe-builder.obj" src\pe_builder.cpp "%WAYMARK_PEB_WORK%\pe-builder.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /dependentloadflag:0x800 /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%WAYMARK_PEB_OUTPUT%"
exit /b %errorlevel%
