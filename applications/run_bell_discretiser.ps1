<#
.SYNOPSIS
    Configures, builds and launches the Bell Discretiser with CMake.
.DESCRIPTION
    Works from any current directory. Finds CMake, Ninja and the MinGW compiler,
    configures into <project>\build, builds, optionally runs the tests, and starts the app.
.PARAMETER Config
    Build type (Debug or Release). Default: Debug.
.PARAMETER Clean
    Deletes the build folder first.
.PARAMETER Test
    Runs CTest after building.
.PARAMETER NoRun
    Builds (and tests) without launching the app.
.PARAMETER Viewer
    Launches the 2D OpenGL surface viewer instead of the 1D app.
#>
param(
    [ValidateSet('Debug', 'Release')][string]$Config = 'Debug',
    [switch]$Clean,
    [switch]$Test,
    [switch]$NoRun,
    [switch]$Viewer
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $projectRoot 'build'

function Find-Tool([string]$name, [string[]]$extraDirs) {
    $found = Get-Command $name -ErrorAction SilentlyContinue
    if ($found) { return $found.Source }
    foreach ($dir in $extraDirs) {
        $candidate = Join-Path $dir "$name.exe"
        if (Test-Path $candidate) { return $candidate }
    }
    throw "Could not find $name. Install it or add it to PATH (see README.md)."
}

$pythonScripts = @(Get-ChildItem "$env:APPDATA\Python\Python*\Scripts" -Directory -ErrorAction SilentlyContinue |
        ForEach-Object FullName) + @(Get-ChildItem "$env:LOCALAPPDATA\Programs\Python\Python*\Scripts" -Directory -ErrorAction SilentlyContinue |
        ForEach-Object FullName)
$mingwDirs = @('C:\msys64\mingw64\bin', 'C:\mingw64\bin', 'C:\msys64\ucrt64\bin')

$cmake = Find-Tool 'cmake' $pythonScripts
$ctest = Find-Tool 'ctest' $pythonScripts
$ninja = Find-Tool 'ninja' $pythonScripts
$compiler = Find-Tool 'g++' $mingwDirs
$compilerDir = Split-Path -Parent $compiler

$originalPath = $env:PATH
$originalLocation = Get-Location
try {
    # The compiler directory also supplies the MinGW runtime DLLs the app needs.
    $env:PATH = "$compilerDir;$(Split-Path -Parent $ninja);$originalPath"
    Set-Location $projectRoot

    if ($Clean -and (Test-Path $buildDir)) {
        Write-Host "Removing $buildDir"
        Remove-Item $buildDir -Recurse -Force
    }

    Write-Host "Configuring ($Config)..."
    & $cmake -S $projectRoot -B $buildDir -G Ninja "-DCMAKE_BUILD_TYPE=$Config" `
        "-DCMAKE_MAKE_PROGRAM=$ninja" "-DCMAKE_CXX_COMPILER=$compiler"
    if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }

    Write-Host 'Building...'
    & $cmake --build $buildDir
    if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }

    if ($Test) {
        Write-Host 'Running tests...'
        & $ctest --test-dir $buildDir --output-on-failure
        if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
    }

    if (-not $NoRun) {
        $app = Join-Path $buildDir ($(if ($Viewer) { 'bell-surface-viewer.exe' } else { 'bell-discretiser.exe' }))
        if (-not (Test-Path $app)) { throw "Missing $app after build." }
        Write-Host "Starting $app"
        Start-Process -FilePath $app -WorkingDirectory $projectRoot
    }
}
finally {
    $env:PATH = $originalPath
    Set-Location $originalLocation
}
