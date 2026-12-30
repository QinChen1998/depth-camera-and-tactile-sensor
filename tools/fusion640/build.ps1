param(
    [Parameter(Mandatory=$true)][string]$Engines,
    [Parameter(Mandatory=$true)][string]$TensorRtSdk,
    [Parameter(Mandatory=$true)][string]$TensorRtLibraries,
    [Parameter(Mandatory=$true)][string]$CudaRoot,
    [Parameter(Mandatory=$true)][string]$CudaCrtInclude,
    [string]$Uni16Engines='',
    [string]$QtRoot='',
    [string]$MSBuild='',
    [string]$OutputDirectory=''
)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. (Join-Path $root 'tools/resolve_vs2022_toolchain.ps1')
$MSBuild=(Resolve-Vs2022Toolchain -MSBuild $MSBuild -RequireMSBuild).MSBuild
$QtRoot=Resolve-Qt611Root -QtRoot $QtRoot -MSBuild $MSBuild
if (!$OutputDirectory) {$OutputDirectory=Join-Path $root 'Fusion640Runtime'}
$contract=Get-Content -LiteralPath "$root/sensors/Fusion640.h" -Raw
$cards=Get-Content -LiteralPath "$Engines/engines.json" -Raw | ConvertFrom-Json
$inputs=[ordered]@{}
foreach ($size in 'S','M','L') {
    $card=$cards.$size
    $file="$size.engine"
    if ($card.gpu -ne 'NVIDIA GeForce RTX 3080 Ti' -or $card.trt -ne '10.16.1.11' -or
        $null -eq $card.fp32_abs_mean -or $card.fp32_abs_mean -gt 0.00001 -or $card.fp32_abs_max -gt 0.001 -or
        $card.engine -notmatch '^[0-9a-f]{64}$' -or !$contract.Contains('"' + $file + '", "' + $card.engine + '"') -or
        !$contract.Contains($card.graph) -or !$contract.Contains($card.checkpoint) -or
        (Get-FileHash -LiteralPath "$Engines/$file").Hash -ne $card.engine) {
        throw "Unexpected local $size plan. Recheck the model and numerical validation before pinning a new engine."
    }
    $inputs[$file]=Join-Path $Engines $file
}
if ($Uni16Engines) {
    foreach ($key in 'Prior','Uplus','H') {
        $card=Get-Content -LiteralPath "$Uni16Engines/$key.json" -Raw | ConvertFrom-Json
        $file="$key.engine"
        if ($card.gpu -ne 'NVIDIA GeForce RTX 3080 Ti' -or $card.trt -ne '10.16.1.11' -or
            ($key -ne 'Prior' -and ($null -eq $card.fp32_abs_mean -or $card.fp32_abs_mean -gt 0.00001 -or
                $null -eq $card.fp32_abs_max -or $card.fp32_abs_max -gt 0.001)) -or
            $card.engine -notmatch '^[0-9a-f]{64}$' -or !$contract.Contains('"' + $file + '", "' + $card.engine + '"') -or
            !$contract.Contains($card.graph) -or !$contract.Contains($card.checkpoint) -or
            (Get-FileHash -LiteralPath "$Uni16Engines/$file").Hash -ne $card.engine) {
            throw "Unexpected Uni16 $key plan. Recheck provenance and validation."
        }
        $inputs[$file]=Join-Path $Uni16Engines $file
        $cards | Add-Member -NotePropertyName $key -NotePropertyValue $card
    }
}
& $MSBuild "$PSScriptRoot/Fusion640Worker.vcxproj" /t:Build /p:Configuration=Release /p:Platform=x64 "/p:Fusion640QtRoot=$QtRoot" "/p:Fusion640TrtSdk=$TensorRtSdk" "/p:Fusion640CudaRoot=$CudaRoot" "/p:Fusion640CudaCrtInclude=$CudaCrtInclude" /nologo /v:minimal
if ($LASTEXITCODE) {throw "Fusion640 worker build failed"}
$inputs['DctsFusion640Worker.exe']="$root/x64/fusion640_worker/DctsFusion640Worker.exe"
$inputs['Qt6Core.dll']="$QtRoot/bin/Qt6Core.dll"
$inputs['cudart64_12.dll']="$CudaRoot/bin/cudart64_12.dll"
$inputs['nvinfer_10.dll']="$TensorRtLibraries/nvinfer_10.dll"
$inputs['nvinfer_plugin_10.dll']="$TensorRtLibraries/nvinfer_plugin_10.dll"
$files=[ordered]@{}
foreach ($name in $inputs.Keys) { $files[$name]=(Get-FileHash -LiteralPath $inputs[$name]).Hash.ToLowerInvariant() }
$null=New-Item -ItemType Directory -Path $OutputDirectory -Force
foreach ($name in $inputs.Keys) {
    $dest=Join-Path $OutputDirectory $name
    if (!(Test-Path -LiteralPath $dest) -or (Get-FileHash -LiteralPath $dest).Hash -ne $files[$name]) {
        Copy-Item -LiteralPath $inputs[$name] -Destination $dest
    }
    if ((Get-FileHash -LiteralPath $dest).Hash -ne $files[$name]) {throw "Copy failed: $name"}
}
$manifest=[ordered]@{
    schema=1
    scope='local research only'
    backend='native-tensorrt-fp32'
    tensorrt_version='10.16.1.11'
    grid='fusion640_sdk_xyz_portrait_v1'
    profiles=$cards
    files=$files
}
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'runtime.json'),($manifest | ConvertTo-Json -Depth 8),[Text.UTF8Encoding]::new($false))
Write-Output "Fusion640 local GPU runtime ready: $OutputDirectory"
