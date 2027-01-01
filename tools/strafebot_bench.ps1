<#
.SYNOPSIS
Unattended strafebot benchmark on the cnpptower void jump (Windows PowerShell 5.1).

.DESCRIPTION
The game install under Program Files is read-only for this user (its ACL gives Users read
and execute only, UAC asks for consent, and hard links or symbolic links to its files are
refused), so the harness never writes into it. The game runs from a staging root instead,
<repo>\intermediate\bench\root\, which the harness builds on the first run and refreshes on
every later one: copies of fsgame.ltx, the eleven gamedata.db* archives (5.6 GB, copied once
and reused while their sizes match the install's), the loose gamedata\ folder with its
subfolders, bin\ (every file of the install's bin\, then the freshly built
binaries\Release\XR_3DA.exe and xrGame.dll copied on top on every run) and bin_old\ (a
second, untouched copy of the install's bin\ that keeps the install's own XR_3DA.exe and
xrGame.dll for the old-bot run; the exe imports xrCore.dll and the other engine DLLs from
its own folder, so the pair alone would not start). The engine takes $fs_root$ from the
working directory and maps every archive found there to its own gamedata\, so
root\bin\XR_3DA.exe started with the working directory root runs entirely from the copy,
while $app_data_root$ in the copied fsgame.ltx still points to the user's application data:
the save, user.ltx and the logs are shared with the user's game.

A benchmark run writes one of the scripts from tools\bench as root\gamedata\config\main.ltx
(the default TAS script, appended to the autostart program after every load), sets the
user.ltx values the run needs, launches the game straight into the cnpptower save, waits
until the script's quit ends the process (or kills it at the timeout), and reports the trace
analysis of tools\tas_trace_jump.py together with every [strafebot] and [tas_replayer] line
of the engine log. user.ltx is backed up before it is touched and restored afterwards, also
on error, and the benchmark main.ltx is removed from the staging root again. The trace of
each run is copied to <repo>\intermediate\bench\<mode>_<yyyyMMdd_HHmmss>.txt and the log
excerpt to <mode>_<stamp>.log, a name the probe-trace lookup (probe_*.txt) cannot mistake
for a trace.
Before a launch a stale logs\tas_trace_<name>.txt of the same name is moved to
intermediate\bench\stale_<name>_<stamp>.txt (the one write outside user.ltx and the staging
root), so a run that never reached its tas_trace token cannot be misread as a result.

-StageOnly builds or refreshes the staging root and exits without launching anything.
-DeployToInstall is the only action that touches the install: it copies the built pair into
the install's bin\ in an elevated PowerShell (Start-Process -Verb RunAs, Windows asks for
consent) after the installed pair has been saved to bin\_backup_pre_strafebot\, reports
whether consent was given, and exits. It is never part of a benchmark run.

.PARAMETER Mode
probe: sprint off the pipe without a jump, to learn the edge tick and how the fall ends.
bench: the strafebot jump at -JumpMs after the script start, with the built binaries
(root\bin\).
old: the same jump with the install's own binaries (root\bin_old\, the previous strafebot).

.PARAMETER StageOnly
Builds or refreshes the staging root and exits; no script, no user.ltx edit, no launch.

.PARAMETER DeployToInstall
Copies the built pair into the install's bin\ through an elevated copy and exits.

.PARAMETER Install
The game install root (fsgame.ltx, gamedata.db*, bin\, gamedata\). It is only read, except
by -DeployToInstall.

.PARAMETER AppData
The game's application data root (user.ltx, savedgames\, logs\).

.PARAMETER Repo
The repository root (binaries\Release\, tools\, intermediate\bench\). Defaults to the parent
folder of this script's folder.

.PARAMETER JumpMs
The wait between the script start and the jump in logical milliseconds (bench and old).
Negative (the default) derives it from the probe trace: edge tick x tick length - 100 ms.

.PARAMETER TimeoutSec
Seconds to wait for the game to exit by itself before it is killed.

.PARAMETER DryRun
Prints every action (staging copies, script install, user.ltx edits, launch command line,
elevated copy) without performing any of them. Nothing is written, copied or launched.

.EXAMPLE
powershell -NoProfile -ExecutionPolicy Bypass -File tools\strafebot_bench.ps1 -Mode probe -DryRun

.EXAMPLE
powershell -NoProfile -ExecutionPolicy Bypass -File tools\strafebot_bench.ps1 -StageOnly

.EXAMPLE
powershell -NoProfile -ExecutionPolicy Bypass -File tools\strafebot_bench.ps1 -Mode bench -JumpMs 2400

.EXAMPLE
powershell -NoProfile -ExecutionPolicy Bypass -File tools\strafebot_bench.ps1 -DeployToInstall
#>
[CmdletBinding(DefaultParameterSetName = "Run")]
param(
	[Parameter(Mandatory = $true, ParameterSetName = "Run")]
	[ValidateSet("probe", "bench", "old")]
	[string]$Mode,
	[Parameter(Mandatory = $true, ParameterSetName = "Stage")]
	[switch]$StageOnly,
	[Parameter(Mandatory = $true, ParameterSetName = "Deploy")]
	[switch]$DeployToInstall,
	[string]$Install = "C:\Program Files (x86)\SPEEDRUN SHOC\S.T.A.L.K.E.R. SHOC 1.0000 EN SRM",
	[string]$AppData = "C:\Documents\Stalker-SHOC",
	[string]$Repo = "",
	[int]$JumpMs = -1,
	[int]$TimeoutSec = 180,
	[switch]$DryRun
)

Set-StrictMode -Version 2
$ErrorActionPreference = "Stop"

if ($Repo -eq "") {
	$Repo = Split-Path -Parent $PSScriptRoot
}

# Every file is read and written as Latin-1 so that each byte, including the line endings
# the game wrote, survives the round trip unchanged.
$Latin1 = [System.Text.Encoding]::GetEncoding(28591)

$binaryNames    = @("XR_3DA.exe", "xrGame.dll")
$installBin     = Join-Path $Install "bin"
$installGamedata = Join-Path $Install "gamedata"
$installMainLtx = Join-Path $installGamedata "config\main.ltx"
$installBackup  = Join-Path $installBin "_backup_pre_strafebot"
$userLtx        = Join-Path $AppData "user.ltx"
$logsDir        = Join-Path $AppData "logs"
$gameLog        = Join-Path $logsDir ("xray_" + [Environment]::UserName + ".log")
$builtDir       = Join-Path $Repo "binaries\Release"
$benchDir       = Join-Path $Repo "tools\bench"
$jumpTool       = Join-Path $Repo "tools\tas_trace_jump.py"
$outDir         = Join-Path $Repo "intermediate\bench"
$root           = Join-Path $outDir "root"
$rootBin        = Join-Path $root "bin"
$rootBinOld     = Join-Path $root "bin_old"
$rootGamedata   = Join-Path $root "gamedata"
$rootConfig     = Join-Path $rootGamedata "config"
$rootMainLtx    = Join-Path $rootConfig "main.ltx"
$stamp          = Get-Date -Format "yyyyMMdd_HHmmss"
$gameArgs       = "-start server(cnpptower/single/alife/load) client(localhost)"

# The console values a run needs, in the order they are applied. The game rewrites user.ltx
# on exit, so the backup taken before the edit is what gets restored.
$userValues = [ordered]@{
	"tas_replayer"                      = "1"
	"tas_replayer_saveloaded_default"   = "1"
	"tas_replayer_level_scripts_early"  = "0"
	"tas_lockstep"                      = "0"
	"tas_lockstep_auto"                 = "1"
	"tas_block_real_input"              = "1"
	"tas_strafebot"                     = "0"
	"ph_timefactor"                     = "1"
	"srm_speedometer"                   = "1"
	"srm_speedometer_draw_jump_max"     = "1"
}

function Say([string]$Text) {
	Write-Host $Text
}

function Announce([string]$Text) {
	# Names an action that changes something; in a dry run the action itself is skipped.
	if ($DryRun) {
		Write-Host ("[dry-run] " + $Text)
	} else {
		Write-Host ("[bench] " + $Text)
	}
}

function Read-Text([string]$Path) {
	return [System.IO.File]::ReadAllText($Path, $Latin1)
}

function Write-Text([string]$Path, [string]$Text) {
	[System.IO.File]::WriteAllText($Path, $Text, $Latin1)
}

function Ensure-Directory([string]$Path) {
	if (-not (Test-Path -LiteralPath $Path)) {
		$null = New-Item -ItemType Directory -Path $Path -Force
	}
}

function Copy-Named([string]$Source, [string]$Destination) {
	Announce ("copy " + $Source + " -> " + $Destination)
	if (-not $DryRun) {
		Ensure-Directory (Split-Path -Parent $Destination)
		Copy-Item -LiteralPath $Source -Destination $Destination -Force
	}
}

function Copy-Tree([string]$Source, [string]$Destination) {
	# Copies every file below Source to the same relative path below Destination, keeping the
	# subfolders; files already there are overwritten. Announced once with the file count.
	$prefix = (Get-Item -LiteralPath $Source).FullName.TrimEnd("\") + "\"
	$files = @(Get-ChildItem -LiteralPath $Source -Recurse -File)
	Announce ("copy " + $files.Count + " files of " + $Source + " -> " + $Destination)
	if ($DryRun) {
		return
	}
	Ensure-Directory $Destination
	foreach ($file in $files) {
		$target = Join-Path $Destination $file.FullName.Substring($prefix.Length)
		Ensure-Directory (Split-Path -Parent $target)
		Copy-Item -LiteralPath $file.FullName -Destination $target -Force
	}
}

function ConvertTo-Literal([string]$Text) {
	# A single-quoted PowerShell string literal of the text, for the generated elevated script.
	return "'" + $Text.Replace("'", "''") + "'"
}

function Stage-Archives {
	# Copies each gamedata.db* archive of the install into the staging root unless a copy of
	# the same size is already there. A copy goes to a temporary name first and is renamed
	# when complete, so an interrupted copy can never pass the size check of a later run.
	$archives = @(Get-ChildItem -LiteralPath $Install -File -Filter "gamedata.db*" | Sort-Object Name)
	if ($archives.Count -eq 0) {
		throw ("no gamedata.db* archives in " + $Install)
	}
	if (Test-Path -LiteralPath $root) {
		$names = @($archives | ForEach-Object { $_.Name })
		foreach ($extra in @(Get-ChildItem -LiteralPath $root -File -Filter "gamedata.db*")) {
			if (($names -notcontains $extra.Name) -and -not $extra.Name.EndsWith(".copying")) {
				Write-Warning ("the staging root holds an archive the install does not: " + $extra.FullName + "; the engine would load it")
			}
		}
	}
	$copied = 0
	$reused = 0
	$bytes = [long]0
	foreach ($archive in $archives) {
		$target = Join-Path $root $archive.Name
		if ((Test-Path -LiteralPath $target) -and ((Get-Item -LiteralPath $target).Length -eq $archive.Length)) {
			Say ("[bench] reuse " + $archive.Name + " (" + $archive.Length + " bytes, size matches)")
			$reused++
			continue
		}
		$partial = $target + ".copying"
		Announce ("copy " + $archive.FullName + " -> " + $target + " (" + $archive.Length + " bytes)")
		if (-not $DryRun) {
			$started = Get-Date
			Copy-Item -LiteralPath $archive.FullName -Destination $partial -Force
			if (Test-Path -LiteralPath $target) {
				Remove-Item -LiteralPath $target -Force
			}
			Move-Item -LiteralPath $partial -Destination $target
			$seconds = ((Get-Date) - $started).TotalSeconds
			Say ("[bench]   " + $archive.Name + " copied in " + [Math]::Round($seconds, 1) + " s")
		}
		$copied++
		$bytes += $archive.Length
	}
	Say ("[bench] archives: " + $copied + " copied (" + $bytes + " bytes), " + $reused + " reused")
}

function Build-StagingRoot {
	# Builds or refreshes the staging root from the install and the build. Everything but the
	# archives is copied on every run, so the root follows the install and the build.
	Say ("[bench] staging root " + $root)
	Announce ("create " + $root + " and " + $rootConfig)
	if (-not $DryRun) {
		Ensure-Directory $root
		Ensure-Directory $rootConfig
	}
	Copy-Named (Join-Path $Install "fsgame.ltx") (Join-Path $root "fsgame.ltx")
	Stage-Archives
	if (Test-Path -LiteralPath $installGamedata) {
		Copy-Tree $installGamedata $rootGamedata
	} else {
		Say ("[bench] the install has no loose gamedata folder; only " + $rootConfig + " is created")
	}
	Copy-Tree $installBin $rootBin
	Copy-Tree $installBin $rootBinOld
	$preBackup = Join-Path $installBin "_backup_pre_strafebot"
	$preBackupPair = @($binaryNames | ForEach-Object { Join-Path $preBackup $_ })
	if (@($preBackupPair | ForEach-Object { Test-Path -LiteralPath $_ }) -notcontains $false) {
		# After -DeployToInstall the install's bin holds the new build; the saved pair is the pre-strafebot one.
		Say ("[bench] " + $preBackup + " exists: its pair goes on top of bin_old, so -Mode old keeps the pre-strafebot binaries")
		foreach ($name in $binaryNames) { Copy-Named (Join-Path $preBackup $name) (Join-Path $rootBinOld $name) }
	}
	foreach ($name in $binaryNames) {
		$source = Join-Path $builtDir $name
		if (Test-Path -LiteralPath $source) {
			try {
				Copy-Named $source (Join-Path $rootBin $name)
			} catch {
				# The linker holds the file exclusively while a build of that project is running.
				throw ("cannot copy the built " + $name + " into the staging root (is a build still running?): " + $_.Exception.Message)
			}
		} elseif ($Mode -eq "old") {
			Write-Warning ("built binary not found: " + $source + "; root\bin keeps the install's " + $name + ", which -Mode old does not use")
		} else {
			throw ("built binary not found: " + $source + " (build XR_3DA and xrGame first)")
		}
	}
	foreach ($pair in @(@{ Dir = $rootBin; Label = "bin (built)" }, @{ Dir = $rootBinOld; Label = "bin_old (install)" })) {
		foreach ($name in $binaryNames) {
			$path = Join-Path $pair.Dir $name
			if (Test-Path -LiteralPath $path) {
				$item = Get-Item -LiteralPath $path
				Say ("[bench] " + $pair.Label + " " + $name + ": " + $item.Length + " bytes, written " + $item.LastWriteTime.ToString("yyyy-MM-dd HH:mm:ss"))
			}
		}
	}
}

function Invoke-DeployToInstall {
	# Copies the built pair into the install's bin\ in an elevated PowerShell, after the
	# installed pair has been saved to bin\_backup_pre_strafebot\ (once; an existing backup is
	# kept). Returns 0 when the copy succeeded, 1 when the elevated copy failed, 2 when the
	# consent prompt was declined.
	foreach ($name in $binaryNames) {
		$source = Join-Path $builtDir $name
		if (-not (Test-Path -LiteralPath $source)) {
			throw ("built binary not found: " + $source + " (build XR_3DA and xrGame first)")
		}
	}
	$resultFile = Join-Path $outDir ("deploy_" + $stamp + ".log")
	$elevated = Join-Path $outDir ("deploy_" + $stamp + ".ps1")
	# The elevated script is assembled line by line; the paths go in as single-quoted
	# PowerShell literals.
	$lines = New-Object System.Collections.Generic.List[string]
	$lines.Add('$ErrorActionPreference = "Stop"')
	$lines.Add('$result = ' + (ConvertTo-Literal $resultFile))
	$lines.Add('try {')
	$lines.Add('	$bin = ' + (ConvertTo-Literal $installBin))
	$lines.Add('	$backup = ' + (ConvertTo-Literal $installBackup))
	$lines.Add('	$built = ' + (ConvertTo-Literal $builtDir))
	$lines.Add('	$names = @("XR_3DA.exe", "xrGame.dll")')
	$lines.Add('	$report = @()')
	$lines.Add('	$haveBackup = $true')
	$lines.Add('	foreach ($name in $names) {')
	$lines.Add('		if (-not (Test-Path -LiteralPath (Join-Path $backup $name))) { $haveBackup = $false }')
	$lines.Add('	}')
	$lines.Add('	if ($haveBackup) {')
	$lines.Add('		$report += "backup already present in " + $backup + ", kept"')
	$lines.Add('	} else {')
	$lines.Add('		$null = New-Item -ItemType Directory -Path $backup -Force')
	$lines.Add('		foreach ($name in $names) {')
	$lines.Add('			Copy-Item -LiteralPath (Join-Path $bin $name) -Destination (Join-Path $backup $name) -Force')
	$lines.Add('			$report += "backed up " + $name + " to " + $backup')
	$lines.Add('		}')
	$lines.Add('	}')
	$lines.Add('	foreach ($name in $names) {')
	$lines.Add('		Copy-Item -LiteralPath (Join-Path $built $name) -Destination (Join-Path $bin $name) -Force')
	$lines.Add('		$report += "deployed " + $name + " to " + $bin')
	$lines.Add('	}')
	$lines.Add('	[System.IO.File]::WriteAllLines($result, [string[]]$report)')
	$lines.Add('	exit 0')
	$lines.Add('} catch {')
	$lines.Add('	[System.IO.File]::WriteAllLines($result, [string[]]@("failed: " + $_.Exception.Message))')
	$lines.Add('	exit 1')
	$lines.Add('}')
	Announce ("write the elevated copy script " + $elevated + ":")
	foreach ($line in $lines) {
		Say ("    " + $line)
	}
	Announce ("run it elevated: Start-Process powershell.exe -Verb RunAs -Wait -ArgumentList -NoProfile -ExecutionPolicy Bypass -File `"" + $elevated + "`"")
	if ($DryRun) {
		return 0
	}
	Ensure-Directory $outDir
	[System.IO.File]::WriteAllLines($elevated, [string[]]$lines)
	try {
		$process = Start-Process -FilePath "powershell.exe" -ArgumentList @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ('"' + $elevated + '"')) -Verb RunAs -Wait -PassThru
	} catch {
		Say ("[bench] deploy: consent not given, nothing was copied (" + $_.Exception.Message + ")")
		return 2
	}
	$code = $process.ExitCode
	if (Test-Path -LiteralPath $resultFile) {
		foreach ($line in (Get-Content -LiteralPath $resultFile)) {
			Say ("[bench] deploy: " + $line)
		}
	}
	if ($code -eq 0) {
		Say ("[bench] deploy: consent given, the built pair is now in " + $installBin + " and the previous pair in " + $installBackup)
		return 0
	}
	Say ("[bench] deploy: consent given, but the elevated copy failed with exit code " + $code + " (see " + $resultFile + ")")
	return 1
}

function Set-ConsoleValues([string]$Text, $Values) {
	# Replaces each "key value" line of a user.ltx text or appends it. Untouched lines keep
	# every byte, including their own line ending; appended lines end in CRLF.
	$lines = New-Object System.Collections.Generic.List[string]
	foreach ($piece in [regex]::Split($Text, "(?<=\n)")) {
		if ($piece -ne "") {
			$lines.Add($piece)
		}
	}
	foreach ($key in $Values.Keys) {
		$value = $Values[$key]
		$pattern = "^\s*" + [regex]::Escape($key) + "(\s|$)"
		$found = $false
		for ($i = 0; $i -lt $lines.Count; $i++) {
			$content = $lines[$i] -replace "\r?\n$", ""
			$ending = $lines[$i].Substring($content.Length)
			if ($content -match $pattern) {
				if ($content -eq ($key + " " + $value)) {
					Say ("[bench] user.ltx line " + ($i + 1) + " already reads '" + $content + "'")
				} else {
					Announce ("user.ltx line " + ($i + 1) + ": '" + $content + "' -> '" + $key + " " + $value + "'")
					$lines[$i] = $key + " " + $value + $ending
				}
				$found = $true
			}
		}
		if (-not $found) {
			Announce ("user.ltx append: '" + $key + " " + $value + "'")
			if ($lines.Count -gt 0 -and -not $lines[$lines.Count - 1].EndsWith("`n")) {
				$lines[$lines.Count - 1] = $lines[$lines.Count - 1] + "`r`n"
			}
			$lines.Add($key + " " + $value + "`r`n")
		}
	}
	return ($lines -join "")
}

function Get-TickMs([string]$TracePath) {
	# The logical tick length from the trace headers (fixed_step x lockstep); 10 ms when unreadable.
	$fixedStep = 0.0
	$lockstep = 0
	foreach ($line in (Get-Content -LiteralPath $TracePath -TotalCount 20)) {
		if ($line -match "^# fixed_step ([0-9A-Fa-f]{8})") {
			$bits = [Convert]::ToUInt32($Matches[1], 16)
			$fixedStep = [BitConverter]::ToSingle([BitConverter]::GetBytes($bits), 0)
		} elseif ($line -match "^# lockstep (\d+)") {
			$lockstep = [int]$Matches[1]
		}
	}
	if ($fixedStep -gt 0 -and $lockstep -gt 0) {
		return [int][Math]::Round($fixedStep * $lockstep * 1000.0)
	}
	return 10
}

function Get-EdgeTick([string[]]$Analysis) {
	# The tick_start of the first segment printed by tas_trace_jump.py, or -1.
	foreach ($line in $Analysis) {
		if ($line -match "^segment 1: .* tick_start (\d+)") {
			return [int]$Matches[1]
		}
	}
	return -1
}

function Get-DefaultJumpMs {
	# Derives the jump wait from the latest probe trace: the edge tick x tick length - 100 ms.
	$probe = Join-Path $logsDir "tas_trace_probe.txt"
	if (-not (Test-Path -LiteralPath $probe)) {
		$probe = $null
		if (Test-Path -LiteralPath $outDir) {
			$saved = @(Get-ChildItem -LiteralPath $outDir -File -Filter "probe_*.txt" | Sort-Object LastWriteTime -Descending)
			if ($saved.Count -gt 0) {
				$probe = $saved[0].FullName
			}
		}
	}
	if ($null -eq $probe) {
		return $null
	}
	$analysis = @(& python $jumpTool $probe)
	$edge = Get-EdgeTick $analysis
	if ($edge -lt 0) {
		throw ("no airborne segment in the probe trace " + $probe + "; pass -JumpMs")
	}
	$tickMs = Get-TickMs $probe
	return @{ Source = $probe; Edge = $edge; TickMs = $tickMs; JumpMs = ($edge * $tickMs - 100) }
}

function Get-BenchScript([int]$JumpMsValue) {
	if ($Mode -eq "probe") {
		return (Read-Text (Join-Path $benchDir "cnpptower_probe.ltx"))
	}
	$text = Read-Text (Join-Path $benchDir "cnpptower_bench.ltx")
	# Only the wait token is substituted, so the comment that explains the placeholder stays intact.
	$waitToken = "waitMS(@JUMP_MS@)"
	if ($text.IndexOf($waitToken) -lt 0) {
		throw ("cnpptower_bench.ltx has no '" + $waitToken + "' token")
	}
	if ($JumpMsValue -ge 0) {
		$text = $text.Replace($waitToken, "waitMS(" + [string]$JumpMsValue + ")")
	}
	if ($Mode -eq "old") {
		# The marker keeps the file's own line ending: a clone with core.autocrlf=true checks the script out with CRLF.
		$markerRx = [regex]'(?m)^tas_strafebot 1(\r?\n)'
		if ($markerRx.Matches($text).Count -ne 1) {
			throw "cnpptower_bench.ltx has no single 'tas_strafebot 1' line to put 'tas_strafebot_w 1' after"
		}
		$text = $markerRx.Replace($text, 'tas_strafebot 1$1tas_strafebot_w 1$1', 1)
	}
	return $text
}

function Start-Game([string]$ExePath) {
	# Starts the engine from the staging root and waits for it. Returns a hashtable with
	# Killed and ExitCode, or $null in a dry run.
	Announce ("launch: `"" + $ExePath + "`" " + $gameArgs)
	Say ("[bench] working directory " + $root + ", timeout " + $TimeoutSec + " s")
	if ($DryRun) {
		return $null
	}
	$process = Start-Process -FilePath $ExePath -ArgumentList $gameArgs -WorkingDirectory $root -PassThru
	$null = $process.Handle
	$exited = $process.WaitForExit($TimeoutSec * 1000)
	if (-not $exited) {
		Write-Warning ("the game did not exit within " + $TimeoutSec + " s; killing it")
		$process.Kill()
		$process.WaitForExit()
		return @{ Killed = $true; ExitCode = $process.ExitCode }
	}
	return @{ Killed = $false; ExitCode = $process.ExitCode }
}

function Get-GameLogPath {
	if (Test-Path -LiteralPath $gameLog) {
		return $gameLog
	}
	if (Test-Path -LiteralPath $logsDir) {
		$logs = @(Get-ChildItem -LiteralPath $logsDir -Filter "xray_*.log" | Sort-Object LastWriteTime -Descending)
		if ($logs.Count -gt 0) {
			return $logs[0].FullName
		}
	}
	return $null
}

function Report-Run([string]$TraceFile) {
	# Prints the trace analysis and the log lines; copies both next to each other in
	# intermediate\bench. Returns $true when a trace was found and closed properly.
	$ok = $true
	if (Test-Path -LiteralPath $TraceFile) {
		$savedTrace = Join-Path $outDir ($Mode + "_" + $stamp + ".txt")
		Copy-Named $TraceFile $savedTrace
		Say ("trace analysis of " + $TraceFile + ":")
		$analysis = @(& python $jumpTool -v $TraceFile)
		$code = $LASTEXITCODE
		foreach ($line in $analysis) {
			Say ("  " + $line)
		}
		if ($code -eq 3) {
			Write-Warning "the trace has no '# end' line: the game did not close it (killed or crashed)"
			$ok = $false
		} elseif ($code -ne 0) {
			Write-Warning ("tas_trace_jump.py returned " + $code)
			$ok = $false
		}
		$edge = Get-EdgeTick $analysis
		if ($edge -ge 0) {
			$tickMs = Get-TickMs $TraceFile
			Say ("edge tick (first airborne record of segment 1): " + $edge + " (" + ($edge * $tickMs) + " ms at " + $tickMs + " ms per tick)")
		} else {
			Say "edge tick: no airborne segment in the trace"
		}
	} else {
		Write-Warning ("no trace at " + $TraceFile + ": the script did not start or did not reach tas_trace")
		$ok = $false
	}

	$logPath = Get-GameLogPath
	if ($null -eq $logPath) {
		Write-Warning ("no engine log found in " + $logsDir)
		return $ok
	}
	$lines = @(Select-String -LiteralPath $logPath -SimpleMatch -Pattern @("[strafebot]", "[tas_replayer]") | ForEach-Object { $_.Line })
	Say ("[strafebot] and [tas_replayer] lines of " + $logPath + ":")
	foreach ($line in $lines) {
		Say ("  " + $line)
	}
	if ($lines.Count -eq 0) {
		Say "  (none)"
	}
	if ($Mode -ne "probe") {
		$summaries = @($lines | Where-Object { $_.Contains("[strafebot] jump:") })
		if ($summaries.Count -eq 0) {
			Say "strafebot summary: none (the old build prints none; the new build prints one per steered jump)"
		} else {
			foreach ($line in $summaries) {
				Say ("strafebot summary: " + $line)
			}
		}
	}
	# The excerpt ends in .log, so the probe-trace lookup (probe_*.txt) can never pick it.
	$excerpt = Join-Path $outDir ($Mode + "_" + $stamp + ".log")
	Announce ("write log excerpt " + $excerpt)
	if (-not $DryRun) {
		[System.IO.File]::WriteAllLines($excerpt, [string[]]$lines)
	}
	return $ok
}

# ---------------------------------------------------------------------------------------------

$action = $PSCmdlet.ParameterSetName
if ($action -eq "Run") {
	Say ("strafebot benchmark: mode " + $Mode + ", stamp " + $stamp)
} elseif ($action -eq "Stage") {
	Say ("strafebot benchmark: staging only, stamp " + $stamp)
} else {
	Say ("strafebot benchmark: deploy to the install, stamp " + $stamp)
}
Say ("  install  " + $Install)
Say ("  app data " + $AppData)
Say ("  repo     " + $Repo)
Say ("  root     " + $root)
if ($DryRun) {
	Say "  dry run: nothing is written, copied or launched"
}

if (-not (Test-Path -LiteralPath $Install)) {
	throw ("install root not found: " + $Install)
}
if (-not (Test-Path -LiteralPath $installBin)) {
	throw ("install bin folder not found: " + $installBin)
}

if ($action -eq "Deploy") {
	$deployCode = Invoke-DeployToInstall
	Say ("strafebot benchmark: deploy done, exit code " + $deployCode)
	exit $deployCode
}

if ($action -eq "Stage") {
	Build-StagingRoot
	Say "strafebot benchmark: staging root ready, exit code 0"
	exit 0
}

if (-not (Test-Path -LiteralPath $AppData)) {
	throw ("app data root not found: " + $AppData)
}
if ($null -eq (Get-Command python -ErrorAction SilentlyContinue)) {
	throw "python is not on the PATH; tas_trace_jump.py needs it"
}
if (-not (Test-Path -LiteralPath $jumpTool)) {
	throw ("trace tool not found: " + $jumpTool)
}

if ($Mode -eq "probe") {
	$traceName = "probe"
} else {
	$traceName = "bench"
}
$traceFile = Join-Path $logsDir ("tas_trace_" + $traceName + ".txt")
$backupStamp = Join-Path $outDir ("backup_" + $Mode + "_" + $stamp)
if ($Mode -eq "old") {
	$exe = Join-Path $rootBinOld "XR_3DA.exe"
} else {
	$exe = Join-Path $rootBin "XR_3DA.exe"
}

$jumpMsValue = -1
if ($Mode -ne "probe") {
	if ($JumpMs -ge 0) {
		$jumpMsValue = $JumpMs
		Say ("[bench] jump wait " + $jumpMsValue + " ms (-JumpMs)")
	} else {
		$derived = Get-DefaultJumpMs
		if ($null -eq $derived) {
			if ($DryRun) {
				Say "[dry-run] note: no probe trace found, @JUMP_MS@ stays unresolved below; run -Mode probe first or pass -JumpMs"
			} else {
				throw "no probe trace found; run -Mode probe first or pass -JumpMs"
			}
		} else {
			$jumpMsValue = $derived.JumpMs
			Say ("[bench] jump wait " + $jumpMsValue + " ms = edge tick " + $derived.Edge + " x " + $derived.TickMs + " ms - 100 ms, from " + $derived.Source)
			if ($jumpMsValue -lt 0) {
				throw ("the derived jump wait is negative (" + $jumpMsValue + " ms); pass -JumpMs")
			}
		}
	}
}

$scriptText = Get-BenchScript $jumpMsValue

Build-StagingRoot

$state = @{
	MainLtxWritten  = $false
	UserLtxBackedUp = $false
}
$exitCode = 0

try {
	Announce ("create " + $backupStamp)
	if (-not $DryRun) {
		Ensure-Directory $backupStamp
	}

	Announce ("write the " + $Mode + " script as " + $rootMainLtx + ":")
	foreach ($line in $scriptText.Split("`n")) {
		$shown = $line.TrimEnd("`r")
		if ($shown -ne "") {
			Say ("    " + $shown)
		}
	}
	if (-not $DryRun) {
		Ensure-Directory $rootConfig
		Write-Text $rootMainLtx $scriptText
	}
	$state.MainLtxWritten = $true

	if (Test-Path -LiteralPath $userLtx) {
		Copy-Named $userLtx (Join-Path $backupStamp "user.ltx")
		$state.UserLtxBackedUp = $true
		$userText = Read-Text $userLtx
	} else {
		Say ("[bench] no " + $userLtx + "; a new one is written with the benchmark values only")
		$userText = ""
	}
	$edited = Set-ConsoleValues $userText $userValues
	Announce ("write " + $userLtx)
	if (-not $DryRun) {
		Write-Text $userLtx $edited
	}

	if (Test-Path -LiteralPath $traceFile) {
		$stale = Join-Path $outDir ("stale_" + $traceName + "_" + $stamp + ".txt")
		Announce ("move the stale trace " + $traceFile + " -> " + $stale)
		if (-not $DryRun) {
			Move-Item -LiteralPath $traceFile -Destination $stale -Force
		}
	}

	$run = Start-Game $exe
	if ($null -ne $run) {
		Say ("[bench] game exited with code " + $run.ExitCode + ", killed at timeout: " + $run.Killed)
		if ($run.Killed) {
			$exitCode = 1
		}
		if (-not (Report-Run $traceFile)) {
			$exitCode = 1
		}
	}
} finally {
	if ($state.UserLtxBackedUp) {
		Copy-Named (Join-Path $backupStamp "user.ltx") $userLtx
	}
	if ($state.MainLtxWritten) {
		# The staging root goes back to a plain copy of the install: the install's own main.ltx
		# (when it has one) replaces the benchmark script, otherwise the script is removed.
		if (Test-Path -LiteralPath $installMainLtx) {
			Copy-Named $installMainLtx $rootMainLtx
		} else {
			Announce ("remove " + $rootMainLtx)
			if (-not $DryRun) {
				Remove-Item -LiteralPath $rootMainLtx -Force
			}
		}
	}
}

Say ("strafebot benchmark: done, exit code " + $exitCode)
exit $exitCode
