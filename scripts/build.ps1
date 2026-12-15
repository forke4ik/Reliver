param([string]$Config = "Release", [switch]$Test)
# Сборка Reliver: MSVC + Ninja + vcpkg (FFmpeg) + Qt6
$ErrorActionPreference = "Stop"
$env:Path = [Environment]::GetEnvironmentVariable('Path','Machine') + ';' + [Environment]::GetEnvironmentVariable('Path','User')
$vs = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
$root = Split-Path $PSScriptRoot -Parent

# Очищаем объектные файлы целей перед сборкой, чтобы исключить рассинхрон заголовков в локализованном MSVC
$cmakeFilesDir = Join-Path $root "build\CMakeFiles"
foreach ($dir in @("reliver.dir", "reliver_core.dir", "reliver_cli.dir", "replay_buffer_test.dir", "reliver_setup_stub.dir", "unins000.dir")) {
    $p = Join-Path $cmakeFilesDir $dir
    if (Test-Path $p) {
        Remove-Item -Recurse -Force $p
    }
}

$cmd = "`"$vs`" && cd /d `"$root`" && cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=$Config " +
       "-DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake " +
       "-DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64 && cmake --build build"
if ($Test) { $cmd += " && ctest --test-dir build --output-on-failure" }
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& "$PSScriptRoot\build_installer.ps1"
exit $LASTEXITCODE
