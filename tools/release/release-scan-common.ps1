function Assert-ReleasePythonEnvironment {
  if (Test-Path Env:PYTHONOPTIMIZE) { throw 'Unset PYTHONOPTIMIZE before running release tooling' }
}

function Set-ReleaseEdition([string]$Edition) {
  $env:WAYMARK_PUBLIC_RELEASE = if ($Edition -ceq 'Public') { '1' } else { '0' }
}

function Run($exe, [string[]]$arguments, $log) {
  $p = Start-Process $exe -ArgumentList $arguments -NoNewWindow -Wait -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
  Get-Content -LiteralPath $log -Tail 3
  if ($p.ExitCode -ne 0) {
    Get-Content -LiteralPath "$log.err" -Tail 5
    throw "failed ($($p.ExitCode)): $exe $arguments"
  }
}

function Get-ShippedFiles([string]$Tools, [string]$Directory) {
  $names = python -B -c "import sys; sys.path.insert(0, sys.argv[1]); import release_env; print('\n'.join(sorted(release_env.shipped_files())))" $Tools
  if ($LASTEXITCODE -ne 0 -or -not $names) { throw 'could not read the shipped file list' }
  Assert-ReleaseDirectory $Directory
  $items = Get-ChildItem -LiteralPath $Directory -Force
  $found = @($items | Where-Object { -not $_.PSIsContainer } | ForEach-Object Name)
  if ($found.Count -ne $names.Count -or (Compare-Object $names $found -CaseSensitive) -or
      ($items | Where-Object { ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -or ($_.PSIsContainer -and $_.Name -cne 'Tests') })) {
    throw 'the release folder does not hold exactly the shipped files'
  }
  $names
}

function Assert-ReleaseDirectory([string]$Path) {
  for ($directory = [IO.DirectoryInfo]::new($Path); $directory; $directory = $directory.Parent) {
    if ($directory.Exists -and ($directory.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
      throw "release path traverses a link: $directory"
    }
  }
}

function Assert-UpdateSignature([string]$Directory, [string]$Suite) {
  $text = [IO.File]::ReadAllText("$Suite\resources\update_public_key.inc")
  if ($text -cnotmatch 'waymarkUpdateKey\[\]=\{([0-9,]+)\};') { throw 'Invalid update public key' }
  [byte[]]$blob = $Matches[1].TrimEnd(',').Split(',')
  $key = [Security.Cryptography.CngKey]::Import($blob, [Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
  try {
    $verifier = [Security.Cryptography.ECDsaCng]::new($key)
    try {
      $verifier.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
      if ($verifier.KeySize -ne 256 -or !$verifier.VerifyData(
          [IO.File]::ReadAllBytes("$Directory\SHA256SUMS.txt"),
          [IO.File]::ReadAllBytes("$Directory\SHA256SUMS.txt.sig"))) { throw 'Invalid update signature' }
    } finally { $verifier.Dispose() }
  } finally { $key.Dispose() }
}

function Get-LockedReleaseHashes([string]$Directory, [string[]]$Names, [Collections.IList]$Streams, [string]$Suite) {
  Assert-ReleaseDirectory $Directory
  $hashes = @{}
  foreach ($name in $Names) {
    $item = Get-Item -LiteralPath (Join-Path $Directory $name) -Force
    if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
      throw "release file is not a regular file: $name"
    }
    $stream = [IO.File]::Open($item.FullName, 'Open', 'Read', 'Read')
    [void]$Streams.Add($stream)
    $hashes[$name] = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash
  }
  python -B "$Suite\tools\release_checksums.py" $Directory --verify | Out-Host
  if ($LASTEXITCODE -ne 0) { throw 'checksums do not match locked release files' }
  if ($env:WAYMARK_PUBLIC_RELEASE -eq '1') { Assert-UpdateSignature $Directory $Suite }
  $hashes
}

function Read-ReleaseReceipt([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "required receipt is missing: $Path" }
  Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json
}

function Assert-ReleaseBuildReceipt($Receipt, [string]$Version, [string]$Edition, [hashtable]$Hashes) {
  if (($Receipt.schema -isnot [int] -and $Receipt.schema -isnot [long]) -or $Receipt.schema -ne 1 -or
      $Receipt.version -isnot [string] -or $Receipt.version -cne $Version -or
      $Receipt.edition -isnot [string] -or $Receipt.edition -cne $Edition -or
      $Receipt.status -isnot [string] -or $Receipt.status -cne 'passed' -or
      $Receipt.files -isnot [array] -or $Receipt.files.Count -ne $Hashes.Count) {
    throw 'a passing receipt for this version and edition is required'
  }
  $seen = @{}
  foreach ($file in $Receipt.files) {
    if ($file.name -isnot [string] -or $file.name -cnotin $Hashes.Keys -or $seen.ContainsKey($file.name) -or
        $file.sha256 -isnot [string] -or $file.sha256 -cnotmatch '\A[0-9a-fA-F]{64}\z' -or
        $file.sha256 -ne $Hashes[$file.name]) {
      throw 'release file hashes differ or the receipt is invalid'
    }
    $seen[$file.name] = $true
  }
}

function Assert-ReleaseScanPath([string]$Path, [string]$Source) {
  if ($Path -notmatch '^[A-Za-z]:\\') { throw 'scan path must be an absolute local path' }
  $full = [IO.Path]::GetFullPath($Path).TrimEnd('\')
  $excluded = [IO.Path]::GetFullPath($Source).TrimEnd('\')
  if ($full.Equals($excluded, [StringComparison]::OrdinalIgnoreCase) -or
      $full.StartsWith($excluded + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'the Defender scan must use a copy outside Source'
  }
  Assert-ReleaseDirectory $full
}

function Assert-ReleaseScanReceipt($Receipt, [string]$Version, [string]$Edition, [string]$Source, [hashtable]$Hashes) {
  Assert-ReleaseBuildReceipt $Receipt $Version $Edition $Hashes
  if (($Receipt.defenderExit -isnot [int] -and $Receipt.defenderExit -isnot [long]) -or
      $Receipt.defenderExit -ne 0 -or $Receipt.scanPath -isnot [string]) {
    throw 'a passing Defender scan receipt is required for this release'
  }
  Assert-ReleaseScanPath $Receipt.scanPath $Source
}
