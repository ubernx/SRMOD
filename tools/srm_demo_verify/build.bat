@echo off
rem Builds srm_demo_verify.exe with the command line compiler alone: no engine, no MSBuild, no solution.
rem
rem   cmd //c "tools\\srm_demo_verify\\build.bat"
rem
rem Output: intermediate\srm_demo_verify\srm_demo_verify.exe (32 bit, static runtime) and a copy of the policy folder
rem beside it (srm_demo_policy), where the tool looks for it by default. The sources are those of
rem srm_demo_verify.vcxproj and rules\srm_demo_rules.vcxproj; the zlib files are compiled here instead of linking
rem srm_zlib.lib, with the same defines. The verifier is compiled with /arch:SSE2 /fp:strict (spec F.8).
rem
rem The compiler environment is vcvars32.bat of Visual Studio 2022 Community, or the file named by SRM_VCVARS32 or
rem TAS_VCVARS32. Exit code: that of the compiler, 3 when there is no compiler.
setlocal
set "HERE=%~dp0"
set "XR=%HERE%..\..\xr_3da"
set "ZLIB=%HERE%..\..\3rd party\FreeImage\FreeImage\Source\ZLib"
set "LZO=%HERE%..\..\xrCompress\lzo"
set "OUT=%HERE%..\..\intermediate\srm_demo_verify"

if /i "%VSCMD_ARG_TGT_ARCH%"=="x86" goto compile
set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if defined TAS_VCVARS32 set "VCVARS=%TAS_VCVARS32%"
if defined SRM_VCVARS32 set "VCVARS=%SRM_VCVARS32%"
if not exist "%VCVARS%" goto nocompiler
call "%VCVARS%" >nul 2>nul
where cl >nul 2>nul
if errorlevel 1 goto nocompiler

:compile
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
if not exist "%OUT%\obj" goto nofolder

cl /nologo /c /O2 /MT /W0 /DWIN32 /DNDEBUG /DZ_PREFIX /DNO_GZIP /arch:SSE2 /Fo"%OUT%\obj\\" ^
	"%ZLIB%\adler32.c" "%ZLIB%\crc32.c" "%ZLIB%\deflate.c" "%ZLIB%\inffast.c" "%ZLIB%\inflate.c" ^
	"%ZLIB%\inftrees.c" "%ZLIB%\trees.c" "%ZLIB%\zutil.c"
if errorlevel 1 exit /b %errorlevel%

rem The LZO decoder of the archives' entries for policy make (xrCore's rtc_decompress is the same code).
cl /nologo /c /O2 /MT /W0 /DWIN32 /DNDEBUG /arch:SSE2 /Fo"%OUT%\obj\\" "%LZO%\lzo1x_d2.c"
if errorlevel 1 exit /b %errorlevel%

cl /nologo /EHsc /W4 /std:c++17 /O2 /MT /DWIN32 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /arch:SSE2 /fp:strict ^
	"%HERE%main.cpp" "%HERE%SrmPolicyMake.cpp" "%HERE%rules\SrmInfo.cpp" ^
	"%HERE%rules\SrmVerify.cpp" "%HERE%rules\SrmReport.cpp" "%HERE%rules\SrmPolicy.cpp" "%HERE%rules\SrmRuleTable.cpp" ^
	"%HERE%rules\SrmRuleX01.cpp" "%HERE%rules\SrmRuleX02.cpp" "%HERE%rules\SrmRuleX03.cpp" "%HERE%rules\SrmRuleX04.cpp" ^
	"%HERE%rules\SrmRuleX05.cpp" "%HERE%rules\SrmRuleX06.cpp" "%HERE%rules\SrmRuleX07.cpp" "%HERE%rules\SrmRuleX08.cpp" ^
	"%HERE%rules\SrmRuleX09.cpp" ^
	"%HERE%rules\SrmRuleX10.cpp" "%HERE%rules\SrmRuleX11.cpp" "%HERE%rules\SrmRuleX12.cpp" "%HERE%rules\SrmRuleX14.cpp" ^
	"%HERE%rules\SrmRuleX16.cpp" "%HERE%rules\SrmRuleX17.cpp" "%HERE%rules\SrmRuleX18.cpp" ^
	"%XR%\srm_demo\format\SrmContainer.cpp" "%XR%\srm_demo\format\SrmDeflate.cpp" "%XR%\srm_demo\format\SrmCodec.cpp" ^
	"%XR%\srm_demo\format\SrmRecords.cpp" "%XR%\srm_demo\format\SrmRecordsWorld.cpp" "%XR%\srm_demo\format\SrmIndex.cpp" "%XR%\srm_demo\format\SrmStructure.cpp" ^
	"%XR%\srm_demo\format\SrmSealed.cpp" ^
	"%XR%\srm_demo\crypto\SrmSha256.cpp" "%XR%\srm_demo\crypto\SrmCryptoCng.cpp" "%XR%\srm_demo\crypto\SrmSeal.cpp" ^
	"%XR%\srm_demo\rec\SrmArchive.cpp" "%XR%\srm_demo\rec\SrmLedgerClass.cpp" "%XR%\srm_demo\rec\SrmWriter.cpp" ^
	"%XR%\srm_demo\rec\SrmRing.cpp" "%XR%\srm_demo\rec\SrmSanitise.cpp" "%XR%\srm_demo\rec\SrmTakeFiles.cpp" ^
	"%XR%\srm_demo\rec\SrmTakeMachine.cpp" "%OUT%\obj\lzo1x_d2.obj" ^
	"%OUT%\obj\adler32.obj" "%OUT%\obj\crc32.obj" "%OUT%\obj\deflate.obj" "%OUT%\obj\inffast.obj" ^
	"%OUT%\obj\inflate.obj" "%OUT%\obj\inftrees.obj" "%OUT%\obj\trees.obj" "%OUT%\obj\zutil.obj" ^
	/Fo"%OUT%\obj\\" /Fe"%OUT%\srm_demo_verify.exe" /link bcrypt.lib
if errorlevel 1 exit /b %errorlevel%

if not exist "%OUT%\srm_demo_policy" mkdir "%OUT%\srm_demo_policy"
del /q "%OUT%\srm_demo_policy\*.txt" 2>nul
copy /y "%HERE%policy\*.txt" "%OUT%\srm_demo_policy\" >nul
exit /b 0

:nocompiler
echo srm_demo_verify: no compiler: "%VCVARS%" is missing or did not set up cl; set SRM_VCVARS32 to the full path of vcvars32.bat
exit /b 3

:nofolder
echo srm_demo_verify: cannot create "%OUT%\obj"
exit /b 3
