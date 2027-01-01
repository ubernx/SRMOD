@echo off
rem Builds and runs srm_test_commands_test three times (see the head of srm_test_commands_test.cpp).
setlocal
set "T=%~dp0"
set "BIN=%~dp0..\..\intermediate\srm_tests_bin"
set "KEYS=%BIN%\srm_test_commands"
if exist "%KEYS%" rmdir /s /q "%KEYS%"
mkdir "%KEYS%"
if not defined SRM_VCVARS32 set "SRM_VCVARS32=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
call "%SRM_VCVARS32%" >nul || exit /b 3
call :round 1 || exit /b 1
>"%KEYS%\key.inc" echo #define SRM_DEMO_HAS_RELEASE_KEY 0
call :round 1 || exit /b 1
>"%KEYS%\key.inc" echo #define SRM_DEMO_HAS_RELEASE_KEY 1
>>"%KEYS%\key.inc" echo #define SRM_DEMO_KEY_SHARE_0 0x01
>>"%KEYS%\key.inc" echo #define SRM_DEMO_KEY_SHARE_3 0x01
call :round 0 || exit /b 1
rmdir /s /q "%KEYS%"
exit /b 0

:round
set "D=/DSRM_DEMO_BUILDKEY_FILE=\"%KEYS:\=/%/key.inc\""
call "%T%build_srm_test.bat" srm_test_commands_test "%D%" /DSRM_TEST_WANT=%1 >"%BIN%\srm_test_commands_test.log"
if errorlevel 1 (type "%BIN%\srm_test_commands_test.log" & exit /b 1)
findstr /c:": warning C" "%BIN%\srm_test_commands_test.log" && exit /b 1
for %%f in (SrmFileScanPart SrmStatePart) do call :text %%f || exit /b 1
"%BIN%\srm_test_commands_test\srm_test_commands_test.exe" "%KEYS%\SrmFileScanPart.txt" "%KEYS%\SrmStatePart.txt"
exit /b %errorlevel%

rem The source with the key header alone in front, all its other includes taken out.
:text
>"%KEYS%\%1.cpp" echo #include "%T:\=/%../srm_demo/rec/SrmTestCommands.h"
findstr /v /b /c:"#include" "%T%..\srm_demo\rec\%1.cpp" >>"%KEYS%\%1.cpp"
cl /nologo /EP /std:c++17 "%D%" "%KEYS%\%1.cpp" >"%KEYS%\%1.txt" 2>nul
exit /b %errorlevel%
