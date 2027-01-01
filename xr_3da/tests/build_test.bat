@echo off
rem Builds one standalone test or tool of xr_3da\tests with the Visual C++ command line compiler.
rem
rem   build_test.bat <name> [extra cl arguments]
rem
rem compiles xr_3da\tests\<name>.cpp into intermediate\tas_tests_bin\<name>.exe and returns the
rem exit code of the compiler. The object files go to the same folder, which git ignores. The
rem command, run in xr_3da\tests, is
rem
rem   cl /nologo /EHsc /W4 /I.. /I..\xrGame\tas_editor <name>.cpp [extra] /Fo<out>\ /Fe<out>\<name>.exe /link gdi32.lib user32.lib
rem
rem The script can be called from any folder. <name> is the file name without ".cpp" and without
rem spaces. The extra arguments reach the compiler as they were typed: they may hold spaces inside
rem quotes and "=" signs, and a later /W3 overrides the /W4. Further source files are named
rem relative to xr_3da\tests.
rem
rem From Git Bash, at the root of the repository:
rem
rem   cmd //c "xr_3da\\tests\\build_test.bat tas_core_math_test" && intermediate/tas_tests_bin/tas_core_math_test.exe
rem
rem The compiler environment is the one of vcvars32.bat of the Visual Studio Build Tools. Set
rem TAS_VCVARS32 to the full path of another vcvars32.bat when they are installed elsewhere. In a
rem 32-bit developer command prompt the environment that is already there is used.
setlocal
set "NAME=%~1"
if not defined NAME goto usage
set "TESTS=%~dp0"
set "OUT=%~dp0..\..\intermediate\tas_tests_bin"
if not exist "%TESTS%%NAME%.cpp" goto nosource

rem Everything after the name, untouched. The numbered parameters cannot be used for this: the
rem command processor splits them at "=", "," and ";" as well as at spaces.
set "EXTRA=%*"
call set "EXTRA=%%EXTRA:*%NAME%=%%"
if not defined EXTRA goto environment
if "%~1"==%1 set "EXTRA=%EXTRA:~1%"

:environment
if /i "%VSCMD_ARG_TGT_ARCH%"=="x86" goto compile
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars32.bat"
if defined TAS_VCVARS32 set "VCVARS=%TAS_VCVARS32%"
if not exist "%VCVARS%" goto nocompiler
call "%VCVARS%" >nul 2>nul
where cl >nul 2>nul
if errorlevel 1 goto nocompiler

:compile
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OUT%" goto nofolder
pushd "%TESTS%"
cl /nologo /EHsc /W4 /I.. /I..\xrGame\tas_editor "%NAME%.cpp" %EXTRA% /Fo"%OUT%\\" /Fe"%OUT%\%NAME%.exe" /link gdi32.lib user32.lib
set "RESULT=%errorlevel%"
popd
exit /b %RESULT%

:usage
echo usage: build_test.bat ^<name^> [extra cl arguments]
echo builds xr_3da\tests\^<name^>.cpp into intermediate\tas_tests_bin\^<name^>.exe
exit /b 2

:nosource
echo build_test: there is no "%TESTS%%NAME%.cpp"
exit /b 2

:nocompiler
echo build_test: no compiler: "%VCVARS%" is missing or did not set up cl; set TAS_VCVARS32 to the full path of vcvars32.bat
exit /b 3

:nofolder
echo build_test: cannot create "%OUT%"
exit /b 3
