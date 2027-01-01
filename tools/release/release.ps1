# Makes a signed release of what lies in this folder in one go: asks for the root key, its pass phrase and a name, builds everything from nothing in a folder
# of its own, signs, and puts what the players get into release\<name>. About 20 minutes. The keys come from make-keys.bat beside the key tool.
# For tries: -RootKey, -Name, -Phrase (a secure string), -KeyTool, -Work.
param([string]$RootKey, [string]$Name, [securestring]$Phrase, [string]$KeyTool, [string]$Work)
$ErrorActionPreference = 'Stop'
$Repo = (Resolve-Path "$PSScriptRoot\..\..").Path

# Runs the key tool. The pass phrase goes through an inherited pipe: it never stands in a command line, a file or the environment.
function Invoke-Keys([string[]]$Arguments, [securestring]$Phrase) {
	$start = New-Object Diagnostics.ProcessStartInfo $KeyTool
	$start.UseShellExecute = $false; $start.RedirectStandardOutput = $true; $start.RedirectStandardError = $true; $start.CreateNoWindow = $true
	$pipe = $null
	if ($Phrase) {
		$pipe = New-Object IO.Pipes.AnonymousPipeServerStream ([IO.Pipes.PipeDirection]::Out), ([IO.HandleInheritability]::Inheritable)
		$Arguments += @('--pass-handle', $pipe.GetClientHandleAsString())
	}
	$start.Arguments = (@('keys') + $Arguments | ForEach-Object { '"' + $_ + '"' }) -join ' '
	$run = [Diagnostics.Process]::Start($start)
	if ($pipe) {
		$pipe.DisposeLocalCopyOfClientHandle()
		$memory = [Runtime.InteropServices.Marshal]::SecureStringToGlobalAllocUnicode($Phrase)
		$letters = New-Object char[] $Phrase.Length
		[Runtime.InteropServices.Marshal]::Copy($memory, $letters, 0, $letters.Length)
		[Runtime.InteropServices.Marshal]::ZeroFreeGlobalAllocUnicode($memory)
		$bytes = [Text.Encoding]::UTF8.GetBytes($letters)
		try { $pipe.Write($bytes, 0, $bytes.Length); $pipe.WriteByte(10); $pipe.Flush() } catch [IO.IOException] { }
		[Array]::Clear($bytes, 0, $bytes.Length); [Array]::Clear($letters, 0, $letters.Length)
		$pipe.Dispose()
	}
	$errors = $run.StandardError.ReadToEndAsync()
	$text = $run.StandardOutput.ReadToEnd()
	$run.WaitForExit()
	if ($run.ExitCode) { throw "$($Arguments[0]): $(($errors.Result + $text).Trim())" }
	$text
}
function Find([string]$Text, [string]$Pattern) { if ($Text -match $Pattern) { $Matches[1] } else { throw "the key tool gave another answer than expected: $Text" } }
function Invoke-Git([string]$Folder, [string[]]$Arguments) {
	$ErrorActionPreference = 'Continue'		# a warning of git is no error
	$text = & git.exe -C $Folder @Arguments 2>$null
	if ($LASTEXITCODE) { throw "git $($Arguments -join ' ') failed in $Folder" }
	$text
}

function Step([string]$Text) { Write-Host ("[{0:HH:mm:ss}] {1}" -f (Get-Date), $Text) -ForegroundColor Cyan }

# Whether the root key, opened with this phrase, is the one that the lists name: a small signature is made and checked, before anything is built.
function Test-RootKey([string]$Public) {
	$file = "$([IO.Path]::GetTempPath())srm_key_check_$([Guid]::NewGuid().ToString('N')).dll"		# the key tool signs nothing else
	try {
		[IO.File]::WriteAllBytes($file, [byte[]](1, 2, 3))
		Invoke-Keys @('sign-dropin', $file, '--version', '1', '--root', $RootKey) $Phrase | Out-Null
		$sig = [IO.File]::ReadAllText([IO.Path]::ChangeExtension($file, 'sig'))
		$bytes = { param($hex) [byte[]]@(for ($i = 0; $i -lt $hex.Length; $i += 2) { [Convert]::ToByte($hex.Substring($i, 2), 16) }) }
		$blob = [byte[]](0x45, 0x43, 0x53, 0x31, 32, 0, 0, 0) + (& $bytes $Public)
		try { $key = [Security.Cryptography.CngKey]::Import($blob, [Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob) }
		catch { throw "the line 'root ...' in tools\srm_demo_verify\policy\builds.txt holds no valid key" }
		$data = [Text.Encoding]::ASCII.GetBytes('srdm1/dropin') + [byte[]](1, 0, 0, 0, 1, 2, 3)
		$hash = [Security.Cryptography.SHA256]::Create().ComputeHash($data)
		if (!(New-Object Security.Cryptography.ECDsaCng $key).VerifyHash($hash, (& $bytes (Find $sig 'sig=([0-9a-f]{128})')))) { throw "this is another root key than the one in tools\srm_demo_verify\policy\builds.txt" }
	}
	finally { Remove-Item $file, ([IO.Path]::ChangeExtension($file, 'sig')) -ErrorAction SilentlyContinue }
}

$secret = $null
try {
	if (!$KeyTool) { $KeyTool = $env:SRM_KEY_TOOL }
	if (!$KeyTool) { $KeyTool = Get-ChildItem "$Repo\.." -Directory | ForEach-Object { "$($_.FullName)\out\bin\verificator_cli.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1 }
	if (!$KeyTool -or !(Test-Path $KeyTool)) { throw "the key tool verificator_cli.exe was not found beside this repository; build it there first, or set SRM_KEY_TOOL" }
	$tool = (Resolve-Path "$(Split-Path $KeyTool)\..\..").Path
	if ((Test-Path "$tool\build.bat") -and !(Test-Path "$tool\reference\*.local")) { throw "the file reference\*.local is missing in $tool. It is not in git: copy it there from the PC that has it" }
	$commit = Invoke-Git $Repo @('rev-parse', 'HEAD')
	$public = Get-Content "$Repo\tools\srm_demo_verify\policy\builds.txt" | Where-Object { $_ -match '^root ([0-9a-f]{128})' } | ForEach-Object { $_.Substring(5, 128) } | Select-Object -Last 1
	if (!$public) { throw "there are no keys yet: run make-keys.bat beside the key tool once" }
	if (Select-String -Path "$Repo\xr_3da\srm_demo\crypto\SrmSealKey.inc" -Pattern 'SRM_SEAL_KEY_DEVELOPMENT' -Quiet) { throw "the seal key in this repository is still the development key: run make-keys.bat beside the key tool once" }
	$where = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
	$found = @(if (Test-Path $where) { & $where -products * -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'MSBuild\Current\Bin\MSBuild.exe' })
	$msbuild = $found | Sort-Object { $_ -match 'BuildTools' } | Select-Object -First 1
	if (!$msbuild) { throw "Visual Studio 2022 with `"Desktop development with C++`" was not found" }

	if (!$RootKey) { $RootKey = (Read-Host "Drag your root.key into this window, or paste its path, and press Enter").Trim().Trim('"') }
	if (!(Test-Path $RootKey -PathType Leaf)) { throw "there is no file $RootKey" }
	$RootKey = (Resolve-Path $RootKey).Path
	if (!$Phrase) { $Phrase = Read-Host "Its pass phrase" -AsSecureString }
	Test-RootKey $public
	if (!$Name) { $default = Get-Date -Format 'yyyy-MM-dd'; $Name = (Read-Host "Name of the release [$default]").Trim(); if (!$Name) { $Name = $default } }
	if ($Name -notmatch '^[A-Za-z0-9][A-Za-z0-9 ._-]{0,39}$') { throw "the name may have letters, digits, blanks, dots and dashes, 40 at most" }
	$out = "$Repo\release\$Name"
	if (Test-Path $out) { throw "$out is there already: choose another name" }
	$releaseKey = "$(Split-Path $RootKey)\release-$Name.key"
	if (Test-Path $releaseKey) { throw "$releaseKey is there already: choose another name" }
	Write-Host "Everything is there. Nothing more is asked; it takes about 20 minutes." -ForegroundColor Green

	Step "A clean copy of $($commit.Substring(0, 8))"
	if (!$Work) { $Work = "$(Split-Path $Repo)\srmod_release_build" }
	if (Test-Path $Work) {
		if (!(Test-Path "$Work\.git\srm_release_build")) { throw "$Work is there and was not made by this script; move it away" }
		Remove-Item -Recurse -Force $Work
	}
	& git.exe clone -q --local --no-checkout $Repo $Work
	if ($LASTEXITCODE) { throw "git clone failed" }
	New-Item "$Work\.git\srm_release_build" -ItemType File | Out-Null
	Invoke-Git $Work @('checkout', '-q', '--detach', $commit) | Out-Null

	# What was changed here since that commit comes along; new files that git does not know yet do not.
	$changed = @(Invoke-Git $Repo @('-c', 'core.quotepath=off', 'diff', '--name-only', 'HEAD') | Where-Object { $_ })
	foreach ($file in $changed) {
		if (Test-Path -LiteralPath "$Repo\$file") { New-Item -ItemType Directory -Force (Split-Path "$Work\$file") | Out-Null; Copy-Item -LiteralPath "$Repo\$file" "$Work\$file" -Force }
		else { Remove-Item -LiteralPath "$Work\$file" -ErrorAction SilentlyContinue }
	}
	if ($changed.Count) { Write-Host "  with $($changed.Count) changed files that are not committed: $(($changed | Select-Object -First 4) -join ', ')$(if ($changed.Count -gt 4) { ' ...' })" -ForegroundColor Yellow }

	Step "The key of this release"
	$release = Find (Invoke-Keys @('new-release', '--out', $releaseKey) $Phrase) 'release \S+ ([0-9a-f]{128})'
	[IO.File]::WriteAllText("$(Split-Path $RootKey)\release-$Name.txt", "To revoke this release put this line into tools\srm_demo_verify\policy\builds.txt:`r`nrelease $($Name -replace ' ', '_') $release revoked`r`n")
	New-Item -ItemType Directory -Force "$Work\intermediate", "$Work\logs" | Out-Null
	$secret = "$Work\intermediate\srm_demo_buildkey.inc"
	Invoke-Keys @('emit-inc', '--release', $releaseKey, '--root', $public, '--min-dropin', '1', '--out', $secret) $Phrase | Out-Null

	$projects = '3rd party\dxerr\dxerr', 'xrNetServer\xrNetServer', 'xrSound\xrSound', 'xr_3da\XR_3DA', 'xr_3da\xrRender_R1\xrRender_R1', 'xr_3da\xrRender_R2\xrRender_R2',
		'xr_3da\xrGame\xrGame', 'tools\srm_demo_verify\srm_demo_verify', '3rd party\nvtt\nvtt', 'xrDXT\DXT', 'xr_3da\xrGame\xrD3D9-Null\xrD3D9-Null', 'xr_3da\xrGame\xrGameSpy\xrGameSpy',
		'xr_3da\srm_encode\srm_encode', 'xr_3da\srm_rays\srm_rays'
	$n = 0
	foreach ($project in $projects) {
		$n++; $leaf = Split-Path $project -Leaf; $log = "$Work\logs\$n $leaf.txt"
		Step "Building $leaf ($n of $($projects.Count))"
		$platform = if ($leaf -in 'srm_encode', 'srm_rays') { 'x64' } else { 'Win32' }
		& $msbuild "$Work\$project.vcxproj" '-p:Configuration=Release' "-p:Platform=$platform" -m -v:m -nologo > $log
		if ($LASTEXITCODE) { Get-Content $log | Select-String ' error ' | Select-Object -First 5 | ForEach-Object { Write-Host "  $($_.Line)" }; throw "$leaf was not built; the whole answer: $log" }
	}
	Remove-Item $secret; $secret = $null
	if (!(Select-String -Path "$Work\logs\*.txt" -Pattern 'RELEASE build, with a release key and a root key' -SimpleMatch -Quiet)) { throw "the build did not take the release key in" }

	Step "Signing"
	$bin = "$Work\binaries\Release"
	Invoke-Keys @('sign-release', '--root', $RootKey, '--release-public', $release, '--build-id', $Name, '--commit', $commit, '--flavour', '00000001', '--bin', $bin,
		'--policy', "$bin\srm_demo_policy", '--out', "$bin\srm_release.cert") $Phrase | Out-Null
	$cert = [IO.File]::ReadAllText("$bin\srm_release.cert")
	$modules = 'XR_3DA.exe', 'ode.dll', 'DXT.dll', 'OpenAL32.dll', 'xrCDB.dll', 'xrCore.dll', 'xrCPU_Pipe.dll', 'xrD3D9-Null.dll', 'xrGame.dll', 'xrGameSpy.dll', 'xrLUA.dll', 'xrNetServer.dll',
		'xrParticles.dll', 'xrRender_R1.dll', 'xrRender_R2.dll', 'xrSound.dll', 'xrXMLParser.dll'
	foreach ($module in $modules) { if ($cert -notmatch "(?m)^sha256_$([regex]::Escape($module))") { throw "the certificate does not name $module" } }

	Step "The files for the players"
	New-Item -ItemType Directory -Force "$out\bin", "$out\gamedata\config", "$out\gamedata\scripts", "$out\gamedata\speedrun" | Out-Null
	Copy-Item ($modules + 'srm_encode.exe', 'srm_rays.exe', 'srm_demo_verify.exe', 'srm_release.cert' | ForEach-Object { "$bin\$_" }) "$out\bin"
	Copy-Item "$bin\srm_demo_policy" "$out\bin" -Recurse
	Copy-Item "$Work\gamedata\config\default_controls.ltx" "$out\gamedata\config"; Copy-Item "$Work\gamedata\speedrun\timer.ltx" "$out\gamedata\speedrun"
	Copy-Item "$Work\gamedata\scripts\gulag_pripyat.script" "$out\gamedata\scripts"
	if ((Get-FileHash "$out\gamedata\scripts\gulag_pripyat.script").Hash -ne '7E4C8D64455788A8BD075AB529A2BC44F442A0FEF1660E5A4996A4E0C0236CA5') { throw "gulag_pripyat.script is not the file that counts as valid" }
	New-Item -ItemType Directory -Force "$Repo\release\$Name - keep\pdb" | Out-Null
	Get-ChildItem $bin -Filter *.pdb | Copy-Item -Destination "$Repo\release\$Name - keep\pdb"

	# The panel for moderators is built against this very build, when the key tool lies in its repository.
	if (Test-Path "$tool\build.bat") {
		Step "The program for the moderators"
		$env:SRM_MAIN_REPO = $Work; $env:SRM_NO_PAUSE = '1'
		& cmd.exe /c "`"`"$tool\build.bat`" --no-tests > `"$Work\logs\moderators.txt`" 2>&1`""
		if ($LASTEXITCODE) { throw "the program for the moderators was not built; the whole answer: $Work\logs\moderators.txt" }
		Remove-Item "$tool\out\verificator\srm_verificator.sig" -ErrorAction SilentlyContinue
		Invoke-Keys @('sign-dropin', "$tool\out\verificator\srm_verificator.dll", '--version', '1', '--root', $RootKey) $Phrase | Out-Null
		Copy-Item "$tool\out\verificator" "$Repo\release\$Name - moderators\verificator" -Recurse
	}
	Remove-Item -Recurse -Force $Work

	Write-Host ""
	Write-Host "Done." -ForegroundColor Green
	Write-Host "  for the players:     $out   (bin and gamedata into the folder of the game)"
	if (Test-Path "$tool\build.bat") { Write-Host "  for the moderators:  $Repo\release\$Name - moderators   (never to players)" }
	Write-Host "  to keep:             $Repo\release\$Name - keep, and release-$Name.key and .txt beside your root key"
	Write-Host "Before you give it out: record a minute with it and open that demo in the program for the moderators. No box may stand above the report."
	exit 0
}
catch {
	Write-Host ""
	Write-Host "Stopped: $($_.Exception.Message)" -ForegroundColor Red
	exit 1
}
finally { if ($secret -and (Test-Path $secret)) { Remove-Item $secret -Force } }
