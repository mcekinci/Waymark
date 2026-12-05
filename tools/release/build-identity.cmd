@echo off
rem Flags consumed by the resource compiler and Setup's C++ build.
set "WAYMARK_IDENTITY_RC="
set "WAYMARK_IDENTITY_CL="
if "%WAYMARK_PUBLIC_RELEASE%"=="1" (
 set "CL=%CL% /DWAYMARK_PUBLIC_BUILD"
 exit /b 0
)
if exist "%~dp0..\..\resources\publisher_private.hpp" (
 set "WAYMARK_IDENTITY_RC=/D WAYMARK_PRIVATE_IDENTITY"
 set "WAYMARK_IDENTITY_CL=/DWAYMARK_PRIVATE_IDENTITY"
)
exit /b 0
