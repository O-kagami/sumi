# Sumi-specific code. See LICENSE-SUMI.md.
# Run in native Windows PowerShell, which hosts the Appx and WinRT APIs.
#Requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Name,
    [string]$Publisher,
    [string]$Version
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$records = @(Get-AppxPackage -Name $Name | Where-Object {
    $_.Name -ceq $Name -and (-not $Publisher -or $_.Publisher -ceq $Publisher) -and
    (-not $Version -or $_.Version.ToString() -ceq $Version)
})
if ($records.Count -ne 1) { throw 'Expected one exact package registered for the current user.' }
$record = $records[0]
$manager = [Windows.Management.Deployment.PackageManager,Windows.Management.Deployment,ContentType=WindowsRuntime]::new()
$package = $manager.FindPackageForUser('', $record.PackageFullName)
if ($null -eq $package -or $package.IsDevelopmentMode -or $package.SignatureKind.ToString() -notin 'Store', '3') {
    throw 'Store signature required. Developer-signed and loose registrations are not Store evidence.'
}
$installed = $package.InstalledLocation.Path
$protected = Join-Path (Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'WindowsApps') $record.PackageFullName
if ($installed -ine $protected) { throw 'Only the normal protected WindowsApps volume is supported by this rehearsal.' }

Add-Type -AssemblyName System.Runtime.WindowsRuntime
$methods = @([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.IsGenericMethod -and $_.GetParameters().Count -eq 1 -and
    $_.GetParameters()[0].ParameterType.Name -ceq 'IAsyncOperation`1'
})
if ($methods.Count -ne 1) { throw 'The WinRT package integrity operation is unavailable.' }
$task = $methods[0].MakeGenericMethod([bool]).Invoke($null, @($package.VerifyContentIntegrityAsync()))
if (-not $task.Wait(90000) -or -not $task.Result) { throw 'Store package content integrity check failed.' }

$catalog = Join-Path $installed 'AppxMetadata\CodeIntegrity.cat'
if (-not (Test-Path -LiteralPath $catalog -PathType Leaf)) { throw 'The installed package has no CodeIntegrity.cat.' }
[pscustomobject]@{
    FullName = $record.PackageFullName
    Architecture = $record.Architecture.ToString().ToLowerInvariant()
    Version = $record.Version.ToString()
    InstalledLocation = $installed
    Catalog = $catalog
} | ConvertTo-Json -Compress
