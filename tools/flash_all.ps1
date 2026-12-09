#Requires -Version 5.1
<#
.SYNOPSIS
    Flash the host firmware (and the co-processor image when present), then
    open the serial monitor.

.DESCRIPTION
    PowerShell port of tools/flash_all.sh.
      1. idf.py flash            bootloader + partition table + application
      2. esptool write_flash     c6_fw.bin -> offset 0x20000 (c6_fw partition)
      3. idf.py monitor          console at 115200 by default

    COMx ports are auto-detected when -Port is omitted; if nothing is found the
    script stops and lists what it saw.

.PARAMETER Port
    Serial port of the board, e.g. COM5.

.PARAMETER FlashBaud
    Upload baud rate. Default 460800; this board's CH343 bridge also accepts
    2000000 (measured ~1.26 Mbit/s).

.PARAMETER MonitorBaud
    Console baud rate. Default 115200, which matches the firmware default.

.PARAMETER IdfPath
    ESP-IDF checkout that contains export.ps1. Defaults to $env:IDF_PATH.

.PARAMETER NoMonitor
    Skip the monitor step.

.EXAMPLE
    .\tools\flash_all.ps1 -Port COM5

.EXAMPLE
    .\tools\flash_all.ps1 -Port COM5 -FlashBaud 2000000 -MonitorBaud 115200

.EXAMPLE
    .\tools\flash_all.ps1 -Port COM5 -NoMonitor
#>
[CmdletBinding()]
param(
    [string]$Port,
    [int]$FlashBaud = 460800,
    [int]$MonitorBaud = 115200,
    [string]$IdfPath = $env:IDF_PATH,
    [switch]$NoMonitor
)

$ErrorActionPreference = 'Stop'

$CpOffset = '0x20000'
$CpBaud = 460800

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

function Get-SerialPorts {
    try {
        return @([System.IO.Ports.SerialPort]::GetPortNames())
    } catch {
        $ports = Get-CimInstance -ClassName Win32_SerialPort -ErrorAction SilentlyContinue |
            Select-Object -ExpandProperty DeviceID
        return @($ports)
    }
}

if (-not $IdfPath) {
    throw 'ESP-IDF path unknown: set IDF_PATH or pass -IdfPath <idf checkout>.'
}

$ProjectDir = Split-Path -Parent $PSScriptRoot
$CpImage = Join-Path $ProjectDir 'c6_fw.bin'

if (-not $Port) {
    $available = Get-SerialPorts
    if ($available.Count -eq 0) {
        throw 'no serial port found; connect the board or pass -Port COMx explicitly.'
    }
    $Port = $available[0]
    Write-Host "== no -Port given, using $Port (available: $($available -join ', '))"
}

$idf = Import-IdfEnvironment -Path $IdfPath

Push-Location $ProjectDir
try {
    Write-Host '== host firmware (bootloader, partition table, app)'
    Invoke-Idf -IdfCommand $idf -ArgumentList @('-p', $Port, '-b', "$FlashBaud", 'flash')

    if (Test-Path -LiteralPath $CpImage) {
        Write-Host "== co-processor image into c6_fw @ $CpOffset"
        $esptoolArgs = @('--chip', 'esp32p4', '-p', $Port, '-b', "$CpBaud", 'write_flash',
                         $CpOffset, $CpImage)
        if (Get-Command esptool -ErrorAction SilentlyContinue) {
            Invoke-CommandChecked -FilePath 'esptool' -ArgumentList $esptoolArgs
        } elseif (Get-Command python -ErrorAction SilentlyContinue) {
            Invoke-CommandChecked -FilePath 'python' -ArgumentList (@('-m', 'esptool') + $esptoolArgs)
        } else {
            throw 'neither esptool nor python is available after importing the ESP-IDF environment.'
        }
    } else {
        Write-Host "== $CpImage missing, run tools\build_cp_firmware.ps1 first"
    }

    if (-not $NoMonitor) {
        Write-Host "== monitor at $MonitorBaud baud (Ctrl+] to exit)"
        Invoke-Idf -IdfCommand $idf -ArgumentList @('-p', $Port, 'monitor', '-b', "$MonitorBaud")
    }
} finally {
    Pop-Location
}
