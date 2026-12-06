# Sumi-specific code. See LICENSE-SUMI.md.
# Offline external-placement rehearsal for clean test PCs, not a Store action.
#Requires -Version 7.0
[CmdletBinding(SupportsShouldProcess, ConfirmImpact = 'High')]
param(
    [Parameter(Mandatory)][ValidateSet('InstallOrUpdate', 'Remove')][string]$Action,
    [Parameter(Mandatory)][string]$Version,
    [string]$Msix,
    [string]$ExpectedSha256,
    [string]$MakeAppx,
    [switch]$ElevationLab,
    [switch]$FromInstalledStore
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
if ($Version -cnotmatch '^[1-9][0-9]{0,4}(\.(0|[1-9][0-9]{0,4})){2,3}$' -or
    @($Version.Split('.') | Where-Object { [int]$_ -gt 65535 }).Count) {
    throw 'Use the complete version of the package under test (add .0 implicitly for a three-part version).'
}
if ($FromInstalledStore -and ($ElevationLab -or $Msix -or $ExpectedSha256 -or $MakeAppx -or $Action -ne 'InstallOrUpdate')) {
    throw 'Store deployment uses the exact installed Sumi Store package, not an archive or the elevation lab.'
}
$version4 = if ($Version.Split('.').Count -eq 3) { "$Version.0" } else { $Version }
$native = [Runtime.InteropServices.RuntimeInformation]::OSArchitecture
$arch = $native.ToString().ToLowerInvariant()
if ($arch -notin 'arm64', 'x64' -or $native -ne [Runtime.InteropServices.RuntimeInformation]::ProcessArchitecture) {
    throw 'Use native PowerShell on ARM64 or x64 Windows.'
}
$directoryName = if ($ElevationLab) { 'Sumi MSIX Elevation Lab' } else { 'Sumi MSIX' }
$root = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) $directoryName
$target = Join-Path $root $version4
if ($Action -eq 'InstallOrUpdate' -and -not $FromInstalledStore -and
    (-not $Msix -or -not $MakeAppx -or $ExpectedSha256 -notmatch '^[0-9a-f]{64}$')) {
    throw 'Supply the native .msix, the installed SDK MakeAppx path, and the expected SHA-256 from a trusted build.'
}
if (-not $PSCmdlet.ShouldProcess($target, "$Action external Sumi files and machine COM/TSF registration")) { return }

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not [Security.Principal.WindowsPrincipal]::new($identity).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run this rehearsal from a native PowerShell opened as administrator. No elevation is requested by the app.'
}
if (-not $ElevationLab -and (Test-Path -LiteralPath 'HKLM:\SOFTWARE\Sumi\Installer')) {
    throw 'A Sumi MSI already owns this machine. Use a clean Windows test machine.'
}
$store = $null
if ($FromInstalledStore) {
    $expected = [xml][IO.File]::ReadAllText((Join-Path $PSScriptRoot '..\src\win32\installer\Sumi.AppxManifest.xml'))
    $nativePowerShell = Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $json = & $nativePowerShell -NoProfile -NonInteractive -File (Join-Path $PSScriptRoot 'Get-SumiInstalledMsix.ps1') `
        -Name $expected.Package.Identity.Name -Publisher $expected.Package.Identity.Publisher -Version $version4
    if ($LASTEXITCODE -ne 0) { throw 'No verified Store-signed package was found.' }
    $store = $json | ConvertFrom-Json
    if ($store.Architecture -cne $arch) { throw 'The package under test must match the native architecture.' }
}
# Keep executable files writable only by administrators and SYSTEM, while
# allowing regular and AppContainer hosts to read/load them. Never change ACLs
# on Program Files, WindowsApps, or any existing unrecognized directory.
$sections = [Security.AccessControl.AccessControlSections]::Access
$security = [Security.AccessControl.DirectorySecurity]::new()
$security.SetSecurityDescriptorSddlForm(
    'O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FRFX;;;BU)(A;OICI;FRFX;;;AC)(A;OICI;FRFX;;;S-1-15-2-2)')
if (-not (Test-Path -LiteralPath $root)) {
    if ($Action -eq 'Remove') { return }
    [IO.FileSystemAclExtensions]::Create([IO.DirectoryInfo]::new($root), $security)
}
$rootItem = Get-Item -LiteralPath $root
$acl = Get-Acl -LiteralPath $root
# Windows may add auto-inheritance bookkeeping flags when creating a
# directory. Check protection and the full ACE list, not those flags.
$expectedAces = $security.GetSecurityDescriptorSddlForm($sections) -creplace '^D:[A-Z]*', ''
$actualAces = $acl.GetSecurityDescriptorSddlForm($sections) -creplace '^D:[A-Z]*', ''
if (-not $rootItem.PSIsContainer -or ($rootItem.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
    -not $acl.AreAccessRulesProtected -or $actualAces -cne $expectedAces -or
    $acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin 'S-1-5-32-544', 'S-1-5-18') {
    throw "Refusing to use a directory without Sumi's protected ACL: $root"
}

$lock = [IO.FileStream]::new((Join-Path $root '.setup-lock'), [IO.FileMode]::CreateNew, [IO.FileAccess]::ReadWrite,
    [IO.FileShare]::None, 4096, [IO.FileOptions]::DeleteOnClose)
$work = Join-Path $root ('.setup-' + [guid]::NewGuid().ToString('N'))
$registrarName = 'sumi_ime_registration.exe'
$receipt = '.sumi-msix-payload'
function Invoke-Registrar([string]$Exe, [string[]]$Arguments) {
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Registrar $($Arguments[0]) failed ($LASTEXITCODE)." }
}

function Copy-ProtectedStorePayload([string]$Source, [string]$Destination, [bool]$TopLevel) {
    if ([IO.File]::GetAttributes($Source) -band [IO.FileAttributes]::ReparsePoint) {
        throw 'An external payload directory must not be a reparse point.'
    }
    [IO.Directory]::CreateDirectory($Destination) | Out-Null
    foreach ($item in Get-ChildItem -LiteralPath $Source -Force) {
        if ($TopLevel -and $item.Name -in 'AppxMetadata', 'AppxBlockMap.xml', 'AppxSignature.p7x',
                                          'AppxManifest.xml', '[Content_Types].xml') { continue }
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Refusing to copy a reparse point: $($item.Name)"
        }
        $output = Join-Path $Destination $item.Name
        if ($item.PSIsContainer) { Copy-ProtectedStorePayload $item.FullName $output $false }
        else { [IO.File]::Copy($item.FullName, $output, $false) }
    }
}

function Assert-RegistrarIdentity([string]$Exe) {
    $tip = Invoke-Registrar $Exe @('--input-tip')
    $expected = if ($ElevationLab) {
        '0411:{06310D09-F921-4C0B-BD01-90E520EF91E0}{B99C54E5-16D1-4E6A-A4B3-D83B095CB60B}'
    } else {
        '0411:{7A4A9B95-FF6B-4E40-BBF8-777C5035F8D0}{96FF0DA2-5038-4BBE-9530-A65CE80D074E}'
    }
    if ($tip -ine $expected) { throw 'The package registrar does not match the requested Sumi variant.' }
}

function Assert-StoreFiles([string]$Source) {
    $required = @('SumiMsixCatalog.exe', 'SumiSettings.exe', 'sumi_settings_backend.dll',
                  'sumi_server.exe', 'sumi_renderer.exe', $registrarName,
                  'sumi_tip32.dll', 'sumi_tip64.dll')
    if ($arch -eq 'arm64') { $required += 'sumi_tip64arm.dll', 'sumi_tip64x.dll' }
    foreach ($name in $required) {
        $file = Get-Item -LiteralPath (Join-Path $Source $name)
        if ($file.PSIsContainer -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Expected a regular package executable: $name"
        }
    }
}
try {
    [IO.Directory]::CreateDirectory($work) | Out-Null
    if ($Action -eq 'Remove') {
        if (-not (Test-Path -LiteralPath $target)) { return }
        $release = Get-Item -LiteralPath $target
        $savedHelper = Get-Item -LiteralPath (Join-Path $target $registrarName)
        if (-not $release.PSIsContainer -or $savedHelper.PSIsContainer -or
            (($release.Attributes -bor $savedHelper.Attributes) -band [IO.FileAttributes]::ReparsePoint) -or
            -not (Test-Path -LiteralPath (Join-Path $target $receipt) -PathType Leaf)) {
            throw 'Not a Sumi MSIX rehearsal release.'
        }
        # Run from a separate protected directory so the executable being
        # removed is not itself mapped by the cleanup process.
        $helper = Join-Path $work $registrarName
        [IO.File]::Copy($savedHelper.FullName, $helper, $false)
        Assert-RegistrarIdentity $helper
        try { $current = Invoke-Registrar $helper @('--msix-current') }
        catch {
            # A partial previous removal may not have a reportable active
            # version. Unregister must still prove ownership before touching it.
            $current = $null
        }
        if (-not $current -or $current -eq $version4) {
            Invoke-Registrar $helper @('--msix-unregister', $target)
            if ((Invoke-Registrar $helper @('--msix-current')) -cne 'none') {
                throw 'Could not verify that Sumi registration was removed.'
            }
        }
        Invoke-Registrar $helper @('--msix-delete-files', $target)
        return
    }

    if (Test-Path -LiteralPath $target) { throw "A release already exists at $target; never overwrite it." }
    $payload = Join-Path $work 'payload'
    if ($store) {
        $source = $store.InstalledLocation
        Assert-StoreFiles $source
        $audit = Join-Path $source 'SumiMsixCatalog.exe'
        $catalog = Join-Path $work 'CodeIntegrity.cat'
        [IO.File]::Copy($store.Catalog, $catalog, $false)
        & $audit --tree $catalog $source
        if ($LASTEXITCODE -ne 0) { throw 'Installed package catalog or membership verification failed.' }
        Copy-ProtectedStorePayload $source $payload $true
        Assert-StoreFiles $payload
        # This runs before any registration or previous-version removal. It
        # never adds the MSIX catalog to a machine catalog database.
        & $audit --tree $catalog $payload --require-windows-trust
        if ($LASTEXITCODE -ne 0) { throw 'The copied executable files are not trusted outside the MSIX; no IME was registered.' }
        $receiptValue = $store.FullName
    } else {
        $package = Join-Path $work 'input.msix'
        [IO.File]::Copy((Resolve-Path -LiteralPath $Msix).Path, $package, $false)
        if ((Get-FileHash -LiteralPath $package).Hash -ine $ExpectedSha256) {
            throw 'The package does not match the trusted build hash.'
        }
        $make = (Resolve-Path -LiteralPath $MakeAppx).Path
        & $make unpack /p $package /d $payload /np /no
        if ($LASTEXITCODE -ne 0) { throw "MakeAppx unpack failed ($LASTEXITCODE)." }
        $packageId = ([xml][IO.File]::ReadAllText((Join-Path $payload 'AppxManifest.xml'))).Package.Identity
        if ($packageId.ProcessorArchitecture -cne $arch -or $packageId.Version -cne $version4 -or
            ($ElevationLab -and $packageId.Name -cne 'Sumi.MsixElevationLab')) {
            throw "Expected the selected $arch MSIX variant/version $version4."
        }
        $receiptValue = $ExpectedSha256.ToUpperInvariant()
    }
    $helper = Join-Path $work $registrarName
    [IO.File]::Copy((Join-Path $payload $registrarName), $helper, $false)
    Assert-RegistrarIdentity $helper
    $current = Invoke-Registrar $helper @('--msix-current')
    $previous = $null
    if ($current -cne 'none') {
        if ([version]$current -ge [version]$version4) { throw 'A same or newer Sumi release is already registered.' }
        $previous = Join-Path $root $current
    }
    [IO.File]::WriteAllText((Join-Path $payload $receipt), $receiptValue)
    [IO.Directory]::Move($payload, $target)
    try {
        if ($previous) { Invoke-Registrar $helper @('--msix-unregister', $previous) }
        Invoke-Registrar $helper @('--msix-register', $target)
        if ((Invoke-Registrar $helper @('--msix-current')) -cne $version4) {
            throw 'The installed COM paths and TSF icon path do not point to the new release.'
        }
    } catch {
        # If the old unregistration did not finish, leave both versions on
        # disk rather than guessing which registration entries may survive.
        try {
            $active = Invoke-Registrar $helper @('--msix-current')
            if ($active -eq $version4) {
                Invoke-Registrar $helper @('--msix-unregister', $target)
                $active = 'none'
            }
            if ($previous -and $active -eq 'none') { Invoke-Registrar $helper @('--msix-register', $previous) }
            Invoke-Registrar $helper @('--msix-delete-files', $target)
        } catch { Write-Warning "Could not complete rollback; both release directories were preserved. $_" }
        throw
    }
    if ($previous) {
        try { Invoke-Registrar $helper @('--msix-delete-files', $previous) }
        catch { Write-Warning "The update succeeded; retry Remove for $current after old Sumi processes release it." }
    }
    Write-Output 'Machine registration complete. Add Sumi in Japanese Language options as the target user; no keyboard was selected.'
} finally {
    try {
        if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
    } finally { $lock.Dispose() }
    # An empty owned root can be removed; never recursively delete this root.
    if (-not @(Get-ChildItem -LiteralPath $root -Force).Count) {
        [IO.Directory]::Delete($root, $false)
    }
}
