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
$env:WAYMARK_RELEASE_VERSION = $Version
$env:WAYMARK_RELEASE_PREVIOUS = $Previous
Set-Location $suite
function Step($name, [scriptblock]$body) { "== $name"; & $body; "   ok: $name" }
function Py($script, [string[]]$more, $log) { Run python (@("`"$here\$script`"") + $more) $log }
# PowerShell 5.1 breaks quoted paths passed to "cmd /c" directly; Start-Process hands cmd /s the line unchanged.
# Wait for cmd itself, not its whole process tree: Start-Process -Wait also waits for Visual Studio's lingering vctip.exe.
# ($p.Handle is read first so ExitCode stays available after the wait.)
function Batch($script, [string[]]$arguments, $log) { $line = '/s /c ""' + $script + '" ' + (($arguments | ForEach-Object { '"' + $_ + '"' }) -join ' ') + '"'; $p = Start-Process cmd.exe -ArgumentList $line -NoNewWindow -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"; $null = $p.Handle; $p.WaitForExit(); $p.ExitCode }
function CmdStep($script, [string[]]$arguments, $log) { $code = Batch $script $arguments $log; if ($code -ne 0) { Get-Content $log, "$log.err" -Tail 5; throw "failed ($code): $script $arguments" } }

python "$here\check-7zip.py"; if ($LASTEXITCODE -ne 0) { throw '7-Zip version check failed' }
python "$here\check-version.py"; if ($LASTEXITCODE -ne 0) { throw 'version check failed' }
foreach ($folder in $work, $published, (Join-Path $suite "build\NativeUnifiedArchiveWorkspace-$Version"), (Join-Path $suite "build\NativeUnifiedArchivePacked-$Version")) { if (Test-Path $folder) { throw "$folder already exists; remove it or choose another version" } }
New-Item -ItemType Directory -Path $work | Out-Null
New-Item -ItemType Directory -Path $out, "$out\Tests" | Out-Null

foreach ($a in 'X64', 'X86') {
  Step "native build $a" { CmdStep "$here\build-native.cmd" @($a, $work) "$work\native-$a.log" }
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
# WayMon is built outside the native build: both environment workers first (the app embeds their hashes), then the apps and their 18 suites.
Step 'WayMon build' {
  $ui = (Resolve-Path "$suite\Apps\startup-process\process-ui").Path
  # run.cmd uses %1 inside quoted paths, so its plain arguments go unquoted (Batch would quote them).
  $runUi = { param($arguments, $log) $p = Start-Process cmd.exe -ArgumentList ('/s /c ""' + "$ui\run.cmd" + '" ' + $arguments + '"') -NoNewWindow -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"; $null = $p.Handle; $p.WaitForExit(); if ($p.ExitCode -ne 0) { Get-Content $log, "$log.err" -Tail 5; throw "failed ($($p.ExitCode)): run.cmd $arguments" } }
  foreach ($a in 'amd64', 'x86') { & $runUi "$a worker" "$work\waymon-worker-$a.log" }
  foreach ($a in 'amd64', 'x86') { & $runUi $a "$work\waymon-$a.log"; if ((Select-String -Path "$work\waymon-$a.log" -Pattern '^PASS').Count -lt 18) { throw "WayMon suites $a incomplete (see $work\waymon-$a.log)" } }
}
# WayStart (Startup Manager until 0.9.7) is rebuilt from its sources each release (until 0.9.6 the 13 Nov binary was carried forward).
foreach ($a in 'X64', 'X86') { Step "WayStart build $a" { CmdStep "$here\build-startup.cmd" @($a, "$work\Startup\$a") "$work\startup-$a.log" } }
Step 'WayFile self-tests' { Py 'wayfile-selftest.py' @() "$work\wayfile-selftest.log" }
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
if ($env:WAYMARK_PUBLIC_RELEASE -eq '1') {
  Step 'PE hub build' {
    CmdStep "$suite\tools\pe\build-hub.cmd" @($work, "$work\WaymarkPE.exe") "$work\pe-hub.log"
    if ((Get-Item -LiteralPath "$work\WaymarkPE.exe").VersionInfo.ProductVersion -ne $Version) { throw 'PE hub has another version' }
  }
  Step 'PE Builder build' {
    CmdStep "$suite\tools\pe\build-pe-builder.cmd" @($work, "$work\WaymarkPEBuilder.exe") "$work\pe-builder.log"
    if ((Get-Item -LiteralPath "$work\WaymarkPEBuilder.exe").VersionInfo.ProductVersion -ne $Version) { throw 'PE Builder has another version' }
  }
}
Step 'assemble' { Py 'assemble.py' @() "$work\assemble.log" }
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
"RELEASE BUILD PASS: $Version ($Edition)"
Get-ChildItem $published -File | Select-Object Name, Length | Format-Table -AutoSize | Out-String
