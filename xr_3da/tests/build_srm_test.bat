@echo off
rem Builds one standalone test or tool of the srm demo system with the Visual C++ command line compiler.
rem
rem   build_srm_test.bat <name> [extra cl arguments]
rem
rem compiles xr_3da\tests\<name>.cpp into intermediate\srm_tests_bin\<name>\<name>.exe and returns the exit
rem code of the compiler. Every test has a folder of its own, so several tests can be built at the same time.
rem The only include path is xr_3da: srm code must not need anything of the TAS editor (spec C.6). The
rem command, run in xr_3da\tests, is
rem
rem   cl /nologo /EHsc /W4 /std:c++17 /I.. <name>.cpp [extra] /Fo<out>\ /Fe<out>\<name>.exe /link gdi32.lib user32.lib bcrypt.lib
rem
rem Further source files are named relative to xr_3da\tests, for example
rem
rem   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_crypto_test ../srm_demo/crypto/SrmSha256.cpp"
rem
rem Every test of code that also runs in the game is built twice, the second time with the arithmetic of the
rem game (the extra argument "/arch:SSE /fp:fast /DSRM_TEST_X87_24", and the test sets the x87 precision to 24
rem bits when SRM_TEST_X87_24 is defined). Set SRM_TEST_OUT to another folder name to keep both.
rem
rem The compiler environment is vcvars32.bat of Visual Studio 2022 Community, or the file named by SRM_VCVARS32
rem or TAS_VCVARS32.
setlocal
set "NAME=%~1"
if not defined NAME goto usage
set "TESTS=%~dp0"
set "SUB=%NAME%"
if defined SRM_TEST_OUT set "SUB=%SRM_TEST_OUT%"
set "OUT=%~dp0..\..\intermediate\srm_tests_bin\%SUB%"
if not exist "%TESTS%%NAME%.cpp" goto nosource

rem Everything after the name, untouched (see build_test.bat).
set "EXTRA=%*"
call set "EXTRA=%%EXTRA:*%NAME%=%%"
if not defined EXTRA goto environment
if "%~1"==%1 set "EXTRA=%EXTRA:~1%"

:environment
if /i "%VSCMD_ARG_TGT_ARCH%"=="x86" goto compile
set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if defined TAS_VCVARS32 set "VCVARS=%TAS_VCVARS32%"
if defined SRM_VCVARS32 set "VCVARS=%SRM_VCVARS32%"
if not exist "%VCVARS%" goto nocompiler
call "%VCVARS%" >nul 2>nul
where cl >nul 2>nul
if errorlevel 1 goto nocompiler

:compile
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OUT%" goto nofolder
pushd "%TESTS%"
cl /nologo /EHsc /W4 /std:c++17 /I.. "%NAME%.cpp" %EXTRA% /Fo"%OUT%\\" /Fe"%OUT%\%NAME%.exe" /link gdi32.lib user32.lib bcrypt.lib
set "RESULT=%errorlevel%"
popd
exit /b %RESULT%

:usage
echo usage: build_srm_test.bat ^<name^> [extra cl arguments]
echo builds xr_3da\tests\^<name^>.cpp into intermediate\srm_tests_bin\^<name^>\^<name^>.exe
exit /b 2

:nosource
echo build_srm_test: there is no "%TESTS%%NAME%.cpp"
exit /b 2

:nocompiler
echo build_srm_test: no compiler: "%VCVARS%" is missing or did not set up cl; set SRM_VCVARS32 to the full path of vcvars32.bat
exit /b 3

:nofolder
echo build_srm_test: cannot create "%OUT%"
exit /b 3
