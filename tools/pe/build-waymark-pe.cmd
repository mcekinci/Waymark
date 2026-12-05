@echo off
setlocal DisableDelayedExpansion
rem Run from an elevated Windows Command Prompt for a real build.
set "WAYMARK_PE_INTERACTIVE="
if "%~1"=="" set "WAYMARK_PE_INTERACTIVE=1"
where py.exe >nul 2>&1
if errorlevel 1 goto python
py -3 -c "import sys; sys.exit(sys.version_info < (3, 11))" >nul 2>&1
if errorlevel 1 goto python
py -3 "%~dp0build_waymark_pe.py" %*
goto done
:python
where python.exe >nul 2>&1
if errorlevel 1 goto missing
python -c "import sys; sys.exit(sys.version_info < (3, 11))" >nul 2>&1
if errorlevel 1 goto missing
python "%~dp0build_waymark_pe.py" %*
goto done
:missing
echo Install Python 3.11 or later and add it to PATH. https://www.python.org/downloads/windows/
cmd /d /c exit 1
:done
set "WAYMARK_PE_RESULT=%errorlevel%"
if defined WAYMARK_PE_INTERACTIVE pause
exit /b %WAYMARK_PE_RESULT%
