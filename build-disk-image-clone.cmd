@echo off
setlocal
cd /d "%~dp0"
set "IMAGEARCH=%~1"
if /i "%IMAGEARCH%"=="X64" (set "VCARCH=amd64") else if /i "%IMAGEARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
if not exist "build\RepairUI\Apps\Support\%IMAGEARCH%" mkdir "build\RepairUI\Apps\Support\%IMAGEARCH%"
if not exist "build\%IMAGEARCH%" mkdir "build\%IMAGEARCH%"
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/image.ico\" /D WAYMARK_ICON_GALLERY /D "WAYMARK_APP_NAME=\"WayDisk\"" /fo "build\%IMAGEARCH%\icons.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /W4 /Fo"build\%IMAGEARCH%\disk-image-clone.obj" src\disk_image_clone.cpp "build\%IMAGEARCH%\icons.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:no /manifestinput:resources\root.manifest /out:"build\RepairUI\Apps\Support\%IMAGEARCH%\WaymarkDiskImageClone.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /W4 /Fo"build\%IMAGEARCH%\disk-image-tests.obj" tests\disk_image_clone_tests.cpp /link /subsystem:console /dynamicbase /nxcompat /out:"build\%IMAGEARCH%\disk-image-clone-tests.exe"
if errorlevel 1 exit /b 1
"build\%IMAGEARCH%\disk-image-clone-tests.exe" "build\ImageEngineTests-%IMAGEARCH%"
exit /b %errorlevel%
