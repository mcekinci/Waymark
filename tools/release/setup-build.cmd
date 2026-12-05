@echo off
rem Builds Waymark Setup and its uninstaller from a packed payload, plus asInvoker test copies
rem (setup-test / uninstall-test) that install only into a --test-root folder. Version info comes from resources\version.rc2.
rem Usage (release.ps1): setup-build.cmd <output folder> <packed payload folder>
setlocal
cd /d "%~dp0..\.."
if "%~2"=="" (echo Usage: setup-build.cmd output-folder packed-folder & exit /b 1)
set "OUT=%~1\"
set "PAY=%~2"
set "ROOTF=%CD:\=/%"
set "OUTF=%OUT:\=/%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1
call "%~dp0build-identity.cmd" || exit /b 1
set "CL_FLAGS=%WAYMARK_IDENTITY_CL% /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /W4 /wd4191 /I %PAY%"
> "%OUT%icon.rc" echo 1 ICON "%ROOTF%/resources/icons/waymark.ico"
>>"%OUT%icon.rc" echo #include "%ROOTF%/resources/version.rc2"
rc /nologo %WAYMARK_IDENTITY_RC% /fo "%OUT%icon.res" "%OUT%icon.rc" || exit /b 1
set "ADMIN=/manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'""
set "USER=/manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'""
cl %CL_FLAGS% /DFAST_UNINSTALL /Fo"%OUT%uninstall.obj" /Fe"%OUT%Uninstall Waymark.exe" src\fast_bootstrap.cpp "%OUT%icon.res" /link /subsystem:windows %ADMIN% /dynamicbase /nxcompat || exit /b 1
rem Trusted Signing (tools\sign_files.py; skipped with a warning when not configured): the uninstaller before Setup embeds it.
python tools\sign_files.py "%OUT%Uninstall Waymark.exe" || exit /b 1
> "%OUT%setup.rc" echo 1 ICON "%ROOTF%/resources/icons/waymark.ico"
>>"%OUT%setup.rc" echo 300 RCDATA "%OUTF%Uninstall Waymark.exe"
>>"%OUT%setup.rc" echo #include "%ROOTF%/resources/version.rc2"
rc /nologo %WAYMARK_IDENTITY_RC% /D WAYMARK_SETUP /fo "%OUT%setup.res" "%OUT%setup.rc" || exit /b 1
cl %CL_FLAGS% /DFAST_SETUP /Fo"%OUT%setup.obj" /Fe"%OUT%Waymark-Setup.exe" src\fast_bootstrap.cpp "%OUT%setup.res" %PAY%\payload.res /link /subsystem:windows %ADMIN% /dynamicbase /nxcompat || exit /b 1
python tools\sign_files.py "%OUT%Waymark-Setup.exe" || exit /b 1
rem test copies: no elevation, so tests never touch Program Files or HKLM
cl %CL_FLAGS% /DFAST_UNINSTALL /Fo"%OUT%uninstall-test.obj" /Fe"%OUT%uninstall-test.exe" src\fast_bootstrap.cpp "%OUT%icon.res" /link /subsystem:windows %USER% || exit /b 1
> "%OUT%setup-test.rc" echo 1 ICON "%ROOTF%/resources/icons/waymark.ico"
>>"%OUT%setup-test.rc" echo 300 RCDATA "%OUTF%uninstall-test.exe"
>>"%OUT%setup-test.rc" echo #include "%ROOTF%/resources/version.rc2"
rc /nologo %WAYMARK_IDENTITY_RC% /D WAYMARK_SETUP /fo "%OUT%setup-test.res" "%OUT%setup-test.rc" || exit /b 1
cl %CL_FLAGS% /DFAST_SETUP /Fo"%OUT%setup-test.obj" /Fe"%OUT%setup-test.exe" src\fast_bootstrap.cpp "%OUT%setup-test.res" %PAY%\payload.res /link /subsystem:windows %USER% || exit /b 1
echo release build ok
