# Run from PowerShell 7 in a clean shell. The build uses Build Tools, not the VS 2022 default compiler.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$vswhere = Join-Path (Get-Item 'Env:ProgramFiles(x86)').Value 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -version '[18.0,19.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio 18 Build Tools with MSVC 14.52+ x64 is required.' }
& (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
if (!(Get-Command ninja -ErrorAction SilentlyContinue)) {
    $ninja = & $vswhere -products '*' -find 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe' | Select-Object -First 1
    if (!$ninja) { throw 'Ninja is required.' }
    $env:Path = (Split-Path $ninja -Parent) + ';' + $env:Path
}
function Invoke-BuildCommand {
    $program, $options = $args
    & $program @options
    if ($LASTEXITCODE) { throw "$program failed ($LASTEXITCODE)" }
}
$build = Join-Path $root 'bin\v145'
$out = Join-Path $root 'bin\MacDock2'
$env:CXX = (Get-Command cl.exe).Source
Invoke-BuildCommand cmake -S $PSScriptRoot -B $build -G Ninja '-DCMAKE_BUILD_TYPE=Release' '-DBUILD_TESTING=ON'
Invoke-BuildCommand cmake --build $build --parallel 6
Invoke-BuildCommand ctest --test-dir $build --output-on-failure
Invoke-BuildCommand cmake --install $build --prefix $out
$package = @('MacDock.exe', 'MacDock.Settings.exe', 'README.md', 'RESULTS.md') | ForEach-Object { Join-Path $out $_ }
Compress-Archive -LiteralPath $package -DestinationPath (Join-Path $root 'bin\MacDock2-win-x64.zip') -Force
