param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Debug',
    [switch]$Run,
    [switch]$SmokeTest
)

$ErrorActionPreference = 'Stop'
$baseline = '9e593bb18ea69cc5095e012465dcd675a822ed0d'
Push-Location $PSScriptRoot
try {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (!(Test-Path $vswhere)) { throw 'Visual Studio Installer / vswhere.exe was not found.' }
    $vs = & $vswhere -all -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -Last 1
    if (!$vs) { throw 'Install the Desktop development with C++ workload in Visual Studio.' }
    & (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    if (!(Test-Path "$env:VULKAN_SDK\Bin\glslc.exe")) { throw 'Install Vulkan SDK and restart the terminal to refresh VULKAN_SDK.' }
    if (!(Test-Path '.vcpkg')) {
        & git clone --depth 1 --branch 2026.07.29 https://github.com/microsoft/vcpkg.git .vcpkg
        if ($LASTEXITCODE -ne 0) { throw 'vcpkg clone failed.' }
    }
    $actual = & git -C .vcpkg rev-parse HEAD
    if ($LASTEXITCODE -ne 0 -or $actual -ne $baseline) { throw 'Unexpected vcpkg checkout. Expected the pinned 2026.07.29 baseline.' }
    if (!(Test-Path '.vcpkg\vcpkg.exe')) {
        & .\.vcpkg\bootstrap-vcpkg.bat -disableMetrics
        if ($LASTEXITCODE -ne 0) { throw 'vcpkg bootstrap failed.' }
    }
    $preset = $Configuration.ToLowerInvariant()
    & cmake --preset $preset
    if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }
    & cmake --build --preset $preset
    if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }
    & ctest --preset $preset
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
    $exe = Join-Path $PSScriptRoot "out\$preset\bin\fits.exe"
    if ($SmokeTest) {
        & $exe --smoke-test
        if ($LASTEXITCODE -ne 0) { throw 'Vulkan smoke test failed.' }
    }
    if ($Run) {
        & $exe
        if ($LASTEXITCODE -ne 0) { throw 'FITS exited with an error.' }
    }
} finally {
    Pop-Location
}
