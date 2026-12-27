param(
    [Parameter(Mandatory = $true)][string]$SdkRoot,
    [string]$SourceDirectory = $env:DCTS_DEPTH_SDK_DIR,
    [string]$UsbRoot = $env:DCTS_DEPTH_USB_DIR,
    [string]$DeployDirectory = ''
)

$ErrorActionPreference = 'Stop'
$pin = Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'depth_sdk.psd1')
$package = $pin.Package
$SdkRoot = [IO.Path]::GetFullPath($SdkRoot)
$manifestPath = Join-Path $SdkRoot 'sdk-manifest.json'
$prepareLocalCopy = !(Test-Path -LiteralPath $manifestPath -PathType Leaf)
$inputRoot = $SdkRoot
if ($prepareLocalCopy) {
    if (!$SourceDirectory) { throw "Set DCTS_DEPTH_SDK_DIR to the unpacked Windows $package package." }
    $inputRoot = [IO.Path]::GetFullPath($SourceDirectory)
    if (!(Test-Path -LiteralPath (Join-Path $inputRoot 'sdk-manifest.json') -PathType Leaf)) {
        throw "Set DCTS_DEPTH_SDK_DIR to the unpacked Windows $package package."
    }
    if ((Split-Path $SdkRoot -Leaf) -notin "$package-Base-Windows-x64","$package-IMU-Windows-x64") {
        throw "A local SDK preparation root must end in $package."
    }
}
$inputManifest = Join-Path $inputRoot 'sdk-manifest.json'
$manifestHash = (Get-FileHash -LiteralPath $inputManifest -Algorithm SHA256).Hash
if ($manifestHash -notin $pin.Manifests.Values) {
    throw "The unpacked Windows depth SDK manifest does not match $package."
}

$manifest = Get-Content -LiteralPath $inputManifest -Raw -Encoding UTF8 | ConvertFrom-Json
$streams = if ($manifest.edition -ceq 'Base') { 'RGB,ToF' } else { 'RGB,ToF,IMU' }
if ($prepareLocalCopy -and (Split-Path $SdkRoot -Leaf) -cne "$package-$($manifest.edition)-Windows-x64") {
    throw "Use a matching local SDK cache directory for $($manifest.edition)."
}
if ($manifest.sdk_version -cne $pin.Version -or $manifest.abi_version -ne $pin.Abi -or
    $manifestHash -ne $pin.Manifests[$manifest.edition] -or $manifest.platform -cne 'windows-x64' -or
    $manifest.exported_functions -ne $pin.Exports -or ($manifest.streams -join ',') -cne $streams) {
    throw "Expected the Windows x64 Base or IMU package $package, ABI v$($pin.Abi)."
}
# The two USB binaries have their own ABI and do not import the capture SDK.
# Use only their own header and import library from this separately pinned package.
if (!$UsbRoot) { $UsbRoot = Join-Path (Split-Path $PSScriptRoot -Parent) "x64/sdk-dependencies/$($pin.Usb.Package)" }
$UsbRoot = [IO.Path]::GetFullPath($UsbRoot)
$usbManifest = Join-Path $UsbRoot 'sdk-manifest.json'
if (!(Test-Path -LiteralPath $usbManifest -PathType Leaf) -or
    (Get-FileHash -LiteralPath $usbManifest -Algorithm SHA256).Hash -ne $pin.Usb.Manifest) {
    throw "Set DCTS_DEPTH_USB_DIR to the unpacked Windows package containing USB $($pin.Usb.Version)."
}
$usb = Get-Content -LiteralPath $usbManifest -Raw -Encoding UTF8 | ConvertFrom-Json
if ($usb.extensions.usb -cne $pin.Usb.Version) { throw 'Unexpected depth USB extension version.' }
$usbFiles = @('SDK/include/DepthUsb.h', 'SDK/lib/CxwlDepthUsb.lib', 'LICENSE')
$usbFiles += $pin.Usb.Runtime | ForEach-Object { "SDK/bin/$_" }
foreach ($relative in $usbFiles) {
    $source = Join-Path $UsbRoot $relative
    if (!(Test-Path -LiteralPath $source -PathType Leaf) -or
        (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $usb.sha256.$relative) {
        throw "USB extension input is missing or has changed: $relative"
    }
}

$ffmpegFiles = $pin.Decoders
$appFiles = @('CxwlDepthSdk.dll') + $ffmpegFiles
$sdkFiles = @('SDK/include/DepthSdk.h', 'SDK/include/DepthSdkVersion.h', 'SDK/lib/CxwlDepthSdk.lib')
$sdkFiles += $appFiles | ForEach-Object { "SDK/bin/$_" }
$sdkFiles += $manifest.sha256.PSObject.Properties.Name | Where-Object {
    $_ -match '^(SDK/bin/(networkinformation/|tls/)|Licenses/|LICENSE$)'
}

foreach ($relative in $sdkFiles) {
    $source = Join-Path $inputRoot $relative
    if (!(Test-Path -LiteralPath $source -PathType Leaf) -or
        (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $manifest.sha256.$relative) {
        throw "SDK input is missing or has changed: $relative"
    }
}

if ($prepareLocalCopy) {
    $parent = Split-Path $SdkRoot -Parent
    $temporary = Join-Path $parent ('.stage-' + [guid]::NewGuid().ToString('N'))
    try {
        foreach ($relative in @('sdk-manifest.json') + $sdkFiles) {
            $target = Join-Path $temporary $relative
            New-Item -ItemType Directory -Force -Path (Split-Path $target -Parent) | Out-Null
            Copy-Item -LiteralPath (Join-Path $inputRoot $relative) -Destination $target
        }
        try {
            [IO.Directory]::Move($temporary, $SdkRoot)
        } catch [IO.IOException] {
            if (!(Test-Path -LiteralPath $manifestPath -PathType Leaf) -or
                (Get-FileHash -LiteralPath $manifestPath -Algorithm SHA256).Hash -ne $manifestHash) { throw }
        }
    } finally {
        if (Test-Path -LiteralPath $temporary) {
            $staged = Get-Item -LiteralPath $temporary -Force
            if ($staged.FullName -ne $temporary -or
                !$staged.FullName.StartsWith($parent + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase) -or
                ($staged.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                throw 'Unexpected SDK staging directory.'
            }
            Remove-Item -LiteralPath $staged.FullName -Recurse -Force
        }
    }
}

if ($DeployDirectory) {
    New-Item -ItemType Directory -Force -Path $DeployDirectory | Out-Null
    $sdkRuntime = Join-Path $DeployDirectory 'cxwl-depth-sdk'
    New-Item -ItemType Directory -Force -Path $sdkRuntime | Out-Null
    Copy-Item -LiteralPath $manifestPath -Destination $sdkRuntime -Force
    $usbNotices = Join-Path $sdkRuntime 'usb'
    New-Item -ItemType Directory -Force -Path $usbNotices | Out-Null
    Copy-Item -LiteralPath $usbManifest, (Join-Path $UsbRoot 'LICENSE') -Destination $usbNotices -Force
    foreach ($file in $pin.Usb.Runtime) {
        Copy-Item -LiteralPath (Join-Path $UsbRoot "SDK/bin/$file") -Destination $DeployDirectory -Force
    }
    foreach ($relative in $sdkFiles) {
        $source = Join-Path $SdkRoot $relative
        $name = Split-Path $relative -Leaf
        if ($appFiles -contains $name) {
            Copy-Item -LiteralPath $source -Destination (Join-Path $DeployDirectory $name) -Force
            if ($ffmpegFiles -notcontains $name) { continue }
        }
        $target = if ($relative -match '^SDK/bin/(networkinformation|tls)/') {
            Join-Path $DeployDirectory $relative.Substring('SDK/bin/'.Length)
        } elseif ($relative.StartsWith('SDK/bin/')) {
            # The SDK resolves FFmpeg relative to the directory passed to the API.
            Join-Path $sdkRuntime $relative.Substring('SDK/bin/'.Length)
        } elseif ($relative.StartsWith('Licenses/') -or $relative -eq 'LICENSE') {
            Join-Path $sdkRuntime $relative
        } else { continue }
        New-Item -ItemType Directory -Force -Path (Split-Path $target -Parent) | Out-Null
        Copy-Item -LiteralPath $source -Destination $target -Force
    }
}
