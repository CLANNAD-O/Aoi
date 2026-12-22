[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')]
    [string] $Configuration = 'Release',

    [ValidateSet('x64', 'Win32', 'x86')]
    [string] $Platform = 'x64',

    [ValidateSet('quiet', 'minimal', 'normal', 'detailed', 'diagnostic')]
    [string] $Verbosity = 'minimal',

    [switch] $Rebuild,
    [switch] $Clean,
    [switch] $NoLog
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$solution    = Join-Path $projectRoot 'Nagisa.sln'
$platformToolset = $null

if (-not (Test-Path $solution)) {
    Write-Error "Solution not found: $solution"
    exit 1
}

function Resolve-Toolset {
    param([string] $InstallPath)

    $toolset143 = Join-Path $InstallPath 'VC\Tools\MSVC\14.3*'
    if (Get-Item $toolset143 -ErrorAction SilentlyContinue) {
        return 'v143'
    }

    $auxDir = Join-Path $InstallPath 'VC\Auxiliary\Build'
    if (Test-Path $auxDir) {
        $toolset = Get-ChildItem $auxDir `
            -Filter 'Microsoft.VCToolsVersion.v*.default.txt' -File |
            Sort-Object Name -Descending |
            Select-Object -First 1
        if ($toolset) {
            return [regex]::Match($toolset.Name, '\.(v\d+)\.').Groups[1].Value
        }
    }

    return $null
}

function Find-MSBuild {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $instances = @()
    if (Test-Path $vswhere) {
        $raw = & $vswhere -all -prerelease -products * `
            -requires Microsoft.Component.MSBuild `
            -format json
        if ($raw) {
            $parsed = $raw | ConvertFrom-Json
            if ($parsed) {
                $instances = @($parsed)
            }
        }
    }

    # Prefer any instance with v143 installed
    foreach ($instance in $instances) {
        $path = Join-Path $instance.installationPath 'MSBuild\Current\Bin\MSBuild.exe'
        if ((Test-Path $path) -and (Get-Item (Join-Path $instance.installationPath 'VC\Tools\MSVC\14.3*') -ErrorAction SilentlyContinue)) {
            $script:platformToolset = 'v143'
            return $path
        }
    }

    # Otherwise use the first instance reported by vswhere
    $first = $instances | Select-Object -First 1
    if ($first) {
        $path = Join-Path $first.installationPath 'MSBuild\Current\Bin\MSBuild.exe'
        if (Test-Path $path) {
            $script:platformToolset = Resolve-Toolset -InstallPath $first.installationPath
            return $path
        }
    }

    # Fallback: probe standard Visual Studio install directories (e.g., when vswhere returns [])
    $searchRoots = @(
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio'),
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio')
    )
    $candidates = @()
    foreach ($root in $searchRoots) {
        if (-not (Test-Path $root)) { continue }
        $msbuildFiles = Get-ChildItem $root -Depth 5 -Filter 'MSBuild.exe' -File -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\MSBuild\\Current\\Bin\\MSBuild\.exe$' }
        foreach ($file in $msbuildFiles) {
            $installPath = Split-Path (Split-Path (Split-Path (Split-Path $file.FullName -Parent) -Parent) -Parent) -Parent
            $toolset = Resolve-Toolset -InstallPath $installPath
            if ($toolset) {
                $candidates += [PSCustomObject]@{
                    MSBuild = $file.FullName
                    Toolset = $toolset
                    Path    = $installPath
                }
            }
        }
    }

    $preferred = $candidates | Where-Object { $_.Toolset -eq 'v143' } | Select-Object -First 1
    if (-not $preferred) {
        $preferred = $candidates | Sort-Object Toolset -Descending | Select-Object -First 1
    }
    if ($preferred) {
        $script:platformToolset = $preferred.Toolset
        return $preferred.MSBuild
    }

    return $null
}

$msbuild = Find-MSBuild
if (-not $msbuild) {
    Write-Error 'MSBuild with an MSVC C++ toolset (v143 or newer) was not found. Install Visual Studio (or Build Tools) with the C++ workload.'
    exit 1
}

$target = if ($Rebuild) { 'Rebuild' } elseif ($Clean) { 'Clean' } else { 'Build' }

$logDir = Join-Path $projectRoot 'build\logs'
if (-not $NoLog) {
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
    $stamp   = Get-Date -Format 'yyyyMMdd-HHmmss'
    $logFile = Join-Path $logDir "$stamp-$Configuration-$Platform.log"
}

$msbuildArgs = @(
    $solution,
    "/t:$target",
    "/p:Configuration=$Configuration",
    "/p:Platform=$Platform",
    "/v:$Verbosity",
    '/nologo',
    '/m'
)
if ($platformToolset) {
    $msbuildArgs += "/p:PlatformToolset=$platformToolset"
}
if (-not $NoLog) {
    $msbuildArgs += "/fl"
    $msbuildArgs += "/flp:LogFile=$logFile;Verbosity=detailed;Encoding=UTF-8"
}

Write-Host "MSBuild      : $msbuild"
Write-Host "Solution     : $solution"
Write-Host "Configuration: $Configuration"
Write-Host "Platform     : $Platform"
Write-Host "Target       : $target"
if (-not $NoLog) { Write-Host "Log file     : $logFile" }
Write-Host ('-' * 60)

$sw = [Diagnostics.Stopwatch]::StartNew()
& $msbuild @msbuildArgs
$exit = $LASTEXITCODE
$sw.Stop()

Write-Host ('-' * 60)
Write-Host ("Elapsed      : {0:N2}s" -f $sw.Elapsed.TotalSeconds)

if ($exit -eq 0) {
    $dll = Join-Path $projectRoot ("build\$Configuration\bin\dwmapi.dll")
    if (Test-Path $dll) {
        $size = (Get-Item $dll).Length / 1KB
        Write-Host ("Output       : {0} ({1:N1} KB)" -f $dll, $size) -ForegroundColor Green
    }
    Write-Host 'Build succeeded.' -ForegroundColor Green
} else {
    Write-Host "Build failed (exit $exit)." -ForegroundColor Red
    if (-not $NoLog) { Write-Host "See log: $logFile" -ForegroundColor Yellow }
}

exit $exit
