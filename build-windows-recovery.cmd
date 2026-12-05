@echo off
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
if not exist "build\Recovery\%ARCH%" mkdir "build\Recovery\%ARCH%"
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/windows.ico\" /D WAYMARK_ICON_GALLERY /D "WAYMARK_APP_NAME=\"Waymark Windows Recovery\"" /fo "build\Recovery\%ARCH%\icons.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O1 /MT /EHsc /W4 /wd4191 /Fo"build\Recovery\%ARCH%\windows-recovery.obj" src\windows_recovery.cpp "build\Recovery\%ARCH%\icons.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"build\Recovery\%ARCH%\WaymarkWindowsRecovery.exe"
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O1 /MT /EHsc /W4 /Fo"build\Recovery\%ARCH%\windows-recovery-tests.obj" tests\windows_recovery_tests.cpp /link /dynamicbase /nxcompat /out:"build\Recovery\%ARCH%\windows-recovery-tests.exe"
if errorlevel 1 exit /b 1
"build\Recovery\%ARCH%\windows-recovery-tests.exe"
exit /b %errorlevel%
