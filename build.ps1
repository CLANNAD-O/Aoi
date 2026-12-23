[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')]
    [string] $Configuration = 'Release',

    [ValidateSet('x64')]
    [string] $Platform = 'x64',

    [ValidateSet('dwmapi', 'version', 'winhttp')]
    [string] $ProxyDll = 'dwmapi',

    [switch] $Rebuild,
    [switch] $Clean,
    [switch] $Reconfigure,
    [switch] $NoLog
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$cmakeLists  = Join-Path $projectRoot 'CMakeLists.txt'
$buildDir    = Join-Path $projectRoot 'build\cmake'

if (-not (Test-Path $cmakeLists)) {
    Write-Error "CMakeLists.txt not found: $cmakeLists"
    exit 1
}

function Find-Tool {
    param([string] $Name, [string[]] $ExtraPaths)
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($p in $ExtraPaths) {
        if (Test-Path $p) { return $p }
    }
    return $null
}

function Find-VCVars64 {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $raw = & $vswhere -all -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        foreach ($inst in @($raw)) {
            if (-not $inst) { continue }
            $vc = Join-Path $inst 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $vc) { return $vc }
        }
    }

    $searchRoots = @(
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio'),
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio')
    )
    foreach ($root in $searchRoots) {
        if (-not (Test-Path $root)) { continue }
        $found = Get-ChildItem $root -Depth 6 -Filter 'vcvars64.bat' -File -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending |
            Select-Object -First 1
        if ($found) { return $found.FullName }
    }

    return $null
}

function Import-VCEnv {
    param([string] $VCVarsPath)
    $envLines = & cmd.exe /d /c "`"$VCVarsPath`" >nul && set"
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to initialize MSVC environment from: $VCVarsPath"
    }
    foreach ($line in $envLines) {
        $eq = $line.IndexOf('=')
        if ($eq -gt 0) {
            $name = $line.Substring(0, $eq)
            $val  = $line.Substring($eq + 1)
            Set-Item -Path "Env:$name" -Value $val
        }
    }
}

$cmake = Find-Tool -Name 'cmake' -ExtraPaths @(
    (Join-Path $env:ProgramFiles 'CMake\bin\cmake.exe'),
    (Join-Path ${env:ProgramFiles(x86)} 'CMake\bin\cmake.exe')
)
if (-not $cmake) {
    $vsRoots = @(
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio'),
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio')
    )
    foreach ($root in $vsRoots) {
        if (-not (Test-Path $root)) { continue }
        $found = Get-ChildItem $root -Recurse -Filter 'cmake.exe' -File -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($found) { $cmake = $found.FullName; break }
    }
}
if (-not $cmake) {
    Write-Error 'CMake (3.24 or newer) was not found. Install CMake or Visual Studio C++ CMake tools.'
    exit 1
}

$vcvars = Find-VCVars64
if ($vcvars) {
    $env:VSLANG = '1033'
    Import-VCEnv -VCVarsPath $vcvars
}

$ninja = Find-Tool -Name 'ninja' -ExtraPaths @()
$useNinja = ($null -ne $ninja) -and ($null -ne $vcvars)

$logDir = Join-Path $projectRoot 'build\logs'
if (-not $NoLog) {
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
    $stamp   = Get-Date -Format 'yyyyMMdd-HHmmss'
    $logFile = Join-Path $logDir "$stamp-$Configuration-$Platform.log"
}

Write-Host "CMake        : $cmake"
Write-Host "Generator    : $(if ($useNinja) { 'Ninja Multi-Config' } else { 'Visual Studio (x64)' })"
Write-Host "Source       : $projectRoot"
Write-Host "Build dir    : $buildDir"
Write-Host "Configuration: $Configuration"
Write-Host "Platform     : $Platform"
Write-Host "Proxy DLL    : $ProxyDll.dll"
if (-not $NoLog) { Write-Host "Log file     : $logFile" }
Write-Host ('-' * 60)

$sw = [Diagnostics.Stopwatch]::StartNew()
$script:stepExit = 0

function Invoke-CMakeStep {
    param([string[]] $Arguments)
    $prevPref = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    if ($NoLog) {
        & $cmake @Arguments | Out-Host
    } else {
        & $cmake @Arguments 2>&1 | Tee-Object -FilePath $logFile -Append | Out-Host
    }
    $script:stepExit = $LASTEXITCODE
    $ErrorActionPreference = $prevPref
}

$cacheFile = Join-Path $buildDir 'CMakeCache.txt'
$cachedProxy = $null
if (Test-Path $cacheFile) {
    $proxyLine = Select-String -Path $cacheFile -Pattern '^AOI_PROXY_DLL:STRING=(.+)$' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($proxyLine) { $cachedProxy = $proxyLine.Matches[0].Groups[1].Value.Trim().ToLowerInvariant() }
}

if ($Reconfigure -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $cacheFile -ErrorAction SilentlyContinue
}

$proxyChanged = ($cachedProxy -ne $ProxyDll.ToLowerInvariant())
if ($Reconfigure -or -not (Test-Path $cacheFile) -or $proxyChanged) {
    if ($useNinja) {
        Invoke-CMakeStep -Arguments @(
            '-S', $projectRoot,
            '-B', $buildDir,
            '-G', 'Ninja Multi-Config',
            '-DCMAKE_C_COMPILER=cl',
            '-DCMAKE_CXX_COMPILER=cl',
            "-DAOI_PROXY_DLL=$ProxyDll"
        )
    } else {
        Invoke-CMakeStep -Arguments @('-S', $projectRoot, '-B', $buildDir, '-A', $Platform, "-DAOI_PROXY_DLL=$ProxyDll")
    }
}

if ($script:stepExit -eq 0) {
    if ($Clean) {
        Invoke-CMakeStep -Arguments @('--build', $buildDir, '--config', $Configuration, '--target', 'clean')
    } else {
        $buildArgs = @('--build', $buildDir, '--config', $Configuration, '--target', 'Aoi', '--parallel')
        if ($Rebuild) {
            $buildArgs += '--clean-first'
        }
        Invoke-CMakeStep -Arguments $buildArgs
    }
}

$sw.Stop()

Write-Host ('-' * 60)
Write-Host ("Elapsed      : {0:N2}s" -f $sw.Elapsed.TotalSeconds)

if ($script:stepExit -eq 0) {
    $dll = Join-Path $projectRoot ("build\$Configuration\bin\$ProxyDll.dll")
    if (-not $Clean -and (Test-Path $dll)) {
        $size = (Get-Item $dll).Length / 1KB
        Write-Host ("Output       : {0} ({1:N1} KB)" -f $dll, $size) -ForegroundColor Green
    }
    Write-Host 'Build succeeded.' -ForegroundColor Green
} else {
    Write-Host "Build failed (exit $($script:stepExit))." -ForegroundColor Red
    if (-not $NoLog) { Write-Host "See log: $logFile" -ForegroundColor Yellow }
}

exit $script:stepExit
