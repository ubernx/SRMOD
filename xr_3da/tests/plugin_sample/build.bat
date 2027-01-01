@echo off
rem Builds the sample plug-in of the demo editor: intermediate\srm_tests_bin\plugin_sample\srm_verificator.dll, the name
rem that the game looks for. The compiler is found as in build_srm_test.bat.
setlocal
set "HERE=%~dp0"
set "OUT=%~dp0..\..\..\intermediate\srm_tests_bin\plugin_sample"
if /i "%VSCMD_ARG_TGT_ARCH%"=="x86" goto compile
set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if defined TAS_VCVARS32 set "VCVARS=%TAS_VCVARS32%"
if defined SRM_VCVARS32 set "VCVARS=%SRM_VCVARS32%"
if not exist "%VCVARS%" (echo plugin_sample: no compiler: "%VCVARS%" & exit /b 3)
call "%VCVARS%" >nul 2>nul
:compile
if not exist "%OUT%" mkdir "%OUT%"
pushd "%HERE%"
cl /nologo /LD /MT /O2 /W4 plugin_sample.c /Fo"%OUT%\\" /Fe"%OUT%\srm_verificator.dll" /link /DEF:plugin_sample.def user32.lib
set "RESULT=%errorlevel%"
popd
exit /b %RESULT%
