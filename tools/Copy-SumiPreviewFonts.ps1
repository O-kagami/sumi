# Sumi-specific code. See LICENSE-SUMI.md.
# Package unmodified Google Fonts at build time. Sumi itself never downloads fonts.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Destination)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$revision = '5026800714d07231937d92eb4cceabf06e05d74e'
$repo = Split-Path -Parent $PSScriptRoot
$cache = Join-Path $repo "src/third_party_cache/sumi-fonts/$revision"
$files = [ordered]@{
    'zenkakugothicnew/ZenKakuGothicNew-Light.ttf' = 'AD4E9733F96397ED0C99C295D9B3B56E39A0E0BC02B0AC56CE3ADE7793A1EEF1'
    'zenkakugothicnew/ZenKakuGothicNew-Regular.ttf' = 'B840CD07A67D89CACCA44249AE49AA99EE7640EB5CE623BE8D8983D6AABAC801'
    'zenkakugothicnew/ZenKakuGothicNew-Medium.ttf' = '651A3F7280B7F36262601EE76D8388A8DC4372DCC67AFF025A608939A562B525'
    'zenkakugothicnew/ZenKakuGothicNew-Bold.ttf' = '0081CEDABC4921982FCD061F845A005664AC7FB642AF2DD34B4007BC63CCD235'
    'zenkakugothicnew/ZenKakuGothicNew-Black.ttf' = '795819A979184981842994D8F4EB9E14CE443D687BD5E731D6CA67DED8F92261'
    'zenkakugothicnew/OFL.txt' = '0FAC78A235C98D640CB06332EB5362C211D86FA03C011DF438C35005D22AD2C7'
    'zenkakugothicantique/ZenKakuGothicAntique-Light.ttf' = '1F4FD2AD3F837F4B14CDA167DA22AEE86AD3ADE20A6FF8AA931360D4676B7B66'
    'zenkakugothicantique/ZenKakuGothicAntique-Regular.ttf' = 'E79B874EF1AE0CFE5B9D750F5990D408874300B17C7A02CB6E86E73A14A33005'
    'zenkakugothicantique/ZenKakuGothicAntique-Medium.ttf' = '02BDC45744FD357B04C1A8FB0F2392A8C31B3A9250ACB9899252A933EC66F4B6'
    'zenkakugothicantique/ZenKakuGothicAntique-Bold.ttf' = 'C0C631A6A4E51D4C29C8C84C40FCA30B820E966D9A521C039029A19B4E438C29'
    'zenkakugothicantique/ZenKakuGothicAntique-Black.ttf' = 'A7283B2E53D78ED1368F3B73C54410D3FBEB9F0E2E9DA93B6C2C67A1E7C2900A'
    'zenkakugothicantique/OFL.txt' = '0FAC78A235C98D640CB06332EB5362C211D86FA03C011DF438C35005D22AD2C7'
    'bizudgothic/BIZUDGothic-Regular.ttf' = '709FCD41E3209FB765DA750472F55CCDF925653E9FA7E1EB007CB65C8F749C75'
    'bizudgothic/BIZUDGothic-Bold.ttf' = '98A528B6B638463041968783CC0F63ADAF4CDC26F5398AFED68BAB712D1113F3'
    'bizudgothic/OFL.txt' = 'E753D7155D53C747D037A445E584C8ECFCA6DD79846DB610417E282A736B28BC'
}

foreach ($relative in $files.Keys) {
    $source = Join-Path $cache $relative
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
        $null = [IO.Directory]::CreateDirectory((Split-Path -Parent $source))
        $download = $source + '.' + [guid]::NewGuid().ToString('N') + '.tmp'
        try {
            Invoke-WebRequest -Uri "https://raw.githubusercontent.com/google/fonts/$revision/ofl/$relative" `
                -OutFile $download -TimeoutSec 45 -UseBasicParsing
            if ((Get-FileHash -LiteralPath $download -Algorithm SHA256).Hash -ne $files[$relative]) {
                throw "Downloaded font or notice did not match its lock: $relative"
            }
            [IO.File]::Move($download, $source)
        } finally {
            if (Test-Path -LiteralPath $download) { Remove-Item -LiteralPath $download }
        }
    }
    if ((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $files[$relative]) {
        throw "Cached font or notice did not match its lock: $relative"
    }
}

$null = [IO.Directory]::CreateDirectory($Destination)
foreach ($relative in $files.Keys) {
    $name = Split-Path -Leaf $relative
    if ($name -eq 'OFL.txt') {
        $name = (Split-Path -Leaf (Split-Path -Parent $relative)) + '-OFL.txt'
    }
    [IO.File]::Copy((Join-Path $cache $relative), (Join-Path $Destination $name), $false)
}
