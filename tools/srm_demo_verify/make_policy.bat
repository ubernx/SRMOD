@echo off
setlocal
if "%~1"=="" goto usage
if "%~1"=="/?" goto usage
if not "%~4"=="" goto usage
if not "%~2"=="" if "%~3"=="" goto usage

set "HERE=%~dp0"
set "GAME=%~f1"
rem A backslash in front of the closing quote would take the quote into the argument of the tool.
if "%GAME:~-1%"=="\" set "GAME=%GAME%."
set "POLICY=%HERE%policy"
set "TOOL=%HERE%..\..\intermediate\srm_demo_verify\srm_demo_verify.exe"

rem The tool of this very checkout: an older one can read archives or sort files into classes in another way.
call "%HERE%build.bat" >nul
if errorlevel 1 (
	echo make_policy: srm_demo_verify.exe cannot be built; run tools\srm_demo_verify\build.bat to see why
	exit /b 1
)
if not "%~2"=="" goto one

rem files_srmod_own.txt: the mod's own files alone, in a folder of their own for the time of the run.
set "OWN=%TEMP%\srm_make_policy_%RANDOM%%RANDOM%"
mkdir "%OWN%\config" "%OWN%\scripts" "%OWN%\speedrun"
for %%F in (config\default_controls.ltx scripts\gulag_pripyat.script speedrun\timer.ltx) do (
	copy /y "%HERE%..\..\gamedata\%%F" "%OWN%\%%F" >nul || goto failed
)
call :list srmod_own "%OWN%" --keep-hidden
if errorlevel 1 goto failed
rmdir /s /q "%OWN%"
call :list srmod_full "%HERE%..\..\gamedata"
exit /b %errorlevel%

:one
set "DATA=%~f2"
if "%DATA:~-1%"=="\" set "DATA=%DATA%."
call :list "%~3" "%DATA%" --keep-hidden
exit /b %errorlevel%

:failed
if exist "%OWN%" rmdir /s /q "%OWN%"
echo make_policy: files_srmod_own.txt was not made
exit /b 1

:list
echo files_%~1.txt
"%TOOL%" policy make --game "%GAME%" --gamedata "%~2" --out "%POLICY%\files_%~1.txt" %~3
exit /b %errorlevel%

:usage
echo Makes the lists of game files that the demo check (rule X10) compares a demo with.
echo.
echo   make_policy.bat ^<game folder^>
echo   make_policy.bat ^<game folder^> ^<gamedata folder^> ^<name^>
echo.
echo Run it for every release that changes a file of the gamedata, then commit the lists in
echo tools\srm_demo_verify\policy and build: the build copies them to srm_demo_policy beside XR_3DA.exe.
echo The release holds that folder and srm_demo_verify.exe beside XR_3DA.exe. Only the modules.txt of that folder has the
echo hash of the OpenAL32.dll of the build; the build prints where the folder is.
echo.
echo ^<game folder^> is the game 1.0000 whose gamedata.db archives the players have. It is only read; loose
echo files in it are not looked at.
echo.
echo With the game folder alone two lists are made from the gamedata of this checkout:
echo   files_srmod_own.txt   the archives with the mod's own files over them: config\default_controls.ltx,
echo                         scripts\gulag_pripyat.script ^(a crash fix for Pripyat, which a player may leave out^)
echo                         and speedrun\timer.ltx; also the archives' own version of the first two, which a player
echo                         without the mod's files has
echo   files_srmod_full.txt  the archives with the whole folder gamedata over them. No game starts with these files
echo                         today; the list is only right for files that are packed with CRLF line ends
echo With a gamedata folder and a name: files_^<name^>.txt for the files of that folder over the archives.
echo Use this for a release that packs other files than these three. The list also holds the archives' own version of
echo every file that the folder replaces, so a demo made without a file of the release passes it. For a release whose
echo files change the gameplay use the tool itself, without --keep-hidden:
echo   srm_demo_verify policy make --game ^<game folder^> --gamedata ^<gamedata folder^> --out policy\files_^<name^>.txt
echo.
echo A demo passes when all its files fit one of the lists. The lists hold hashes of the bytes, so make them
echo from the very files that are packed: git changes the line ends of a checkout (core.autocrlf), and a list
echo with other line ends names every file of every player.
exit /b 3
