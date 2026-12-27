param(
    [Parameter(Mandatory)][ValidateSet('Glove','Tactile')][string]$Module,
    [Parameter(Mandatory)][string]$SdkRoot,
    [string]$DeployDirectory
)
$ErrorActionPreference='Stop'
if ($PSVersionTable.PSEdition -eq 'Desktop') {
    $env:PSModulePath="$PSHOME\Modules;$env:ProgramFiles\WindowsPowerShell\Modules"
}
$project=Split-Path $PSScriptRoot -Parent
$pin=Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'touch_sdk.psd1')
$expected=$pin[$Module]
$manifest=Join-Path $SdkRoot 'sdk-manifest.json'
if (!(Test-Path -LiteralPath $manifest -PathType Leaf) -or
    (Get-FileHash -LiteralPath $manifest -Algorithm SHA256).Hash -ne $expected.ManifestSha256) {
    throw "Set DCTS_$($Module.ToUpperInvariant())_SDK_DIR to the extracted CXWL $Module $($expected.Version) Windows x64 release with the pinned manifest."
}
$data=Get-Content -LiteralPath $manifest -Raw -Encoding UTF8 | ConvertFrom-Json
if ($data.sdk_version -cne $expected.Version -or $data.abi -ne $expected.Abi -or $data.platform -cne 'Windows x64') {
    throw "Wrong $Module SDK version, ABI or platform."
}
$library="Cxwl$Module"
$dll="SDK/bin/$library.dll"
$notice='Licenses/Third-Party-Notices.txt'
$inputs=@($dll,$notice,"SDK/include/$library.h","SDK/include/$library.hpp","SDK/lib/$library.lib")
foreach ($map in $expected.Maps) { $inputs+="SDK/Mapping/$map.json" }
foreach ($relative in $inputs) {
    $match=@($data.files | Where-Object { $_.path -ceq $relative })
    if ($match.Count -ne 1 -or (Get-FileHash -LiteralPath (Join-Path $SdkRoot $relative) -Algorithm SHA256).Hash -ne $match[0].sha256) {
        throw "Unexpected $Module SDK input: $relative"
    }
}
if ($Module -eq 'Glove') {
    foreach ($hand in 'left','right') {
        $actual=[IO.File]::ReadAllText((Join-Path $SdkRoot "SDK/Mapping/$hand.json"))
        $embedded=[IO.File]::ReadAllText((Join-Path $project "assets/tactile_glove/$hand.json"))
        if (!$actual.Replace("`r`n","`n").Equals($embedded.Replace("`r`n","`n"))) {
            throw "Review $hand glove mapping before updating the embedded profile."
        }
    }
}
if ($DeployDirectory) {
    $runtime=Join-Path $DeployDirectory "cxwl-$($Module.ToLowerInvariant())-sdk"
    New-Item -ItemType Directory -Force -Path $runtime | Out-Null
    foreach ($relative in $dll,$notice) {
        $source=Join-Path $SdkRoot $relative
        $folder=if ($Module -eq 'Tactile' -and $relative -eq $dll) { $DeployDirectory } else { $runtime }
        $target=Join-Path $folder (Split-Path $relative -Leaf)
        if (!(Test-Path -LiteralPath $target) -or (Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $source).Hash) {
            Copy-Item -LiteralPath $source -Destination $target -Force
        }
    }
}
