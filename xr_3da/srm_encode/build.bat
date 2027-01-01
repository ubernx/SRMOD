@echo off
rem Builds binaries\Release\srm_encode.exe (64 bit) from srm_encode.vcxproj, without the solution.
rem
rem   cmd //c "xr_3da\\srm_encode\\build.bat [further MSBuild arguments]"
rem
rem The compiler environment is vcvars64.bat of Visual Studio 2022 Community, or the file named by SRM_VCVARS64.
rem Exit code: that of MSBuild, 3 when there is no compiler.
setlocal
set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if defined SRM_VCVARS64 set "VCVARS=%SRM_VCVARS64%"
if not exist "%VCVARS%" goto nocompiler
call "%VCVARS%" >nul 2>nul
where msbuild >nul 2>nul
if errorlevel 1 goto nocompiler
msbuild "%~dp0srm_encode.vcxproj" -p:Configuration=Release -p:Platform=x64 -v:m -nologo %*
exit /b %errorlevel%

:nocompiler
echo srm_encode: no compiler: "%VCVARS%" is missing or did not set up msbuild; set SRM_VCVARS64 to the full path of vcvars64.bat
exit /b 3
