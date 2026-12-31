$ErrorActionPreference = "Stop"
$dir = Join-Path $env:ProgramFiles "Hajimu"
if (Test-Path $dir) { throw "Expected a fresh runner" }
$gitBin = Split-Path (Get-Command git.exe).Source
$env:Path = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\WindowsPowerShell\v1.0;$gitBin"
Remove-Item Env:HAJIMU_REGISTRY,Env:HAJIMU_ALLOW_SCRIPTS -ErrorAction SilentlyContinue
if (Get-Command gcc,cmake,make,openssl,hajimu -ErrorAction SilentlyContinue) { throw "Non-clean PATH" }
$before = [Environment]::GetEnvironmentVariable("Path","Machine")
function Setup {
  $result = Start-Process .\hajimu_setup.exe -ArgumentList "/S" -Wait -PassThru
  if ($result.ExitCode) { throw "Installer failed: $($result.ExitCode)" }
}
Setup
Setup
$paths = [Environment]::GetEnvironmentVariable("Path","Machine") -split ";"
if (@($paths | Where-Object { $_ -eq $dir }).Count -ne 1) { throw "PATH registration failed" }
$env:Path = "$dir;$env:Path"
function Run-Hajimu {
  & "$dir\hajimu.exe" @args
  if ($LASTEXITCODE) { throw "hajimu failed (exit $LASTEXITCODE, cwd $PWD): $args" }
}
Run-Hajimu --version
# 解決済みのパスを入れ子で保持し、別表記で同じモジュールを読んでも初期化は一度だけ。
$imports = Join-Path $env:RUNNER_TEMP "nested imports"
New-Item -ItemType Directory -Path (Join-Path $imports "lib") -Force | Out-Null
Push-Location $imports
try {
  Set-Content lib/leaf.haj 'print("leaf-loaded")' -Encoding utf8NoBOM
  Set-Content lib/wrapper.haj 'import "leaf.haj" as Leaf' -Encoding utf8NoBOM
  Set-Content main.haj @('import "lib/wrapper.haj" as Wrapper', 'import "./lib/leaf.haj" as Again', 'print("done")') -Encoding utf8NoBOM
  $lines = @(Run-Hajimu main.haj)
  if (($lines -join "|") -cne "leaf-loaded|done") { throw "Nested import failed: $lines" }
} finally {
  Pop-Location
}
foreach ($file in @("lsp.cjs","dap.cjs","protocol.cjs","publish.cjs","api.json")) {
  if (!(Test-Path "$dir\tools\$file" -PathType Leaf)) { throw "Missing developer tool: $file" }
}
$appPath = Join-Path $env:RUNNER_TEMP "portable app"
$appSource = Join-Path $env:RUNNER_TEMP "portable.jp"
Set-Content $appSource 'print(引数[0])' -Encoding utf8NoBOM
Run-Hajimu build --app $appSource $appPath
Remove-Item $appSource
$index = Get-Content "$dir\registry\index.json" -Raw -Encoding utf8 | ConvertFrom-Json
$names = @($index.packages.psobject.Properties | Where-Object {
  $null -eq $_.Value.targets -or $_.Value.targets -contains "windows-x64"
} | ForEach-Object { $_.Name })
if ($names.Count -lt 41) { throw "Incomplete registry" }
foreach ($name in $names) {
  if ($index.packages.$name.kind -eq 'script') {
    if ($index.packages.$name.commit -notmatch '^[a-f0-9]{40}$') { throw "Missing script commit: $name" }
    continue
  }
  $hash = $index.packages.$name.'windows-x64'
  if ((Get-FileHash "$dir\registry\binaries\$hash.hjp").Hash -ne $hash) { throw "Bad package: $name" }
}
foreach ($name in $names) {
  $project = Join-Path $env:RUNNER_TEMP "test $name"
  New-Item -Type Directory $project | Out-Null
  Push-Location $project
  Run-Hajimu pkg init
  Run-Hajimu pkg add $name
  Run-Hajimu pkg audit
  Set-Content main.jp "取り込む `"$name`" として 試験`n表示(`"load-ok`")" -Encoding utf8NoBOM
  # Extend PATH only for the optional external runtimes.
  $cleanPath = $env:Path
  try {
    if ($name -in @("hajimu_sqlite", "hajimu_dataframe", "hajimu_postgres", "hajimu_image", "hajimu_plot", "hajimu_zip", "hajimu_python", "hajimu_browser", "hajimu_pdf", "hajimu_jobs", "hajimu_exchange")) {
      if (-not $env:HJP_RUNTIME) { throw "Set HJP_RUNTIME to the UCRT64 bin directory" }
      $env:Path = "$cleanPath;$env:HJP_RUNTIME"
    }
    if ((Run-Hajimu main.jp) -notcontains "load-ok") { throw "Import failed: $name" }
  } finally {
    $env:Path = $cleanPath
  }
  Run-Hajimu pkg remove $name
  Pop-Location
}
$result = Start-Process "$dir\Uninstall Hajimu.exe" -ArgumentList "/S" -PassThru -Wait
if ($result.ExitCode -or (Test-Path "$dir\hajimu.exe")) { throw "Uninstall failed" }
if ([Environment]::GetEnvironmentVariable("Path","Machine") -ne $before) { throw "PATH not restored" }
$env:Path = "$env:SystemRoot\System32;$env:SystemRoot"
$probe = & "$appPath\app.exe" 'portable-ok'
if ($LASTEXITCODE -or $probe -ne 'portable-ok') { throw "Standalone app failed after uninstall" }
Write-Host "Installer, reinstall, $($names.Count) imports, removal and PATH restoration passed."
