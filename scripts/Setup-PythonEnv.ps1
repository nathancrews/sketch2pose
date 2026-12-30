# Copyright 2026 Nathan Crews
# Original Author: Nathan Crews
# SPDX-License-Identifier: Apache-2.0
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

param(
    [string]$ProjectRoot = "",
    [switch]$SkipEditableInstall
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($ProjectRoot)) {
    $ProjectRoot = Split-Path -Parent $PSScriptRoot
}

$HostRoot = Join-Path $env:LOCALAPPDATA "Sketch2Pose"
if (-not (Test-Path $HostRoot)) {
    New-Item -ItemType Directory -Path $HostRoot -Force | Out-Null
}

function Resolve-BasePython3 {
    foreach ($cmdName in @("python", "python3")) {
        $cmd = Get-Command $cmdName -ErrorAction SilentlyContinue
        if ($cmd -and $cmd.Source -notlike "*WindowsApps*") {
            try {
                $ver = & $cmd.Source -c "import sys; print(f'{sys.version_info.major}.{sys.version_info.minor}')" 2>$null
                if ($ver -match "^3\.(1[0-9]|[89])") {
                    return $cmd.Source
                }
            } catch {
            }
        }
    }

    $localPyRoot = Join-Path $env:LOCALAPPDATA "Programs\Python"
    if (Test-Path $localPyRoot) {
        $localPy = Get-ChildItem -Path $localPyRoot -Filter "python.exe" -Recurse -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending | Select-Object -First 1
        if ($localPy) {
            return $localPy.FullName
        }
    }
    return $null
}

$pyExe = Resolve-BasePython3
if (-not $pyExe) {
    Write-Output "Python 3.10+ not found. Installing Python 3.12..."
    $winget = Get-Command winget -ErrorAction SilentlyContinue
    if ($winget) {
        & $winget.Source install --id Python.Python.3.12 -e --silent --accept-source-agreements --accept-package-agreements | Out-Null
        $pyExe = Resolve-BasePython3
    }
    if (-not $pyExe) {
        $installerPath = Join-Path $env:TEMP "python-3.12.8-amd64.exe"
        Invoke-WebRequest -Uri "https://www.python.org/ftp/python/3.12.8/python-3.12.8-amd64.exe" -OutFile $installerPath
        Start-Process -FilePath $installerPath -ArgumentList "/quiet InstallAllUsers=0 PrependPath=1 Include_test=0" -Wait
        Remove-Item $installerPath -Force -ErrorAction SilentlyContinue
        $pyExe = Resolve-BasePython3
    }
}

if (-not $pyExe) {
    throw "Could not locate or install Python 3.10+."
}

$venvDir = Join-Path $HostRoot "python_env"
$venvPy = Join-Path $venvDir "Scripts\python.exe"

if (-not (Test-Path $venvPy)) {
    Write-Output "Creating standalone DAZ AI Host Python virtual environment at $venvDir ..."
    & $pyExe -m venv $venvDir
}

$targetPy = if (Test-Path $venvPy) { $venvPy } else { $pyExe }
Write-Output "Using standalone DAZ AI Host Python environment: $targetPy"

& $targetPy -m pip install --quiet --upgrade pip 2>$null

$reqFile = Join-Path $ProjectRoot "requirements.txt"
if (Test-Path $reqFile) {
    Write-Output "Installing Python packages (mcp, Pillow, numpy, trimesh)..."
    & $targetPy -m pip install --quiet --upgrade -r $reqFile
}

$pyprojectFile = Join-Path $ProjectRoot "pyproject.toml"
if ((-not $SkipEditableInstall) -and (Test-Path $pyprojectFile)) {
    Write-Output "Installing sketch2pose MCP package into standalone Python environment..."
    & $targetPy -m pip install --quiet --no-deps -e $ProjectRoot
}

Write-Output "Standalone DAZ AI Host Python environment ready: $targetPy"
