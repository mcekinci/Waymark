@echo off
rem Builds the standalone x64 raid-probe.exe on demand (not part of releases). Usage: raid-probe.cmd work-folder output-folder
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" amd64 >nul
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /DUNICODE /D_UNICODE /Fo"%~1\raid-probe.obj" /Fe"%~2\raid-probe.exe" "%~dp0..\..\WaymarkFiles\src\raid_probe.cpp"
exit /b %errorlevel%