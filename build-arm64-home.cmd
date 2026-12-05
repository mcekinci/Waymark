@echo off
setlocal
cd /d "%~dp0"
if "%~1"=="" exit /b 2
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
set "OUT=%~f1"
if exist "%OUT%" exit /b 2
mkdir "%OUT%"
call tools\init-arm64-build.cmd
if errorlevel 1 exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_ICON_GALLERY /fo "%OUT%\home.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/support.ico\" /D WAYMARK_ICON_GALLERY /D "WAYMARK_APP_NAME=\"Waymark Support Tools\"" /fo "%OUT%\support.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/events.ico\" /D WAYMARK_ICON_GALLERY /D "WAYMARK_APP_NAME=\"Waymark Event Log\"" /fo "%OUT%\job.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
set "CXX=/nologo /std:c++17 /utf-8 /EHsc /MT /O1 /W4 /wd4191"
cl %CXX% /WX /c src\desktop_info_core.cpp /Fo"%OUT%\desktop-provider.obj"
if errorlevel 1 exit /b 1
cl %CXX% /DWAYMARK_NATIVE_PROCESSES /Fo"%OUT%\home.obj" src\waymark_home.cpp "%OUT%\desktop-provider.obj" "%OUT%\home.res" /link /subsystem:windows /delayload:winhttp.dll /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkHome.exe"
if errorlevel 1 exit /b 1
link /nologo "%OUT%\home.obj" "%OUT%\desktop-provider.obj" "%OUT%\home.res" /subsystem:windows /delayload:winhttp.dll /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkHome-preview.exe"
if errorlevel 1 exit /b 1
cl %CXX% /Fo"%OUT%\job.obj" src\waymark_job.cpp "%OUT%\job.res" /link /subsystem:windows /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkJob.exe"
if errorlevel 1 exit /b 1
cl %CXX% /Fo"%OUT%\support.obj" src\support_tools.cpp "%OUT%\support.res" /link /subsystem:windows /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkSupport.exe"
exit /b %errorlevel%
