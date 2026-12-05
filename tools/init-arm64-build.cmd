@echo off
rem Configure the installed cross tools or a private, matching MSVC ARM64 toolset.
if not defined WAYMARK_ARM64_TOOLSET (
 call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" amd64_arm64 >nul
 exit /b
)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" amd64 >nul
if errorlevel 1 exit /b 1
for %%P in ("%WAYMARK_ARM64_TOOLSET%") do set "WAYMARK_ARM64_TOOLSET=%%~fP"
if not exist "%WAYMARK_ARM64_TOOLSET%\bin\Hostx64\arm64\cl.exe" exit /b 2
if not exist "%WAYMARK_ARM64_TOOLSET%\bin\Hostx64\arm64\link.exe" exit /b 2
if not exist "%WAYMARK_ARM64_TOOLSET%\lib\arm64\libcmt.lib" exit /b 2
if not exist "%WAYMARK_ARM64_TOOLSET%\lib\arm64\libcpmt.lib" exit /b 2
if not exist "%WAYMARK_ARM64_TOOLSET%\lib\arm64\oldnames.lib" exit /b 2
if not exist "%WindowsSdkDir%Lib\%WindowsSDKVersion%um\arm64\kernel32.lib" exit /b 2
if not exist "%UniversalCRTSdkDir%Lib\%UCRTVersion%\ucrt\arm64\libucrt.lib" exit /b 2
set "PATH=%WAYMARK_ARM64_TOOLSET%\bin\Hostx64\arm64;%PATH%"
set "LIB=%WAYMARK_ARM64_TOOLSET%\lib\arm64;%WindowsSdkDir%Lib\%WindowsSDKVersion%um\arm64;%UniversalCRTSdkDir%Lib\%UCRTVersion%\ucrt\arm64"
set "LIBPATH=%LIB%"
set "VSCMD_ARG_TGT_ARCH=arm64"
exit /b 0
