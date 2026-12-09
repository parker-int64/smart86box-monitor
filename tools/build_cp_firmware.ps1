#Requires -Version 5.1
<#
.SYNOPSIS
    Build the ESP-Hosted coprocessor (ESP32-C6) OTA image into c6_fw.bin.

.DESCRIPTION
    PowerShell port of tools/build_cp_firmware.sh.
    Copies the coprocessor example shipped inside esp_hosted, builds it for
    esp32c6 with the local ESP-IDF installation, and checks that the result
    still fits the 2 MB c6_fw partition of the host firmware.

.PARAMETER IdfPath
    ESP-IDF checkout that contains export.ps1. Defaults to $env:IDF_PATH.

.PARAMETER Work
    Scratch build directory. Defaults to <project>\build_cp.

.PARAMETER Out
    Output image path. Defaults to <project>\c6_fw.bin.

.EXAMPLE
    .\tools\build_cp_firmware.ps1 -IdfPath C:\esp\v6.1.1\esp-idf

.EXAMPLE
    .\tools\build_cp_firmware.ps1 -Work D:\tmp\cp_build -Out D:\tmp\c6_fw.bin
#>
[CmdletBinding()]
param(
    [string]$IdfPath = $env:IDF_PATH,
    [string]$Work,
    [string]$Out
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
if (-not $Work) { $Work = Join-Path $ProjectDir 'build_cp' }
if (-not $Out) { $Out = Join-Path $ProjectDir 'c6_fw.bin' }
if (-not $IdfPath) {
    throw 'ESP-IDF path unknown: set IDF_PATH or pass -IdfPath <idf checkout>.'
}

$CpSrc = Join-Path $ProjectDir 'managed_components/espressif__esp_hosted/examples/ota/coprocessor_ota/cp'
if (-not (Test-Path -LiteralPath $CpSrc)) {
    throw "esp_hosted coprocessor example not found at '$CpSrc'. Run 'idf.py reconfigure' first."
}

if (Test-Path -LiteralPath $Work) {
    Remove-Item -LiteralPath $Work -Recurse -Force
}
New-Item -ItemType Directory -Path $Work -Force | Out-Null
Copy-Item -Path (Join-Path $CpSrc '*') -Destination $Work -Recurse -Force

$idf = Import-IdfEnvironment -Path $IdfPath

Push-Location $Work
try {
    Invoke-Idf -IdfCommand $idf -ArgumentList @('set-target', 'esp32c6')
    Invoke-Idf -IdfCommand $idf -ArgumentList @('build')
} finally {
    Pop-Location
}

$Built = Join-Path $Work 'build/eh_cp_ota_coprocessor_ota.bin'
if (-not (Test-Path -LiteralPath $Built)) {
    throw "expected build artifact '$Built' is missing."
}
Copy-Item -LiteralPath $Built -Destination $Out -Force

$Size = (Get-Item -LiteralPath $Out).Length
if ($Size -gt 2097152) {
    throw "image is $Size bytes, larger than the 2 MB c6_fw partition."
}

Write-Host "co-processor image: $Out ($Size bytes, built with $IdfPath)"
Write-Host 'flash it into the host c6_fw partition with:'
Write-Host "  esptool --chip esp32p4 -p COMx write_flash 0x20000 `"$Out`""
