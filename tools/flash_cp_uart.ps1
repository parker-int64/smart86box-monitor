#Requires -Version 5.1
<#
.SYNOPSIS
    Flash the ESP32-C6 co-processor over its own UART (header P1).

.DESCRIPTION
    PowerShell port of tools/flash_cp_uart.sh. Use it when the ESP-Hosted OTA RPC
    is not available on the coprocessor firmware that is currently installed.

    Board header P1: 1 = C6_U0TXD, 2 = C6_U0RXD, 3 = C6_IO9, 4 = GND.

    Procedure:
      1. USB-TTL adapter (3.3 V): adapter RX <- P1.1, adapter TX -> P1.2, GND -> P1.4
      2. Short P1.3 (C6_IO9) to GND and keep it shorted
      3. Power-cycle the board (the ESP-Hosted host reset pulse also resets the C6)
      4. Run this script, release P1.3 afterwards

.PARAMETER Port
    Serial port of the USB-TTL adapter, e.g. COM7.

.PARAMETER Baud
    Upload baud rate. Default 460800.

.PARAMETER BuildDir
    Coprocessor build directory produced by tools\build_cp_firmware.ps1.
    Defaults to <project>\build_cp.

.PARAMETER IdfPath
    ESP-IDF checkout that contains export.ps1. Defaults to $env:IDF_PATH.

.EXAMPLE
    .\tools\flash_cp_uart.ps1 -Port COM7
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Port,
    [int]$Baud = 460800,
    [string]$BuildDir,
    [string]$IdfPath = $env:IDF_PATH
)

$ErrorActionPreference = 'Stop'

function Invoke-CommandChecked {
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [string[]]$ArgumentList = @()
    )
    & $FilePath @ArgumentList
    if ($LASTEXITCODE -ne 0) {
        throw "'$FilePath $($ArgumentList -join ' ')' failed with exit code $LASTEXITCODE"
    }
}

# Returns the command prefix that runs idf.py: @('idf.py') normally, or
# @('python', '<idf>\tools\idf.py') when the .PY extension is not in PATHEXT.
function Import-IdfEnvironment {
    param([Parameter(Mandatory = $true)][string]$Path)
    $export = Join-Path $Path 'export.ps1'
    if (-not (Test-Path -LiteralPath $export)) {
        throw "ESP-IDF 'export.ps1' not found under '$Path'. Pass -IdfPath <idf checkout>."
    }
    $saved = Get-Location
    # $null = keeps any pipeline output of export.ps1 out of this function's return value;
    # the environment variables it sets are process wide, so they still apply.
    $null = . $export
    Set-Location $saved

    if (Get-Command idf.py -ErrorAction SilentlyContinue) {
        return @('idf.py')
    }
    $idfPy = Join-Path $Path 'tools/idf.py'
    if ((Test-Path -LiteralPath $idfPy) -and (Get-Command python -ErrorAction SilentlyContinue)) {
        return @('python', $idfPy)
    }
    throw "idf.py is not usable after importing '$export' (check PATHEXT includes .PY)."
}

function Invoke-Idf {
    param(
        [Parameter(Mandatory = $true)][string[]]$IdfCommand,
        [string[]]$ArgumentList = @()
    )
    $exe = $IdfCommand[0]
    $prefix = @()
    if ($IdfCommand.Count -gt 1) {
        $prefix = $IdfCommand[1..($IdfCommand.Count - 1)]
    }
    Invoke-CommandChecked -FilePath $exe -ArgumentList ($prefix + $ArgumentList)
}

$ProjectDir = Split-Path -Parent $PSScriptRoot
if (-not $BuildDir) { $BuildDir = Join-Path $ProjectDir 'build_cp' }
if (-not $IdfPath) {
    throw 'ESP-IDF path unknown: set IDF_PATH or pass -IdfPath <idf checkout>.'
}
if (-not (Test-Path -LiteralPath $BuildDir)) {
    throw "'$BuildDir' is missing, run tools\build_cp_firmware.ps1 first."
}

$idf = Import-IdfEnvironment -Path $IdfPath

Push-Location $BuildDir
try {
    Invoke-Idf -IdfCommand $idf -ArgumentList @('-p', $Port, '-b', "$Baud", 'flash')
} finally {
    Pop-Location
}
