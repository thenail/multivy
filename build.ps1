# Restores NuGet packages, builds everything and runs the tests.
#
#   .\build.ps1                      Debug, x64
#   .\build.ps1 -Configuration Release -Platform ARM64
#   .\build.ps1 -Store               Release, plus an MSIX package for the Microsoft Store
#   .\build.ps1 -Store -Register     ... and registers its layout on this PC (Developer Mode)
#
# Output: build\<Platform>\<Configuration>\Multivy\Multivy.exe
#         build\store\Multivy-store-<version>.msix (x64), Multivy-store-ARM64-<version>.msix
#
# As Kabelpost's build.ps1 makes them (DESIGN.md section 17). The installer
# and the zip come in M6.
#
# Needs Visual Studio 2026 with the C++ desktop workload and the Windows App
# SDK C++ component (Microsoft.VisualStudio.Component.WindowsAppSdkSupport.Cpp).
param(
    [ValidateSet('Debug', 'Release')] [string] $Configuration = 'Debug',
    [ValidateSet('x64', 'ARM64')] [string] $Platform = 'x64',
    [switch] $SkipTests,
    [switch] $Store,
    [switch] $Register,
    [switch] $SkipBuild
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

# A Debug build needs the debug CRT, which only developer machines have.
if ($Store) { $Configuration = 'Release' }

if (-not $SkipBuild) {
    # C++ projects restore packages.config with nuget.exe; fetch it on first use.
    $nuget = Join-Path $root 'tools\nuget.exe'
    if (-not (Test-Path $nuget)) {
        New-Item -ItemType Directory -Force (Split-Path $nuget) | Out-Null
        Invoke-WebRequest 'https://dist.nuget.org/win-x86-commandline/latest/nuget.exe' -OutFile $nuget
    }
    & $nuget restore (Join-Path $root 'src\Multivy\packages.config') `
        -PackagesDirectory (Join-Path $root 'packages') -NonInteractive -Verbosity quiet

    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $msbuild = & $vswhere -latest -prerelease -requires Microsoft.Component.MSBuild `
        -find 'MSBuild\**\Bin\amd64\MSBuild.exe' | Select-Object -First 1

    & $msbuild (Join-Path $root 'Multivy.slnx') `
        -p:Configuration=$Configuration -p:Platform=$Platform -nologo -v:minimal -m
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    # The tests exercise the Core library, which is the same on every platform;
    # they can only run where the build's platform matches the machine's.
    if (-not $SkipTests -and $Platform -eq 'x64') {
        & (Join-Path $root "build\$Platform\$Configuration\Multivy.Tests.exe")
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
}

$app = Join-Path $root "build\$Platform\$Configuration\Multivy"

# The files a release takes: the build folder, less the linker's by-products
# and the logs a run leaves beside the exe.
function Get-AppFiles {
    $skip = 'trace.txt', 'probe.txt'
    Get-ChildItem $app -Recurse -File |
        Where-Object { $_.Extension -notin '.pdb', '.lib', '.exp', '.ilk' } |
        Where-Object { -not ($_.DirectoryName -eq $app -and $_.Name -in $skip) }
}

if ($Store) {
    # The same files, with the package manifest and its logos, packed as an
    # MSIX (see packaging\store\README.md).
    $version = (Get-Item (Join-Path $app 'Multivy.exe')).VersionInfo.FileVersion
    $name = if ($Platform -eq 'ARM64') { "Multivy-store-ARM64-$version.msix" } else { "Multivy-store-$version.msix" }
    $outDir = Join-Path $root 'build\store'
    $layout = Join-Path $outDir "layout\$Platform"

    # A registered layout is in use by Windows; it is unregistered first.
    $registered = Get-AppxPackage -Name 'Multivy.Dev' -ErrorAction SilentlyContinue
    if ($registered -and $registered.InstallLocation -eq $layout) { Remove-AppxPackage $registered.PackageFullName }

    Remove-Item $layout -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $layout | Out-Null

    Get-AppFiles | ForEach-Object {
        $target = Join-Path $layout $_.FullName.Substring($app.Length + 1)
        New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
        Copy-Item $_.FullName $target
    }
    Copy-Item (Join-Path $root 'packaging\store\Images') $layout -Recurse

    (Get-Content (Join-Path $root 'packaging\store\Package.appxmanifest') -Raw).
        Replace('$Version$', $version).Replace('$Architecture$', $Platform.ToLowerInvariant()) |
        Set-Content (Join-Path $layout 'AppxManifest.xml') -Encoding utf8 -NoNewline

    $makeappx = Get-ChildItem (Join-Path $root 'packages') -Recurse -Filter makeappx.exe |
        Where-Object { $_.Directory.Name -eq 'x64' } | Select-Object -First 1 -ExpandProperty FullName
    $output = & $makeappx pack /o /d $layout /p (Join-Path $outDir $name)
    if ($LASTEXITCODE -ne 0) { $output; exit $LASTEXITCODE }

    # -Register: the layout itself, registered as a package without signing,
    # which Windows allows in Developer Mode. For trying the packaged build.
    if ($Register) {
        Add-AppxPackage -Register (Join-Path $layout 'AppxManifest.xml')
        Write-Host "Registered $((Get-AppxPackage -Name 'Multivy.Dev').PackageFullName)"
    }
}
