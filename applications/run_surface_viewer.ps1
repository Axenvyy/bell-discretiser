<#
.SYNOPSIS
    Builds and launches the 2D OpenGL surface viewer.
.DESCRIPTION
    Delegates configure/build to run_bell_discretiser.ps1, then starts bell-surface-viewer.exe
    with any extra arguments, e.g.
      .\run_surface_viewer.ps1 -ViewerArgs '--rule-x','4','--rule-y','2','--rho','0.6'
.PARAMETER Config
    Build type (Debug or Release). Default: Release.
.PARAMETER Clean
    Deletes the build folder first.
.PARAMETER ViewerArgs
    Arguments passed to the viewer (see grid2d\README.md).
#>
param(
    [ValidateSet('Debug', 'Release')][string]$Config = 'Release',
    [switch]$Clean,
    [string[]]$ViewerArgs = @()
)

$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$launcher = Join-Path $PSScriptRoot 'run_bell_discretiser.ps1'

& $launcher -Config $Config -Viewer -NoRun -Clean:$Clean
if ($LASTEXITCODE -ne 0 -and $null -ne $LASTEXITCODE) { throw 'Build failed.' }

$gxx = Get-Command g++.exe -ErrorAction SilentlyContinue
$runtimeDir = if ($gxx) { Split-Path -Parent $gxx.Source } else { 'C:\msys64\mingw64\bin' }
$env:PATH = "$runtimeDir;$env:PATH"

$exe = Join-Path $projectRoot 'build\bell-surface-viewer.exe'
if (-not (Test-Path $exe)) { throw "Missing $exe after build." }
Write-Host "Starting $exe"
if ($ViewerArgs.Count -gt 0) {
    Start-Process -FilePath $exe -ArgumentList $ViewerArgs -WorkingDirectory $projectRoot
} else {
    Start-Process -FilePath $exe -WorkingDirectory $projectRoot
}
