param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [ValidateSet('Normal','Customer')][string]$Edition='Normal',
    [string]$QtRoot='',
    [string]$MSBuild='',
    [string]$Version='',
    [switch]$StageOnly,
    [string]$Iscc='',
    [string]$ChineseMessages='',
    [switch]$UseStagedPayload,
    [switch]$WithValidationInstaller
)
$ErrorActionPreference='Stop'
$project=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$depthPin=Import-PowerShellDataFile -LiteralPath (Join-Path $project 'tools/depth_sdk.psd1')
. (Join-Path $project 'tools/resolve_vs2022_toolchain.ps1')
$work=[IO.Path]::GetFullPath($BuildDirectory)
$validation=Join-Path $project 'x64\validation'
if(-not $work.StartsWith($validation+'\',[StringComparison]::OrdinalIgnoreCase)){
    throw 'Use an isolated subdirectory of x64/validation.'
}
$Edition=if($Edition -eq 'Customer'){'Customer'}else{'Normal'}
$full=if($Edition -eq 'Customer'){3}else{7}
$inventory='workbench-modules.ini'
$exe='触想工作台.exe'
$product=Get-Content -LiteralPath (Join-Path $project 'DCTS_APP.json') -Raw | ConvertFrom-Json -AsHashtable
if(!$Version){$Version=$product.version}
if($Version -notmatch '^\d+\.\d+\.\d+(\.\d+)?$'){throw 'Invalid installer version.'}
$profile=if($Edition -eq 'Customer'){$product.customer}else{$product}
$imagingSchemes=$profile.imaging_schemes
if(!$imagingSchemes -or $profile.measurement_capture -isnot [bool]){throw 'Invalid desktop edition settings.'}
if($Edition -eq 'Customer' -and @($imagingSchemes | Where-Object {$_ -cnotlike 'board_native_*'}).Count){
    throw 'The customer edition requires native board imaging schemes.'
}
$editionLabel=if($Edition -eq 'Customer'){'客户版'}else{'内测版'}
$desktopReceipt=Join-Path $work 'desktop-imaging.json'
$touchPin=Import-PowerShellDataFile -LiteralPath (Join-Path $project 'tools/touch_sdk.psd1')
$touchBits=@{Tactile=2;Glove=4}

function Invoke-Native([string]$Program,[string[]]$Arguments){
    & $Program @Arguments
    if($LASTEXITCODE -ne 0){throw "$Program failed ($LASTEXITCODE)"}
}
function Digest([string]$Path){
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}
function Copy-Relative([string]$Source,[string]$Destination,[string]$Name){
    if($Name -notmatch '^[A-Za-z0-9_. /-]+$' -or ($Name -split '/') -contains '..' -or $Name.StartsWith('/')){
        throw "Unexpected manifest path $Name"
    }
    $target=Join-Path $Destination $Name
    New-Item -ItemType Directory -Path (Split-Path $target) -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $Source $Name) -Destination $target
}
function Write-Json([string]$Path,$Value){
    $Value | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $Path -Encoding utf8NoBOM
}

function Get-SourceSnapshot {
    if(!(Test-Path -LiteralPath (Join-Path $project '.git'))){return @{commit=$null; fingerprint=$null; dirty=$null}}
    $commit=& git -C $project rev-parse --verify HEAD
    if($LASTEXITCODE){throw 'Cannot identify the source commit.'}
    $tracked=@(& git -C $project -c core.quotepath=false diff --name-only --no-renames HEAD --)
    if($LASTEXITCODE){throw 'Cannot identify modified source files.'}
    $untracked=@(& git -C $project -c core.quotepath=false ls-files --others --exclude-standard)
    if($LASTEXITCODE){throw 'Cannot identify new source files.'}
    $paths=@(($tracked+$untracked) | Sort-Object -CaseSensitive -Unique)
    $files=foreach($relative in $paths){
        $path=Join-Path $project $relative
        $hash=if(Test-Path -LiteralPath $path -PathType Leaf){Digest $path}else{'deleted'}
        "$relative $hash"
    }
    $bytes=[Text.Encoding]::UTF8.GetBytes((@($commit)+@($files)) -join "`n")
    $fingerprint=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)).ToLowerInvariant()
    return @{commit=$commit; fingerprint=$fingerprint; dirty=($paths.Count -gt 0)}
}


function Get-Payload([int]$Mask) {
    if($Mask -eq $full){return Join-Path $work 'payload'}
    return Join-Path $work "payload-$Mask"
}

function Get-Selection([int]$Mask) {
    if($Mask -band 1){'depth_camera'}
    if($Mask -band 2){'magnetic_tactile'}
    if($Mask -band 4){'tactile_glove'}
}

function Assert-EditionInfo($Info,[int]$Mask) {
    if($Info.edition -cne $Edition -or $Info.version -cne $product.version -or
       $Info.module_mask -ne $Mask -or ($Info.modules -join ',') -cne ((Get-Selection $Mask) -join ',') -or
       $Info.measurement_capture -isnot [bool]){
        throw "The compiled desktop does not match $Edition / $Mask."
    }
    if($Mask -band 1){
        if(($Info.imaging_schemes -join ',') -cne ($imagingSchemes -join ',') -or
            $Info.sdk_version -cne $depthPin.Version -or $Info.sdk_abi -ne $depthPin.Abi -or
            $Info.default_imaging_scheme -cne $imagingSchemes[0] -or $Info.measurement_capture -cne $profile.measurement_capture){
            throw 'Unexpected depth camera capabilities.'
        }
    } elseif($Info.sdk_version -or $Info.sdk_abi -or $Info.default_imaging_scheme -or $Info.imaging_schemes.Count -or $Info.measurement_capture){
        throw 'Camera capabilities leaked into a non-camera build.'
    }
    foreach($name in 'Tactile','Glove'){
        $version=$Info["$($name.ToLowerInvariant())_sdk_version"]
        $abi=$Info["$($name.ToLowerInvariant())_sdk_abi"]
        if($Mask -band $touchBits[$name]){
            if($version -cne $touchPin[$name].Version -or $abi -ne $touchPin[$name].Abi){throw "Wrong $name SDK."}
        } elseif($version -or $abi){throw "Unexpected $name SDK."}
    }
}
function Assert-DepthRuntime([string]$payload){
    $sdk=Join-Path $payload 'cxwl-depth-sdk'
    $manifest=Join-Path $sdk 'sdk-manifest.json'
    if(!(Test-Path -LiteralPath $manifest -PathType Leaf) -or
        (Digest $manifest) -cnotin $depthPin.Manifests.Values){
        throw 'The staged SDK must match a pinned Windows x64 Base or IMU SDK manifest.'
    }
    $usbManifest=Join-Path $sdk 'usb/sdk-manifest.json'
    if(!(Test-Path -LiteralPath $usbManifest -PathType Leaf) -or (Digest $usbManifest) -cne $depthPin.Usb.Manifest){
        throw 'The standalone USB manifest does not match the pinned package.'
    }
    $usbHashes=(Get-Content -LiteralPath $usbManifest -Raw | ConvertFrom-Json -AsHashtable).sha256
    foreach($file in @('LICENSE')+$depthPin.Usb.Runtime){
        $path=if($file -eq 'LICENSE'){Join-Path $sdk 'usb/LICENSE'}else{Join-Path $payload $file}
        $key=if($file -eq 'LICENSE'){'LICENSE'}else{"SDK/bin/$file"}
        if(!(Test-Path -LiteralPath $path -PathType Leaf) -or (Digest $path) -cne $usbHashes[$key]){
            throw "Missing or mismatched depth USB component: $file"
        }
    }
    $hashes=(Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json -AsHashtable).sha256

    foreach($entry in $hashes.GetEnumerator()){
        $path=$entry.Key
        $installed = switch -Regex ($path) {
            '^SDK/bin/CxwlDepthSdk\.dll$' { 'CxwlDepthSdk.dll'; break }
            '^SDK/bin/(avcodec-61|avformat-61|avutil-59|swresample-5|swscale-8)\.dll$' {
                'cxwl-depth-sdk/'+(Split-Path $path -Leaf); break
            }
            '^SDK/bin/(networkinformation|tls)/' { $path.Substring('SDK/bin/'.Length); break }
            '^(LICENSE$|Licenses/)' { 'cxwl-depth-sdk/'+$path; break }
        }
        if(!$installed){continue}
        $file=Join-Path $payload $installed
        if(!(Test-Path -LiteralPath $file -PathType Leaf) -or (Digest $file) -cne $entry.Value){
            throw "The staged runtime does not match the Windows depth SDK file: $installed"
        }

        # Windows can resolve a decoder from the application directory before
        # the SDK subdirectory. Verify both copies.
        $name=Split-Path $installed -Leaf
        if($depthPin.Decoders -contains $name){
            $file=Join-Path $payload $name
            if(!(Test-Path -LiteralPath $file -PathType Leaf) -or (Digest $file) -cne $entry.Value){
                throw "The application decoder does not match the pinned SDK: $name"
            }

        }
    }
}

function Get-QtNotices([int]$Mask){
    'qtbase','qtsvg','qtimageformats'
    if($Mask -band 1){'qtmultimedia'}
    if($Mask -band 2){'qtserialport'}
}

function Stage-Desktop([int]$Mask){
    $desktop=Join-Path $work "desktop-$Mask"
    $payload=Get-Payload $Mask
    New-Item -ItemType Directory -Force -Path $desktop | Out-Null
    Invoke-Native $toolchain.MSBuild @(
        (Join-Path $project 'Depth Camera and Tactile Sensor.sln'),'/t:Build','/p:Configuration=Release','/p:Platform=x64',
        "/p:QtInstall=$qt","/p:DctsEdition=$Edition",'/p:DctsInstallerBuild=true',"/p:DctsModuleMask=$Mask",
        "/p:OutDir=$desktop/","/p:IntDir=$work/obj-$Mask/",
        '/m:2','/nologo','/v:minimal',"/flp:logfile=$work/build-$Mask.log;verbosity=normal")
    New-Item -ItemType Directory -Path $payload | Out-Null
    Copy-Item -LiteralPath (Join-Path $desktop $exe) -Destination $payload
    Invoke-Native (Join-Path $qt 'bin/windeployqt.exe') @(
        '--release','--no-translations','--no-compiler-runtime',(Join-Path $payload $exe))
    Get-ChildItem -LiteralPath $toolchain.RedistDirectories[0] -Filter '*.dll' | Copy-Item -Destination $payload
    $notices=Join-Path $payload 'licenses'
    if($Mask -band 1){
        Copy-Relative $desktop $payload 'CxwlDepthSdk.dll'
        foreach($file in $depthPin.Usb.Runtime){Copy-Relative $desktop $payload $file}
        Copy-Item -LiteralPath (Join-Path $desktop 'cxwl-depth-sdk') -Destination $payload -Recurse
        foreach($pluginDirectory in 'networkinformation','tls'){
            foreach($plugin in Get-ChildItem -LiteralPath (Join-Path $desktop $pluginDirectory) -File){
                Copy-Relative $desktop $payload "$pluginDirectory/$($plugin.Name)"
            }
        }
        Copy-Relative (Join-Path $project 'third_party/ffmpeg_7_1_3') $notices 'COPYING.LGPLv2.1'
    }
    if($Mask -band 2){
        Copy-Relative $desktop $payload 'CxwlTactile.dll'
        Copy-Relative $desktop $payload 'cxwl-tactile-sdk/Third-Party-Notices.txt'
    }
    if($Mask -band 4){
        Copy-Relative $desktop $payload 'cxwl-glove-sdk/CxwlGlove.dll'
        Copy-Relative $desktop $payload 'cxwl-glove-sdk/Third-Party-Notices.txt'
    }
    Copy-Relative $PSScriptRoot $notices 'Third-Party-Notices.txt'
    # A binary-only Qt installation can lack the source licenses and image
    # plugin SBOM. The verified full deployment ships the same Qt 6.11.1 files.
    $sdkLicenses=Join-Path (Get-Payload $full) 'cxwl-depth-sdk/Licenses'
    $qtLicenses=Join-Path (Split-Path $qt) 'Src/qtbase/LICENSES'
    if(!(Test-Path -LiteralPath (Join-Path $qtLicenses 'LGPL-3.0-only.txt') -PathType Leaf)){$qtLicenses=$sdkLicenses}
    Copy-Relative $qtLicenses $notices 'LGPL-3.0-only.txt'
    foreach($module in (Get-QtNotices $Mask)){
        $sourceSbom=Join-Path $qt 'sbom'
        $file="$module-6.11.1.spdx"
        if(!(Test-Path -LiteralPath (Join-Path $sourceSbom $file) -PathType Leaf)){
            $sourceSbom=Join-Path $sdkLicenses 'qt-sbom'
        }
        Copy-Relative $sourceSbom (Join-Path $notices 'qt-sbom') $file
    }

    $editionReport=Join-Path $work "compiled-edition-$Mask.json"
    $arguments=@{
        FilePath=(Join-Path $payload $exe);WorkingDirectory=$payload;WindowStyle='Hidden';Wait=$true;PassThru=$true
        ArgumentList=('--edition-info "{0}"' -f $editionReport)
    }
    $infoProcess=Start-Process @arguments
    if($infoProcess.ExitCode -ne 0){throw "Cannot read compiled edition $Mask ($($infoProcess.ExitCode))."}
    $compiled=Get-Content -LiteralPath $editionReport -Raw | ConvertFrom-Json -AsHashtable
    Assert-EditionInfo $compiled $Mask
    $compiled.files=Get-PayloadHashes $payload
    # Inno uses this record to preserve the previous selection and to check
    # ownership before removal. The application enables only compiled modules.
    $record=@('[installation]', 'schema=1', "edition=$Edition", "version=$Version",
        "mask=$Mask", "components=$($compiled.modules -join ',')", '[files]')
    foreach($path in $compiled.files.Keys){$record+="$path=$($compiled.files[$path])"}
    $target=Join-Path $payload $inventory
    $record | Set-Content -LiteralPath $target -Encoding Unicode
    $compiled.files[$inventory]=Digest $target
    $script:variants["$Mask"]=$compiled
}

function Get-PayloadHashes([string]$Directory) {
    $result=[ordered]@{}
    foreach($item in Get-ChildItem -LiteralPath $Directory -Recurse -Force | Sort-Object FullName){
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw "Unexpected link in $Directory."}
        if($item.PSIsContainer){continue}
        $name=[IO.Path]::GetRelativePath($Directory,$item.FullName).Replace('\','/')
        if($name -cne $exe -and ($name -notmatch '^[A-Za-z0-9_. /+-]+$' -or $name.Contains('..'))){
            throw "Unexpected installer path: $name"
        }
        $result[$name]=Digest $item.FullName
    }
    return $result
}

function Assert-Variant([int]$Mask,$Variant){
    $payload=Get-Payload $Mask
    Assert-EditionInfo $Variant $Mask
    $files=Get-PayloadHashes $payload
    if($files.Count -ne $Variant.files.Count){throw "File list changed for variant $Mask."}
    foreach($name in $files.Keys){
        if($Variant.files[$name] -cne $files[$name]){throw "Staged desktop fingerprint mismatch: $name"}
    }
    $required=@($exe,$inventory,'licenses/Third-Party-Notices.txt','licenses/LGPL-3.0-only.txt',
                'platforms/qwindows.dll','VCRUNTIME140.dll','Qt6Widgets.dll')
    foreach($module in Get-QtNotices $Mask){$required+="licenses/qt-sbom/$module-6.11.1.spdx"}
    if($Mask -band 1){
        Assert-DepthRuntime $payload
        $required+=@('CxwlDepthSdk.dll','Qt6Multimedia.dll','licenses/COPYING.LGPLv2.1')+$depthPin.Decoders+$depthPin.Usb.Runtime
    } elseif($files.Keys -match '^(cxwl-depth-sdk/|CxwlDepthSdk\.dll|CxwlDepthUsb|Qt6Multimedia|multimedia/|av(codec|util|format)-|sw(scale|resample)-|licenses/(COPYING|qt-sbom/qtmultimedia))'){
        throw "Unexpected depth runtime for $Mask."
    }
    foreach($name in 'Tactile','Glove'){
        $root="cxwl-$($name.ToLowerInvariant())-sdk"
        $dll=if($name -eq 'Glove'){"$root/CxwlGlove.dll"}else{'CxwlTactile.dll'}
        if($Mask -band $touchBits[$name]){
            if($files[$dll] -cne $touchPin[$name].DllSha256 -or
               $files["$root/Third-Party-Notices.txt"] -cne $touchPin[$name].NoticeSha256){
                throw "Unverified SDK runtime or license: $name"
            }
        } elseif(($files.Keys -match "^($root/|Cxwl$name\.dll)") -or (Test-Path -LiteralPath (Join-Path $payload $root))){
            throw "Unexpected $name runtime for $Mask."
        }
    }
    if($Mask -band 2){$required+='Qt6SerialPort.dll'}
    elseif($files.Keys -match '^(Qt6SerialPort|licenses/qt-sbom/qtserialport)'){throw "Unexpected serial port dependency for $Mask."}
    foreach($name in $required){if(!$files[$name]){throw "Missing $name from $Mask."}}
    # The research model is prepared locally with tools/depthpro2/build.ps1.
    $legacyInference = Get-ChildItem -LiteralPath $payload -Directory -Recurse | Where-Object { $_.Name -match '^(UniDepthRuntime.*|DepthPro2Runtime|host-assist)$' }
    if ($legacyInference) { throw 'Build the installer from a fresh payload without local inference assets.' }
    $unexpected=Get-ChildItem -LiteralPath $payload -File -Recurse | Where-Object {
        $_.Name -match '^(README|AGENTS)(\..*)?$|^(PackModelCopy|DctsInferenceWorker|DctsDepthPro2Worker|RvControlWorker|adb)\.exe$|^libssh2\.dll$|model_key_material' -or
        $_.Name -match '^(onnxruntime_providers_cuda|cudnn.*|cublas.*|cufft.*|nvrtc.*|zlibwapi|RvAssistTensorRtRtx)\.(dll|exe)$' -or
        $_.Name -match '^(DctsDepthPro2Runtime|nvinfer.*|cudart64_.*)\.dll$' -or
        $_.Name -in 'CxwlDepthHost.dll','CxwlHostWorker.exe' -or
        $_.Extension -match '^\.(onnx|ovm|rknn|pt|pth|engine|safetensors|dctsm|cxm|pdb|ilk|lib|exp|vcxproj)$' -or
        $_.Name -match '^python(w|3[0-9.]*)?\.(exe|dll|zip|_pth)$' -or $_.Extension -in '.pyd','.pyc' -or
        $_.Extension -eq '.py'
    }
    $retired=@(Get-ChildItem -LiteralPath $payload -Directory -Recurse | Where-Object { $_.Name -in 'rv_control','platform-tools','vlc','TouchGloveRuntime' })
    if($retired){throw 'An obsolete SSH, ADB or RTSP runtime was staged.'}
    if($unexpected){throw "Unexpected payload content: $($unexpected.FullName -join ', ')"}
}

# Inno evaluates Check functions before component selection when computing
# required space. Use its native component expressions for file admission and
# size estimates. The rollback list evaluates the same mask set at install time.
function Get-ComponentCondition([string]$Masks){
    if($Masks.Length -eq $full){return 'core'}
    $bits=@(1,2,4 | Where-Object {$_ -le $full})
    foreach($bit in $bits){
        $members=(1..$full | Where-Object {$_ -band $bit}) -join ''
        if($Masks -ceq $members){return (Get-Selection $bit)}
    }
    $choices=foreach($value in $Masks.ToCharArray()){
        $mask=[int][string]$value
        $terms=foreach($bit in $bits){
            $name=Get-Selection $bit
            if($mask -band $bit){$name}else{"not $name"}
        }
        '('+($terms -join ' and ')+')'
    }
    return ($choices -join ' or ')
}

# Share identical paths across variants. The executable and the inventory are
# the only allowed per-selection differences at the same relative path.
function Write-InstallerLists {
    $entries=[ordered]@{}
    $dirs=@{}
    foreach($mask in 1..$full){
        $files=$variants["$mask"].files
        foreach($path in $files.Keys){
            $hash=$files[$path]
            $key=if($path -in $exe,$inventory){"$path#$mask"}else{$path}
            if(!$entries[$key]){
                $entries[$key]=@{source=(Join-Path (Get-Payload $mask) $path);name=$path;hash=$hash;masks=''}
            } elseif($entries[$key].hash -cne $hash){throw "Shared runtime file conflict: $path"}
            $entries[$key].masks+="$mask"
        }
    }
    $lines=@('[Files]')
    $checks=@('procedure DefinePayload;','begin')
    foreach($item in $entries.Values){
        $folder=Split-Path $item.name -Parent
        $dest='{app}'
        if($folder){
            $dest+='\'+$folder
            while($folder){$dirs[$folder]=$true;$folder=Split-Path -Path $folder -Parent}
        }
        $condition="Selected('$($item.masks)')"
        $components=Get-ComponentCondition $item.masks
        $lines+='Source: "{0}"; DestDir: "{1}"; Flags: ignoreversion; Components: {2}' -f $item.source,$dest,$components
        $track="Track('$($item.name)', $condition, '$($item.hash)');"
        if($item.name -in $exe,$inventory){$track="if $condition then $track"}
        $checks+="  $track"
    }
    $checks+='end;'
    $lines+='[UninstallDelete]'
    foreach($dir in $dirs.Keys | Sort-Object -Descending){$lines+='Type: dirifempty; Name: "{app}\'+$dir+'"'}
    $lines | Set-Content -LiteralPath (Join-Path $work 'files.iss') -Encoding utf8BOM
    $checks | Set-Content -LiteralPath (Join-Path $work 'inventory.iss') -Encoding utf8BOM
}

if($UseStagedPayload){
    $receipt=Get-Content -LiteralPath $desktopReceipt -Raw | ConvertFrom-Json -AsHashtable
    $source=Get-SourceSnapshot
    if(!$receipt.source -or $receipt.source.commit -cne $source.commit -or
        $receipt.source.fingerprint -cne $source.fingerprint -or !$source.fingerprint -or
        $receipt.installer_version -cne $Version -or $receipt.edition -cne $Edition -or $receipt.variants.Count -ne $full){
        throw 'The staged desktop was built from different sources or for another installer. Stage it again.'
    }
    $variants=$receipt.variants
    foreach($mask in 1..$full){Assert-Variant $mask $variants["$mask"]}
} else {
    foreach($mask in 1..$full){
        if(Test-Path -LiteralPath (Get-Payload $mask)){throw 'A payload already exists. Choose a fresh build directory.'}
    }
    $toolchain=Resolve-Vs2022Toolchain -MSBuild $MSBuild -RequireMSBuild -RequireRedist
    $qt=Resolve-Qt611Root -QtRoot $QtRoot -MSBuild $toolchain.MSBuild
    Invoke-Native (Join-Path $qt 'bin/lrelease.exe') @(
        (Join-Path $project 'translations/hand_zh_CN.ts'),'-qm',(Join-Path $project 'translations/hand_zh_CN.qm'))
    $source=Get-SourceSnapshot
    $variants=[ordered]@{}
    foreach($mask in $full..1){
        Write-Host "Preparing $Edition / $mask"
        Stage-Desktop $mask
        Assert-Variant $mask $variants["$mask"]
    }
    if((Get-SourceSnapshot).fingerprint -cne $source.fingerprint){throw 'The application sources changed during staging.'}
    # Keep the full desktop fields at the top level for the clean VM smoke test.
    $receipt=@{}+$variants["$full"]
    $receipt.source=$source
    $receipt.installer_version=$Version
    $receipt.variants=$variants
    Write-Json $desktopReceipt $receipt
}
Write-InstallerLists
if($StageOnly){return}
if(-not $Iscc -or -not $ChineseMessages){throw 'Provide -Iscc and -ChineseMessages for installer compilation.'}
$icon=(Resolve-Path -LiteralPath (Join-Path $project 'assets/cx.ico')).Path
function Compile-Installer([bool]$TestOnly){
    $dir=if($TestOnly){'test-setup'}else{'delivery'}
    $out=Join-Path $work $dir
    New-Item -ItemType Directory -Force $out | Out-Null
    $params=@("/DVersion=$Version","/DEdition=$Edition","/DOutput=$out","/DSourceLists=$work","/DIconPath=$icon",
        "/DChineseMessages=$((Resolve-Path -LiteralPath $ChineseMessages).Path)")
    if($TestOnly){$params+='/DValidation=1'}
    $params+=(Join-Path $PSScriptRoot 'Dcts.iss')
    Invoke-Native (Resolve-Path -LiteralPath $Iscc).Path $params
    $name=if($TestOnly){'validate-modules.exe'}else{"触想工作台-$editionLabel-v$Version-x64.exe"}
    $installer=Join-Path $out $name
    "$(Digest $installer) *$name" | Set-Content -LiteralPath "$installer.sha256" -Encoding utf8NoBOM
    Get-Item -LiteralPath $installer
}
Compile-Installer $false
if($WithValidationInstaller){Compile-Installer $true}
