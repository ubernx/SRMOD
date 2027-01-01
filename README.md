# SRMOD

Speedrun mod for S.T.A.L.K.E.R.: Shadow of Chernobyl, built on the X-Ray 1.0 source. It runs on version 1.0000 of the game, English edition.

- Speedrun timer with splits, speedometer and position overlay
- Demos: every run can be recorded, played back, edited and rendered to a film
- TAS tools: script replayer, lockstep mode, editor with prediction, strafebot

The commands and keys are described in the [manual](docs/general-purpose-manual.md).

## Install

Take a release, not the source code archive. Copy its `bin` and `gamedata` folders into the folder of the game.

## Build

You need Windows and Visual Studio 2022 with "Desktop development with C++" and a Windows 10 or 11 SDK. In the "Developer PowerShell for VS 2022", from the folder of this repository:

```powershell
msbuild xr_3da\XR_3DA_1.0000.sln "-t:xrNetServer;xrSound;XR_3DA;xrRender_R1;xrRender_R2;xrGame;DXT;xrD3D9-Null;xrGameSpy;srm_encode;srm_rays;srm_demo_verify" -m -p:Configuration=Release -p:Platform=Win32
```

The result lies in `binaries\Release`. Do not build the whole solution: some old tools in it do not build any more.

`release.bat` makes the signed releases and needs the keys of the maintainer. You do not need it for a build of your own.

## Contribute

- `main` holds the released state, `develop` the work for the next release. Both are locked: changes reach them through a pull request that the maintainer approves.
- Start your own branch, or your fork, from `develop`, and work there as you like. Open the pull request against `develop`.

## Rights

This is a fan project and not connected with GSC Game World. You need the original game. The engine and the files of the game belong to GSC Game World; the libraries in `3rd party` and some other folders come with the licences of their authors.
