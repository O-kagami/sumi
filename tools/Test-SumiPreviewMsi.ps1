# Sumi-specific code. See LICENSE-SUMI.md.
# Read MSI tables and extract the embedded CAB without installing Sumi.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Msi,
    [Parameter(Mandatory)][string]$Bundle,
    [string]$UpgradeMsi
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Read-MsiRows($Database, [string]$Table, [string[]]$Columns) {
    $fields = ($Columns | ForEach-Object { '`' + $_ + '`' }) -join ', '
    $view = $Database.OpenView(('SELECT {0} FROM `{1}`' -f $fields, $Table))
    try {
        $null = $view.Execute()
        while ($null -ne ($record = $view.Fetch())) {
            try {
                $row = @{}
                for ($i = 0; $i -lt $Columns.Count; ++$i) {
                    $row[$Columns[$i]] = $record.StringData($i + 1)
                }
                [pscustomobject]$row
            } finally {
                [void][Runtime.InteropServices.Marshal]::ReleaseComObject($record)
            }
        }
    } finally {
        $null = $view.Close()
        [void][Runtime.InteropServices.Marshal]::ReleaseComObject($view)
    }
}

function Read-Msi([string]$Path) {
    $installer = New-Object -ComObject WindowsInstaller.Installer
    $db = $installer.OpenDatabase($Path, 0)
    try {
        $summary = $db.SummaryInformation(0)
        try {
            $template = [string]$summary.Property(7)
        } finally {
            [void][Runtime.InteropServices.Marshal]::ReleaseComObject($summary)
        }
        $properties = @{}
        foreach ($row in Read-MsiRows $db Property Property,Value) {
            $properties[$row.Property] = $row.Value
        }
        $media = @(Read-MsiRows $db Media Cabinet)
        $upgrades = @(Read-MsiRows $db Upgrade UpgradeCode,VersionMin,VersionMax,ActionProperty)
        $parents = @{}
        $directoryNames = @{}
        foreach ($row in Read-MsiRows $db Directory Directory,Directory_Parent,DefaultDir) {
            $parents[$row.Directory] = $row.Directory_Parent
            $directoryNames[$row.Directory] = ($row.DefaultDir -split '\|')[-1]
        }
        $versioned = $parents.SumiInstallDir -eq 'SumiReleasesDir'
        $steps = @{}
        foreach ($row in Read-MsiRows $db InstallExecuteSequence Action,Condition,Sequence) {
            $steps[$row.Action] = $row
        }
        $components = @{}
        foreach ($row in Read-MsiRows $db Component Component,ComponentId,Directory_,Attributes) {
            if (([int]$row.Attributes -band 256) -eq 0) {
                throw "The ARM64 package has a non-native component: $($row.Component)"
            }
            $components[$row.Component] = $row
        }
        $files = @{}
        foreach ($row in Read-MsiRows $db File File,Component_,FileName) {
            $component = $components[$row.Component_]
            $name = ($row.FileName -split '\|')[-1]
            $files["$($component.Directory_)/$name"] = $component.ComponentId
        }
        $tables = @(Read-MsiRows $db _Tables Name | ForEach-Object Name)
        if ($template -ne 'Arm64;1041' -or $properties.ProductName -ne 'Sumi IME Preview' -or
            $properties.ALLUSERS -ne '1' -or $properties.REBOOT -ne 'ReallySuppress' -or
            $properties.MSIRESTARTMANAGERCONTROL -ne 'Disable' -or
            $media.Count -eq 0 -or @($media | Where-Object { $_.Cabinet -notlike '#*' }).Count -ne 0 -or
            'ServiceInstall' -in $tables -or 'ServiceControl' -in $tables) {
            throw 'Unexpected package identity, restart behavior, service, or external cabinet.'
        }
        if ([int]$steps.RemoveExistingProducts.Sequence -le [int]$steps.InstallExecute.Sequence -or
            [int]$steps.RemoveExistingProducts.Sequence -ge [int]$steps.InstallFinalize.Sequence -or
            [int]$steps.CheckSumiInstallTarget.Sequence -le [int]$steps.AppSearch.Sequence -or
            [int]$steps.CheckSumiInstallTarget.Sequence -ge [int]$steps.InstallInitialize.Sequence -or
            [int]$steps.RollbackSumiTipRemoval.Sequence -ge [int]$steps.UnregisterSumiTip.Sequence -or
            $steps.UnregisterSumiTip.Condition -notlike '*NOT UPGRADINGPRODUCTCODE*' -or
            $steps.DisableSumiForUser.Condition -notlike '*NOT UPGRADINGPRODUCTCODE*' -or
            @($upgrades | Where-Object { $_.ActionProperty -eq 'WIX_UPGRADE_DETECTED' -and
                $_.VersionMax -eq $properties.ProductVersion -and $_.UpgradeCode -eq $properties.UpgradeCode }).Count -ne 1) {
            throw 'This package will not adopt and upgrade the expected Sumi installation.'
        }
        if ($versioned) {
            $actions = @{}
            foreach ($row in Read-MsiRows $db CustomAction Action,Type) {
                $actions[$row.Action] = [int]$row.Type
            }
            $conditions = @(Read-MsiRows $db LaunchCondition Condition)
            if ($directoryNames.SumiReleasesDir -ne 'Sumi IME Preview Releases' -or
                $directoryNames.SumiInstallDir -ne $properties.ProductVersion -or
                $steps.RemoveFiles.Condition -ne 'NOT UPGRADINGPRODUCTCODE' -or
                @($conditions | Where-Object Condition -like '*MsiSystemRebootPending*').Count -ne 0 -or
                @($conditions | Where-Object Condition -eq 'NOT RollbackDisabled').Count -ne 1 -or
                [int]$steps.CheckLegacySumiMsiFiles.Sequence -le [int]$steps.InstallInitialize.Sequence -or
                [int]$steps.CheckLegacySumiMsiFiles.Sequence -ge [int]$steps.InstallFiles.Sequence -or
                [int]$steps.RollbackSumiActivation.Sequence -le [int]$steps.InstallFiles.Sequence -or
                [int]$steps.ActivateSumiRelease.Sequence -le [int]$steps.RollbackSumiActivation.Sequence -or
                [int]$steps.ActivateSumiRelease.Sequence -ge [int]$steps.InstallExecute.Sequence -or
                [int]$steps.RetireSumiRuntime.Sequence -le [int]$steps.ActivateSumiRelease.Sequence -or
                [int]$steps.RetireSumiFiles.Sequence -le [int]$steps.RetireSumiRuntime.Sequence -or
                [int]$steps.RetireSumiFiles.Sequence -ge [int]$steps.InstallFinalize.Sequence -or
                ($actions.ActivateSumiRelease -band 0xf00) -ne 0xc00 -or
                ($actions.RetireSumiRuntime -band 0xe00) -ne 0x600 -or
                ($actions.RetireSumiFiles -band 0xe40) -ne 0xe40 -or
                ($actions.RollbackSumiActivation -band 0xd00) -ne 0xd00 -or
                !$files.ContainsKey('SumiInstallDir/sumi_ime_registration.exe')) {
                throw 'The versioned package does not activate and retire releases in the expected order.'
            }
        } elseif ($directoryNames.SumiInstallDir -ne 'Sumi IME Preview' -or
                  [int]$steps.RollbackSumiTipRegistration.Sequence -ge [int]$steps.RegisterSumiTip.Sequence -or
                  $steps.RegisterSumiTip.Condition -notlike '*NOT SUMI_REGISTERED_PATH*') {
            throw 'The flat baseline does not use the expected registration and layout.'
        }
        return [pscustomobject]@{
            Properties=$properties
            Files=$files
            Components=$components
            Versioned=$versioned
        }
    } finally {
        [void][Runtime.InteropServices.Marshal]::ReleaseComObject($db)
        [void][Runtime.InteropServices.Marshal]::ReleaseComObject($installer)
    }
}

$Msi = (Resolve-Path -LiteralPath $Msi).Path
$Bundle = (Resolve-Path -LiteralPath $Bundle).Path
$initial = Read-Msi $Msi
if ($UpgradeMsi) {
    $upgrade = Read-Msi (Resolve-Path -LiteralPath $UpgradeMsi).Path
    if ($initial.Properties.UpgradeCode -ne $upgrade.Properties.UpgradeCode -or
        $initial.Properties.ProductCode -eq $upgrade.Properties.ProductCode -or
        [version]$initial.Properties.ProductVersion -ge [version]$upgrade.Properties.ProductVersion) {
        throw 'Expected a newer ProductCode/version in the same MSI upgrade family.'
    }
    foreach ($file in 'sumi_tip64arm.dll','SumiSettings.exe','sumi_server.exe','sumi_renderer.exe') {
        $key = "SumiInstallDir/$file"
        if (!$initial.Files.ContainsKey($key) -or !$upgrade.Files.ContainsKey($key)) {
            throw "Shared Sumi file is missing: $file"
        }
    }
    if ($initial.Components.SumiMsiOwnership.ComponentId -ne
        $upgrade.Components.SumiMsiOwnership.ComponentId) {
        throw 'Sumi MSI ownership must have one stable component identity.'
    }
    if ($initial.Versioned -and $upgrade.Versioned -and
        $initial.Components.SumiSettingsLink.ComponentId -ne
        $upgrade.Components.SumiSettingsLink.ComponentId) {
        throw 'The settings shortcut must not be removed by the older MSI.'
    }
    foreach ($file in $initial.Files.Keys) {
        if ($upgrade.Files.ContainsKey($file) -and
            ($initial.Files[$file] -eq $upgrade.Files[$file]) -eq $upgrade.Versioned) {
            throw "File component identity does not match the destination layout: $file"
        }
    }
    Write-Output 'Verified the MSI upgrade family, stable ownership and payload component identities.'
}

$destination = Join-Path (Split-Path -Parent $Msi) ('test-extract-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $destination
$log = Join-Path $destination 'msiexec.log'
$arguments = @('/a', ('"' + $Msi + '"'), '/qn', '/norestart',
               ('TARGETDIR="' + $destination + '"'), '/L*v', ('"' + $log + '"'))
$msiexec = Join-Path $env:WINDIR 'System32\msiexec.exe'
$process = Start-Process -FilePath $msiexec -ArgumentList $arguments -PassThru -NoNewWindow
try {
    if (-not $process.WaitForExit(120000) -or $process.ExitCode -ne 0) {
        throw "MSI administrative extraction failed. Log: $log"
    }
} finally {
    $process.Dispose()
}

$payload = @(Get-ChildItem -LiteralPath $destination -Recurse -Directory |
    Where-Object {
        if ($initial.Versioned) {
            $_.Name -eq $initial.Properties.ProductVersion -and $_.Parent.Name -eq 'Sumi IME Preview Releases'
        } else { $_.Name -eq 'Sumi IME Preview' }
    })
if ($payload.Count -ne 1) { throw 'The MSI did not extract one Sumi payload.' }
$expected = @(Get-ChildItem -LiteralPath $Bundle -Recurse -File |
    Where-Object { $initial.Versioned -or $_.Name -ne 'sumi_ime_registration.exe' })
$actual = @(Get-ChildItem -LiteralPath $payload[0].FullName -Recurse -File)
if ($expected.Count -ne $actual.Count) { throw 'Package payload file count differs from staging.' }
foreach ($file in $expected) {
    $relative = $file.FullName.Substring($Bundle.Length + 1)
    $target = Join-Path $payload[0].FullName $relative
    if ((Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $file.FullName).Hash) {
        throw "Extracted payload differs: $relative"
    }
}
Write-Output "Verified all $($expected.Count) extracted files. No product or input method was installed."
