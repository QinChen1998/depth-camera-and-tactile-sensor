param(
    [Parameter(Mandatory)][string]$SdkRoot,
    [ValidateSet('Debug','Release')][string]$Configuration='Release'
)
$ErrorActionPreference='Stop'
# MSBuild may inherit the PowerShell 7 module search path from its caller.
if ($PSVersionTable.PSEdition -eq 'Desktop') {
    $env:PSModulePath="$PSHOME\Modules;$env:ProgramFiles\WindowsPowerShell\Modules"
}
$project=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
if (!(Test-Path -LiteralPath (Join-Path $SdkRoot 'SDK/include/CxwlGlove.h'))) {
    throw 'Set DCTS_GLOVE_SDK_DIR to the CXWL Glove 2.2.0 Windows x64 package or its source checkout.'
}
$sdk=(Resolve-Path -LiteralPath $SdkRoot).Path
$header=Get-Content -LiteralPath (Join-Path $sdk 'SDK/include/CxwlGlove.h') -Raw -Encoding UTF8
if ($header -notmatch 'Cxg_GetUsbDiagnostics\(' -or $header -notmatch 'Cxg_OpenUsbWithRate\(' -or $header -notmatch 'CXG_USB_MAX_HZ 50u') {
    throw 'Expected glove SDK 2.2.0 with five-channel, diagnostics and rate control APIs.'
}
$build=Join-Path $project "x64/sdk-dependencies/CxwlGlove-abi2-$Configuration"
$runtime=Join-Path $build 'runtime'
foreach ($hand in 'left','right') {
    $map=Join-Path $sdk "SDK/Mapping/$hand.json"
    $local=Join-Path $project "assets/tactile_glove/$hand.json"
    # Windows checkouts can store CRLF while the packaged JSON uses LF.
    # Keep the comparison byte-exact (including any BOM) apart from CRLF.
    $encoding=[Text.Encoding]::GetEncoding(28591)
    $actual=$encoding.GetString([IO.File]::ReadAllBytes($map)).Replace("`r`n","`n")
    $expected=$encoding.GetString([IO.File]::ReadAllBytes($local)).Replace("`r`n","`n")
    if (![string]::Equals($actual,$expected,[StringComparison]::Ordinal)) {
        throw "Glove $hand point map differs from the checked-in layout. Review the mapping before updating it."
    }
}
$dll=Join-Path $sdk 'SDK/bin/CxwlGlove.dll'
if (Test-Path -LiteralPath (Join-Path $sdk 'src/api.cpp')) {
    # Build from the actual working tree, including uncommitted SDK fixes. Never write into the SDK checkout.
    $cmake=(Get-Command cmake.exe -ErrorAction Stop).Source
    $binary=Join-Path $build 'msvc-v143-glove220'
    & $cmake -S $sdk -B $binary -G 'Visual Studio 17 2022' -A 'x64,version=10.0.22621.0' -DCXG_BUILD_WORKBENCH=OFF -DCXG_BUILD_VIEWER=OFF -DBUILD_TESTING=OFF
    if ($LASTEXITCODE) { throw 'Glove SDK configuration failed.' }
    & $cmake --build $binary --config Release --target CxwlGlove -- /m:1 /nr:false
    if ($LASTEXITCODE) { throw 'Glove SDK build failed.' }
    $dll=Join-Path $binary 'bin/Release/CxwlGlove.dll'
}
if ((Get-Item -LiteralPath $dll).VersionInfo.ProductVersion -ne '2.2.0') {
    throw 'Expected CxwlGlove.dll 2.2.0 (C ABI 2).'
}
New-Item -ItemType Directory -Force -Path $runtime | Out-Null
foreach ($file in $dll,(Join-Path $sdk 'Licenses/Third-Party-Notices.txt')) {
    $target=Join-Path $runtime (Split-Path $file -Leaf)
    if (!(Test-Path -LiteralPath $target) -or (Get-FileHash -LiteralPath $target).Hash -ne (Get-FileHash -LiteralPath $file).Hash) {
        Copy-Item -LiteralPath $file -Destination $target -Force
    }
}
