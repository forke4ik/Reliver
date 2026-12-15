$ErrorActionPreference = "Stop"

$root = Split-Path $PSScriptRoot -Parent
$buildDir = Join-Path $root "build"
$resDir = Join-Path $root "resources"
$stageDir = Join-Path $buildDir "installer_stage"
$payloadZip = Join-Path $buildDir "ReliverPayload.zip"
$stubExe = Join-Path $buildDir "reliver_setup_stub.exe"
$outSetupBuild = Join-Path $buildDir "ReliverSetup.exe"
$outSetupRoot = Join-Path $root "ReliverSetup.exe"

if (-not (Test-Path (Join-Path $buildDir "reliver.exe"))) {
    throw "reliver.exe not found in $buildDir. Run build.ps1 first."
}
if (-not (Test-Path $stubExe)) {
    throw "reliver_setup_stub.exe not found in $buildDir. Run build.ps1 first."
}

if (Test-Path $stageDir) {
    Remove-Item -Recurse -Force $stageDir
}
New-Item -ItemType Directory -Path $stageDir | Out-Null

# 1. Copy reliver.exe, unins000.exe, and reliver.ico
Copy-Item (Join-Path $buildDir "reliver.exe") -Destination $stageDir -Force
Copy-Item (Join-Path $resDir "reliver.ico") -Destination $stageDir -Force
$uninsExe = Join-Path $buildDir "unins000.exe"
if (Test-Path $uninsExe) {
    Copy-Item $uninsExe -Destination (Join-Path $stageDir "unins000.exe") -Force
    Copy-Item $uninsExe -Destination (Join-Path $root "unins000.exe") -Force
}

# 2. Copy all runtime DLLs from buildDir
Get-ChildItem -Path $buildDir -Filter "*.dll" -File | ForEach-Object {
    Copy-Item $_.FullName -Destination $stageDir -Force
}

# 3. Copy Qt plugin folders deployed by windeployqt
$qtPluginDirs = @("platforms", "styles", "imageformats", "iconengines", "tls", "generic", "networkinformation")
foreach ($dirName in $qtPluginDirs) {
    $srcDir = Join-Path $buildDir $dirName
    if (Test-Path $srcDir) {
        Copy-Item $srcDir -Destination (Join-Path $stageDir $dirName) -Recurse -Force
    }
}

# 4. Create ReliverPayload.zip using Windows tar.exe
if (Test-Path $payloadZip) {
    Remove-Item -Force $payloadZip
}
Push-Location $stageDir
tar.exe -a -c -f $payloadZip *
if ($LASTEXITCODE -ne 0) {
    Pop-Location
    throw "tar.exe failed to create payload zip"
}
Pop-Location

# 5. Combine reliver_setup_stub.exe + ReliverPayload.zip + 32-byte SfxFooter -> ReliverSetup.exe
$stubBytes = [System.IO.File]::ReadAllBytes($stubExe)
$zipBytes = [System.IO.File]::ReadAllBytes($payloadZip)

$payloadOffset = [uint64]$stubBytes.LongLength
$payloadSize = [uint64]$zipBytes.LongLength

$fs = [System.IO.File]::Open($outSetupBuild, [System.IO.FileMode]::Create, [System.IO.FileAccess]::Write)
$bw = New-Object System.IO.BinaryWriter($fs)

$bw.Write($stubBytes)
$bw.Write($zipBytes)
$bw.Write([uint64]$payloadOffset)
$bw.Write([uint64]$payloadSize)

# Magic: "RELIVER_SFX_V1\0\0" (16 bytes)
$magic = New-Object byte[] 16
$ascii = [System.Text.Encoding]::ASCII.GetBytes("RELIVER_SFX_V1")
[Array]::Copy($ascii, 0, $magic, 0, $ascii.Length)
$bw.Write($magic)

$bw.Flush()
$bw.Dispose()
$fs.Dispose()

Copy-Item $outSetupBuild -Destination $outSetupRoot -Force

$mb = [Math]::Round(((Get-Item $outSetupRoot).Length / 1MB), 1)
Write-Host "Successfully built standalone installer:"
Write-Host "  -> $outSetupRoot ($mb MB)"
Write-Host "  -> $outSetupBuild ($mb MB)"
