# Builds and verifies one Waymark release; stops at the first failure.
# Usage: powershell -ExecutionPolicy Bypass -File tools\release\release.ps1 -Version 0.9.0 -Previous 2026.11.18.1 -Edition Public
#   -Version   the new version; resources\build_version.hpp, version.rc2, both manifests and release-notes\<Version>.txt must already say it.
#   -Previous  the release whose build\NativeUnifiedArchiveWorkspace-<Previous> and ...Packed-<Previous> folders are reused.
#              Leave it out for a clean public build from the verified public seed (see README.md).
param([Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+(\.[1-9]\d*)?$')][string]$Version,
      [ValidatePattern('^\d+\.\d+\.\d+(\.\d+)?$')][string]$Previous,
      [ValidateSet('Public', 'Private')][string]$Edition)
if (-not $Edition) { throw 'Specify -Edition Public or -Edition Private' }
$Edition = if ($Edition -ieq 'Public') { 'Public' } else { 'Private' }
if (-not $Previous -and $Edition -cne 'Public') { throw 'The Private edition needs -Previous' }
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\release-scan-common.ps1"
Assert-ReleasePythonEnvironment
Set-ReleaseEdition $Edition
$here = $PSScriptRoot
$suite = (Resolve-Path "$here\..\..").Path
$work = Join-Path $suite "build\Release-$Version"
$published = Join-Path $suite "build\Waymark-Release-$Version"
$out = Join-Path $work 'Downloads'
if ($Edition -ceq 'Private' -and -not (Test-Path "$suite\resources\publisher_private.hpp" -PathType Leaf)) {
  throw 'The Private edition requires the local publisher header'
}
$updateKey = "$suite\resources\update_signing_key.private"
if ($Edition -ceq 'Public' -and (!(Test-Path -LiteralPath $updateKey -PathType Leaf) -or
    !(Test-Path -LiteralPath "$suite\resources\update_public_key.inc" -PathType Leaf))) {
  throw 'Missing update key pair. Restore it or, for first use only, run update_sign.exe make-key resources\update_signing_key.private resources\update_public_key.inc'
}
$env:WAYMARK_RELEASE_VERSION = $Version
$env:WAYMARK_RELEASE_PREVIOUS = $Previous
Set-Location $suite
$buildClock = [Diagnostics.Stopwatch]::StartNew()
# Each step prints its minutes, so a slow step shows in the log.
function Step($name, [scriptblock]$body) { $clock = [Diagnostics.Stopwatch]::StartNew(); "== $name"; & $body; "   ok: $name ({0:N1} min)" -f $clock.Elapsed.TotalMinutes }
function Py($script, [string[]]$more, $log) { Run python (@("`"$here\$script`"") + $more) $log }
# PowerShell 5.1 breaks quoted paths passed to "cmd /c" directly; Start-Process hands cmd /s the line unchanged.
# Wait for cmd itself, not its whole process tree: Start-Process -Wait also waits for Visual Studio's lingering vctip.exe.
# ($p.Handle is read first so ExitCode stays available after the wait.)
function BatchStart($script, [string[]]$arguments, $log) { $line = '/s /c ""' + $script + '" ' + (($arguments | ForEach-Object { '"' + $_ + '"' }) -join ' ') + '"'; $p = Start-Process cmd.exe -ArgumentList $line -NoNewWindow -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"; $null = $p.Handle; $p }
function Batch($script, [string[]]$arguments, $log) { $p = BatchStart $script $arguments $log; $p.WaitForExit(); $p.ExitCode }
function CmdStep($script, [string[]]$arguments, $log) { $code = Batch $script $arguments $log; if ($code -ne 0) { Get-Content $log, "$log.err" -Tail 5; throw "failed ($code): $script $arguments" } }

python "$here\check-7zip.py"; if ($LASTEXITCODE -ne 0) { throw '7-Zip version check failed' }
python "$here\check-version.py"; if ($LASTEXITCODE -ne 0) { throw 'version check failed' }
foreach ($folder in $work, $published, (Join-Path $suite "build\NativeUnifiedArchiveWorkspace-$Version"), (Join-Path $suite "build\NativeUnifiedArchivePacked-$Version")) { if (Test-Path $folder) { throw "$folder already exists; remove it or choose another version" } }
New-Item -ItemType Directory -Path $work | Out-Null
New-Item -ItemType Directory -Path $out, "$out\Tests" | Out-Null

# WayMon (Apps\startup-process\process-ui) builds into its own build-<arch> folders, so it runs alongside the native build:
# both environment workers first (the app embeds their hashes), then the apps and their 18 suites. One cmd runs the chain.
$waymonUi = (Resolve-Path "$suite\Apps\startup-process\process-ui").Path
$waymonSteps = @(@('amd64 worker', 'waymon-worker-amd64'), @('x86 worker', 'waymon-worker-x86'), @('amd64', 'waymon-amd64'), @('x86', 'waymon-x86'))
# run.cmd uses %1 inside quoted paths, so its plain arguments go unquoted.
$waymonChain = ($waymonSteps | ForEach-Object { 'call "' + "$waymonUi\run.cmd" + '" ' + $_[0] + ' >"' + "$work\$($_[1]).log" + '" 2>&1' }) -join ' && '
$waymon = Start-Process cmd.exe -ArgumentList ('/s /c "' + $waymonChain + '"') -NoNewWindow -PassThru -RedirectStandardOutput "$work\waymon.log" -RedirectStandardError "$work\waymon.log.err"; $null = $waymon.Handle
# x64 and x86 build side by side: separate output folders, nothing shared. The suites below stay one architecture
# at a time, because some fixtures use fixed registry test keys.
Step 'native build X64 and X86' {
  $builds = foreach ($a in 'X64', 'X86') { [pscustomobject]@{ Arch = $a; Log = "$work\native-$a.log"; Process = BatchStart "$here\build-native.cmd" @($a, $work) "$work\native-$a.log" } }
  foreach ($b in $builds) { $b.Process.WaitForExit() }
  foreach ($b in $builds) { if ($b.Process.ExitCode -ne 0) { Get-Content $b.Log, "$($b.Log).err" -Tail 5; throw "failed ($($b.Process.ExitCode)): native build $($b.Arch)" } }
}
foreach ($a in 'X64', 'X86') {
  Step "native suites $a" { Py 'safe-suites.py' @($a) "$work\suite-$a.log" }
  Step "Home UI test $a" { $p = Start-Process "$work\Review\Native\$a\WaymarkHome-preview.exe" -ArgumentList '--ui-test', "`"$work\home-ui-$a.log`"" -Wait -PassThru; Get-Content "$work\home-ui-$a.log" | Select-Object -First 1; if ($p.ExitCode -ne 0) { throw "Home UI test $a failed" } }
  Step "WayFile build $a" { CmdStep "$here\build-files.cmd" @($a, "$work\Files\$a") "$work\files-$a.log" }
}
Step 'rebuilt programs carry the version' {
  $exes = Get-ChildItem "$work\Review\Native\X64", "$work\Review\Native\X86" -Filter 'Waymark*.exe' | Where-Object Name -notlike '*-tests.exe' # unit-test programs carry no version
  $exes += Get-ChildItem "$work\Files\X64", "$work\Files\X86" -Filter '*.exe'
  $wrong = $exes | Where-Object { $_.VersionInfo.ProductVersion -ne $Version }
  if ($wrong) { $wrong | ForEach-Object { "   $($_.FullName): $($_.VersionInfo.ProductVersion)" }; throw 'programs with another version' }
  "   $($exes.Count) programs say $Version"
}
Step 'WayMon build (started with the native build)' {
  $waymon.WaitForExit()
  if ($waymon.ExitCode -ne 0) { $last = $waymonSteps | Where-Object { Test-Path "$work\$($_[1]).log" } | Select-Object -Last 1; Get-Content "$work\$($last[1]).log" -Tail 5; throw "failed ($($waymon.ExitCode)): WayMon run.cmd $($last[0])" }
  foreach ($a in 'amd64', 'x86') { if ((Select-String -Path "$work\waymon-$a.log" -Pattern '^PASS').Count -lt 18) { throw "WayMon suites $a incomplete (see $work\waymon-$a.log)" } }
}
# WayStart (Startup Manager until 0.9.7) is rebuilt from its sources each release (until 0.9.6 the 13 Nov binary was carried forward).
foreach ($a in 'X64', 'X86') { Step "WayStart build $a" { CmdStep "$here\build-startup.cmd" @($a, "$work\Startup\$a") "$work\startup-$a.log" } }
Step 'WayFile self-tests' { Py 'wayfile-selftest.py' @() "$work\wayfile-selftest.log" }
# Waymark PE (0.9.8.5): the hub and the PE Builder ship inside the runtime, so both are built before staging.
Step 'PE hub build' {
  CmdStep "$suite\tools\pe\build-hub.cmd" @($work, "$work\WaymarkPE.exe") "$work\pe-hub.log"
  if ((Get-Item -LiteralPath "$work\WaymarkPE.exe").VersionInfo.ProductVersion -ne $Version) { throw 'PE hub has another version' }
}
Step 'PE Builder build' {
  CmdStep "$suite\tools\pe\build-pe-builder.cmd" @($work, "$work\WaymarkPEBuilder.exe") "$work\pe-builder.log"
  if ((Get-Item -LiteralPath "$work\WaymarkPEBuilder.exe").VersionInfo.ProductVersion -ne $Version) { throw 'PE Builder has another version' }
}
Step 'stage' { Py 'stage.py' @() "$work\stage.log" }
Step 'plain portable starter' { CmdStep "$here\build-plain.cmd" @($work) "$work\plain-build.log" }
Step 'staged publisher' {
  $stageRoot = Join-Path $suite "build\NativeUnifiedArchiveWorkspace-$Version\Runtime"
  $starter = Join-Path $work 'Plain-Waymark.exe'
  $script:publisher = (Get-Item -LiteralPath $starter).VersionInfo.CompanyName
  if ([string]::IsNullOrWhiteSpace($publisher) -or (($publisher -ceq 'mcekinci') -ne ($Edition -ceq 'Public'))) {
    throw 'The starter publisher does not match the selected edition'
  }
  foreach ($arch in 'X64', 'X86') {
    $homeExe = Get-Item -LiteralPath (Join-Path $stageRoot "Apps\Legacy\$arch\WaymarkHome.exe")
    if ($homeExe.VersionInfo.CompanyName -cne $publisher) { throw "Staged Home publisher differs for $arch" }
  }
}
Step 'stage release notes' { Copy-Item -LiteralPath "$suite\release-notes\$Version.txt" -Destination "$work\CHANGES.txt" }
Step 'public Windows privacy' { if ($Edition -ceq 'Public') { Py 'privacy_scan.py' @() "$work\windows-privacy.log" } }
Step 'sign plain portable starter' { Run python @('tools/sign_files.py', ('"{0}"' -f (Join-Path $work 'Plain-Waymark.exe'))) "$work\plain-sign.log" }
Step 'pack' { Py 'pack-windows.py' @() "$work\pack.log" }
Step 'packed publisher' {
  foreach ($name in 'Waymark.exe', 'File Manager.exe') {
    $launcher = Get-Item -LiteralPath (Join-Path $suite "build\NativeUnifiedArchivePacked-$Version\$name")
    if ($launcher.VersionInfo.CompanyName -cne $publisher) {
      throw "Packed launcher publisher differs for $name"
    }
  }
}
# setup-build.cmd passes the payload folder to cl unquoted, so it gets the path relative to the suite (no spaces).
Step 'setup' { CmdStep "$here\setup-build.cmd" @("$out\Tests", "build\NativeUnifiedArchivePacked-$Version") "$work\setup-build.log"; Get-Content "$work\setup-build.log" -Tail 1 }
Step 'verify setup' { Py 'verify-setup.py' @() "$work\verify-setup.log" }
Step 'setup publisher' {
  foreach ($name in 'Waymark-Setup.exe', 'Uninstall Waymark.exe') {
    $setupProgram = Get-Item -LiteralPath (Join-Path "$out\Tests" $name)
    if ($setupProgram.VersionInfo.CompanyName -cne $publisher) { throw "Setup publisher differs for $name" }
  }
}
Step 'verify packed' { Py 'verify-packed.py' @() "$work\verify-packed.log" }
Step 'assemble' { Py 'assemble.py' @() "$work\assemble.log" }
if ($Edition -ceq 'Public') {
  Step 'sign download checksums' {
    CmdStep "$here\build-update-sign.cmd" @($work) "$work\update-sign.log"
    & "$work\update_sign.exe" sign $updateKey "$out\SHA256SUMS.txt" "$out\SHA256SUMS.txt.sig"
    if ($LASTEXITCODE -ne 0) { throw 'Update signing failed' }
  }
}
Step 'publish verified downloads' {
  $expected = Get-ShippedFiles $here $out
  $streams = [Collections.ArrayList]::new()
  try {
    $hashes = Get-LockedReleaseHashes $out $expected $streams $suite
    Step 'verify downloads' { Py 'verify-packed.py' @('--downloads') "$work\verify-downloads.log" }
    $files = foreach ($name in $expected) { [ordered]@{ name = $name; sha256 = $hashes[$name] } }
    $pending = Join-Path $work 'BUILD-RESULT.json.new'
    [ordered]@{ schema = 1; version = $Version; edition = $Edition; status = 'passed'; files = @($files) } |
      ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $pending -Encoding UTF8
    [IO.File]::Move($pending, (Join-Path $work 'BUILD-RESULT.json'))
  } finally {
    foreach ($stream in $streams) { $stream.Dispose() }
  }
  [IO.Directory]::Move($out, $published)
}
"RELEASE BUILD PASS: $Version ($Edition) in {0:N0} min" -f $buildClock.Elapsed.TotalMinutes
Get-ChildItem $published -File | Select-Object Name, Length | Format-Table -AutoSize | Out-String
