@echo off
rem Builds and runs srm_release_test three times (see the head of srm_release_test.cpp). Arguments go to cl.
setlocal
set "T=%~dp0"
set "BIN=%~dp0..\..\intermediate\srm_tests_bin"
set "F=../srm_demo/crypto/SrmSha256.cpp ../srm_demo/crypto/SrmCryptoCng.cpp ../srm_demo/crypto/SrmSeal.cpp ../srm_demo/format/SrmRecords.cpp ../srm_demo/format/SrmCodec.cpp ../srm_demo/format/SrmIndex.cpp %*"
if exist "%BIN%\srm_release_keys" rmdir /s /q "%BIN%\srm_release_keys"
call :round || exit /b 1
"%BIN%\srm_release_test\srm_release_test.exe" make || exit /b 1
call :round || exit /b 1
"%BIN%\srm_release_test\srm_release_test.exe" make_without_root || exit /b 1
call :round || exit /b 1
rmdir /s /q "%BIN%\srm_release_keys"
exit /b 0

:round
call "%T%build_srm_test.bat" srm_release_test %F% >"%BIN%\srm_release_test.log"
if errorlevel 1 (type "%BIN%\srm_release_test.log" & exit /b 1)
findstr /c:": warning C" "%BIN%\srm_release_test.log" && exit /b 1
"%BIN%\srm_release_test\srm_release_test.exe"
exit /b %errorlevel%
