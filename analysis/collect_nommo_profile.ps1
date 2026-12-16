<#
.SYNOPSIS
Collects local THX configuration from an already provisioned Windows Nommo V2 X.
.DESCRIPTION
Run after normal Synapse provisioning while the Nommo is attached by USB.
The output directory contains private vendor material and stays local.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $Destination,

    [switch] $ExportMatchingDriver
)

$ErrorActionPreference = 'Stop'
$usbPattern = '^USB\\VID_1532&PID_055E(?:[&\\]|$)'
$componentPattern = '^SWC\\VEN_THX&PID_THXSCU_1532055E(?:[&\\]|$)'
$profileDirectory = Join-Path $env:ProgramData 'THX\usb\1532\055e'
$route = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render'

if (Test-Path -LiteralPath $Destination) {
    throw "The destination already exists: $Destination"
}
if ($ExportMatchingDriver) {
    $principal = [Security.Principal.WindowsPrincipal] [Security.Principal.WindowsIdentity]::GetCurrent()
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run the optional PnPUtil export from an elevated PowerShell window.'
    }
}

$present = @(Get-PnpDevice -PresentOnly)
if (-not ($present | Where-Object { $_.InstanceId -match $usbPattern })) {
    throw 'Attach the Nommo V2 X by USB and confirm Windows sees VID_1532 and PID_055E.'
}

function Get-DeviceProperty {
    param([string] $InstanceId, [string] $Property)
    $value = Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName $Property -ErrorAction SilentlyContinue
    if ($null -ne $value) { $value.Data }
}

$components = @(
    foreach ($device in $present | Where-Object { $_.InstanceId -match $componentPattern }) {
        [ordered]@{
            Name = $device.FriendlyName
            Inf = Get-DeviceProperty $device.InstanceId 'DEVPKEY_Device_DriverInfPath'
            Version = Get-DeviceProperty $device.InstanceId 'DEVPKEY_Device_DriverVersion'
            Provider = Get-DeviceProperty $device.InstanceId 'DEVPKEY_Device_DriverProvider'
        }
    }
)
$renderEndpoints = @(
    foreach ($device in $present | Where-Object { $_.Class -eq 'AudioEndpoint' -and $_.FriendlyName -match 'Nommo V2 X' }) {
        if ($device.InstanceId -notmatch '^SWD\\MMDEVAPI\\\{0\.0\.0\.00000000\}\.(\{[a-f0-9-]{36}\})$') {
            continue
        }
        $key = Join-Path (Join-Path $route $Matches[1]) 'FxProperties'
        $effects = [ordered]@{}
        $found = $false
        if (Test-Path -LiteralPath $key) {
            try {
                $entry = Get-Item -LiteralPath $key
                foreach ($name in $entry.GetValueNames() | Sort-Object) {
                    $effects[$name] = $entry.GetValue($name)
                }
                $found = $true
            } catch {
                Write-Warning 'The Nommo endpoint effect properties could not be read.'
            }
        }
        [ordered]@{ Name = $device.FriendlyName; HasEffectProperties = $found; EffectProperties = $effects }
    }
)

$destinationPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
$parent = Split-Path -Parent $destinationPath
if (-not (Test-Path -LiteralPath $parent -PathType Container)) {
    throw "Create the destination's parent directory first: $parent"
}
$staging = Join-Path $parent ('.nommo-capture-' + [Guid]::NewGuid().ToString('N'))
New-Item -Path $staging -ItemType Directory | Out-Null
try {
    $profileAssets = @()
    if (Test-Path -LiteralPath $profileDirectory -PathType Container) {
        $profileCopy = Join-Path $staging 'profile'
        Copy-Item -LiteralPath $profileDirectory -Destination $profileCopy -Recurse
        $profileAssets = @(
            foreach ($item in Get-ChildItem -LiteralPath $profileCopy -File -Recurse | Sort-Object FullName) {
                [ordered]@{
                    Path = $item.FullName.Substring($profileCopy.Length + 1).Replace('\', '/')
                    Bytes = $item.Length
                    Sha256 = (Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
                }
            }
        )
    }

    if ($ExportMatchingDriver) {
        $infs = @($components | ForEach-Object { $_.Inf } | Where-Object { $_ -match '^oem[0-9]+\.inf$' } |
            Sort-Object -Unique)
        foreach ($inf in $infs) {
            $driverDirectory = Join-Path $staging $inf
            New-Item -Path $driverDirectory -ItemType Directory | Out-Null
            & (Join-Path $env:windir 'System32\pnputil.exe') /export-driver $inf $driverDirectory
            if ($LASTEXITCODE -ne 0) { throw "PnPUtil could not export $inf (exit code $LASTEXITCODE)." }
        }
        if ($infs.Count -eq 0) { Write-Warning 'Windows exposed no matching Nommo THX OEM driver package.' }
    }

    [ordered]@{
        UsbId = '1532:055E'
        ProfileSource = 'ProgramData\THX\usb\1532\055e'
        ProfileFiles = $profileAssets
        MatchingThxComponents = $components
        RenderEndpoints = $renderEndpoints
    } | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $staging 'capture.json') -Encoding UTF8
    [System.IO.Directory]::Move($staging, $destinationPath)
} finally {
    if (Test-Path -LiteralPath $staging) { Remove-Item -LiteralPath $staging -Recurse -Force }
}

if ($profileAssets.Count -eq 0) {
    Write-Warning 'No profile files were found in the expected THX location. The report records the available Windows evidence.'
}
Write-Output "Local capture written to $destinationPath"
