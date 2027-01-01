@echo off
rem Compiles one source file of the srm demo system with the Release switches of the engine project it
rem belongs to, without linking, and returns 0 if it compiles, 1 if not.
rem
rem   srm_compile_check.bat <project> <source> [extra cl arguments]
rem
rem   <project>  xr_3da, xrgame or xrsound
rem   <source>   path of the .cpp file, absolute or relative to the repository root
rem
rem Examples (from the repository root, Git Bash):
rem
rem   cmd //c "xr_3da\\tests\\srm_compile_check.bat xr_3da xr_3da/srm_demo/dev/SrmColour.cpp"
rem   cmd //c "xr_3da\\tests\\srm_compile_check.bat xrgame xr_3da/xrGame/srm_ui/SrmUiUnit.cpp"
rem   cmd //c "xr_3da\\tests\\srm_compile_check.bat xrsound xrSound/SrmMixer.cpp"
rem   cmd //c "xr_3da\\tests\\srm_compile_check.bat xrgame xr_3da/xrGame/srm_ui/SrmCamUnit.cpp /std:c++17"
rem
rem and with files that include the headers of the engine:
rem
rem   cmd //c "xr_3da\\tests\\srm_compile_check.bat xr_3da xr_3da/blenders/Blender.cpp"
rem   cmd //c "xr_3da\\tests\\srm_compile_check.bat xrgame xr_3da/xrGame/Level.cpp"
rem   cmd //c "xr_3da\\tests\\srm_compile_check.bat xrsound xrSound/SoundRender_Core.cpp"
rem
rem The switches are copied by hand from the Release|Win32 ItemDefinitionGroup of xr_3da\XR_3DA.vcxproj,
rem xr_3da\xrGame\xrGame.vcxproj and xrSound\xrSound.vcxproj (the project files are only read, never
rem changed). If a project file changes its Release switches, change them here too. Common to all three:
rem MaxSpeed (/O2), any suitable inline (/Ob2), intrinsics (/Oi), favour speed (/Ot), omit frame pointers
rem (/Oy), string pooling (/GF), no buffer security check (/GS-), MultiThreadedDLL (/MD), RTTI on (/GR),
rem /arch:SSE, warning level 4, no exception handling switch, _SECURE_SCL=0. xrGame adds /fp:fast and
rem /wd4237. _MBCS and, for the two DLLs, _WINDLL are what MSBuild adds by itself. The include paths of each
rem project are those of the project file, relative to its folder, and the compiler runs in that folder. There
rem is no /std switch: the projects have none, and the engine headers do not compile as C++17
rem (std::binary_function). A source file that has /std:c++17 in its project gets it
rem here as an extra argument. Differences from the project, on purpose:
rem   - no precompiled header. The first include path is a folder instead that holds nothing but a stdafx.h,
rem     written by this script, which includes the one of the project. So a file in a subfolder that includes
rem     "stdafx.h" gets that one and not xrCore\stdafx.h. The folder of the project itself is no include path, as
rem     in the project: a file in a subfolder has to name a header of the root folder by its relative path;
rem   - /c /Fo only, nothing is linked, and the object goes to intermediate\srm_compile_check\<project>\.
rem
rem cmd splits an argument at "=", "," and ";": write /DNAME#value for /DNAME=value, cl takes both.
rem
rem Exit code: 0 good, 1 the compiler found an error, 2 a mistake in the arguments or no source file,
rem 3 no compiler or folder.
rem The compiler environment is vcvars32.bat of Visual Studio 2022 Community, or the file named by
rem SRM_VCVARS32 or TAS_VCVARS32.
setlocal
set "PROJ=%~1"
set "SRC=%~2"
if not defined PROJ goto usage
if not defined SRC goto usage
set "ROOT=%~dp0..\.."
pushd "%ROOT%"
set "ROOT=%CD%"
popd

rem Extra compiler arguments: the third to ninth argument as written (a path with a colon would break
rem the "everything after" trick of build_srm_test.bat, and the source here may be absolute).
set "EXTRA=%~3 %~4 %~5 %~6 %~7 %~8 %~9"

:project
if /i "%PROJ%"=="xr_3da" goto p_exe
if /i "%PROJ%"=="xrgame" goto p_game
if /i "%PROJ%"=="xrsound" goto p_sound
goto usage

:p_exe
set "SUB=xr_3da"
set "INC=..\xrCore;..\3rd party\dxsdk\Include;..\xrLua\src;..\3rd party\Xiph\libtheora\include;..\3rd party\luabind\luabind;..\3rd party\Xiph\libogg\include;..\3rd party\boost"
set "DEFS=/DNDEBUG /DWIN32 /D_WINDOWS /DENGINE_BUILD /D_SECURE_SCL=0 /D_MBCS"
set "PROJFLAGS="
goto resolve

:p_game
set "SUB=xr_3da\xrGame"
set "INC=..\..\xrCore;..\..\xrLua\src;..\..\xrODE\include;..\..\3rd party\dxsdk\Include;..\..\3rd party\loki;..\..\3rd party\boost;..\..\3rd party\luabind\luabind"
set "DEFS=/DWIN32 /DNDEBUG /D_WINDOWS /D_USRDLL /DXRGAME_EXPORTS /DdSINGLE /DMSVC /D_SECURE_SCL=0 /D_WINDLL /D_MBCS"
set "PROJFLAGS=/fp:fast /wd4237"
goto resolve

:p_sound
set "SUB=xrSound"
set "INC=..\xrCore;..\3rd party\Xiph\libvorbis\include;..\3rd party\Xiph\libogg\include;..\3rd party\eax\Include;..\3rd party\OpenAL\Include"
set "DEFS=/DWIN32 /DNDEBUG /D_WINDOWS /D_USRDLL /DXRSOUND_EXPORTS /D_SECURE_SCL=0 /D_WINDLL /D_MBCS"
set "PROJFLAGS="

:resolve
set "DIR=%ROOT%\%SUB%"
rem Absolute path of the source, whichever way it was written.
for %%F in ("%SRC%") do set "FULL=%%~fF"
if not exist "%FULL%" set "FULL=%ROOT%\%SRC:/=\%"
if not exist "%FULL%" goto nosource
set "OUT=%ROOT%\intermediate\srm_compile_check\%PROJ%"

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
if not exist "%OUT%\pch" mkdir "%OUT%\pch"
if not exist "%OUT%\pch" goto nofolder
rem Written only once: another run may be reading it. The path is relative, so a copied checkout uses its own file.
if not exist "%OUT%\pch\stdafx.h" >"%OUT%\pch\stdafx.h" echo #include "..\..\..\..\%SUB%\stdafx.h"
pushd "%DIR%"
cl /nologo /c /W4 /O2 /Ob2 /Oi /Ot /Oy /GF /GS- /MD /GR /arch:SSE %PROJFLAGS% %DEFS% /I"%OUT%\pch" /I"%INC:;=" /I"%" "%FULL%" %EXTRA% /Fo"%OUT%\\"
set "RESULT=%errorlevel%"
rem cl returns 2 for a source error; the script returns 1 for every failure of the compile itself.
if not "%RESULT%"=="0" set "RESULT=1"
popd
exit /b %RESULT%

:usage
echo usage: srm_compile_check.bat ^<xr_3da^|xrgame^|xrsound^> ^<source.cpp^> [extra cl arguments]
echo compiles one file with the Release switches of the project, no link
exit /b 2

:nosource
echo srm_compile_check: there is no source file "%SRC%"
exit /b 2

:nocompiler
echo srm_compile_check: no compiler: "%VCVARS%" is missing or did not set up cl; set SRM_VCVARS32 to the full path of vcvars32.bat
exit /b 3

:nofolder
echo srm_compile_check: cannot create "%OUT%"
exit /b 3
