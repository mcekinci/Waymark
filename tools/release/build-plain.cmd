@echo off
setlocal
cd /d "%~dp0..\.."
set "OUT=%~f1"
if "%~1"=="" exit /b 2
if not exist "%OUT%\" exit /b 2
call "%~dp0..\vcvars.cmd" x86 >nul
if errorlevel 1 exit /b 1
call tools\release\build-identity.cmd || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_PLAIN_STARTER /fo "%OUT%\plain.res" resources\root.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /O1 /MT /W4 /wd4191 /Fo"%OUT%\plain.obj" src\plain_portable.cpp "%OUT%\plain.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\Plain-Waymark.exe" shell32.lib user32.lib
if errorlevel 1 exit /b 1
python tools\launch_catalog.py --plain "%OUT%\Plain-Waymark.exe"
exit /b %errorlevel%
