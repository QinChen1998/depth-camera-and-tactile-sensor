# Offline Normal-edition research only. Never change Fusion640Runtime or the PyTorch runtime manifest.
param(
    [Parameter(Mandatory=$true)][string]$Engines,
    [Parameter(Mandatory=$true)][string]$TensorRtSdk,
    [Parameter(Mandatory=$true)][string]$TensorRtLibraries,
    [Parameter(Mandatory=$true)][string]$CudaRoot,
    [Parameter(Mandatory=$true)][string]$CudaCrtInclude,
    [switch]$Near,
    [string]$Reports='',
    [string]$RelativeLarge='',
    [string]$RelativeSmall='',
    [string]$QtRoot='',
    [string]$MSBuild=''
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$root=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. (Join-Path $root 'tools/resolve_vs2022_toolchain.ps1')
$MSBuild=(Resolve-Vs2022Toolchain -MSBuild $MSBuild -RequireMSBuild).MSBuild
$QtRoot=Resolve-Qt611Root -QtRoot $QtRoot -MSBuild $MSBuild
$target=Join-Path $root $(if ($Near) {'DepthorRuntime/trt-near'} else {'DepthorRuntime/trt'})
if (!$Reports) {$Reports=$Engines}
$contract=Get-Content -LiteralPath "$root/sensors/Fusion640.h" -Raw
$cards=[ordered]@{}
$inputs=[ordered]@{}
$keys=if ($Near) { 'SNearInv','LNearInv' } else { 'S','L','SInv','LInv' }
foreach ($key in $keys) {
    $extra=$key.EndsWith('Inv')
    $directory=if ($key -eq 'LInv') {$RelativeLarge} elseif ($key -eq 'SInv') {$RelativeSmall} else {$Reports}
    if ($Near -and $key.StartsWith('S') -and $RelativeSmall) {$directory=$RelativeSmall}
    if ($Near -and $key.StartsWith('L') -and $RelativeLarge) {$directory=$RelativeLarge}
    if (!$directory) {continue}
    $card=Get-Content -LiteralPath "$directory/$key.json" -Raw | ConvertFrom-Json
    $file="Depthor$key.engine"
    $plan=if ($extra) {Join-Path $directory "$key.engine"} else {Join-Path $Engines "$key.engine"}
    if ($Near) {
        # Pin the update to the same size, plan and ONNX graph in the C++ engine record.
        $expected='"'+[regex]::Escape($file)+'",\s*"'+$card.engine+'",\s*"'+$card.graph+'",[^}]*"'+$card.update_sha256+'"(?:,3e-5)?\s*}'
        if ($key -eq 'SNearInv' -and $card.kernel_min_mass -ne 3e-5) {
            throw 'Expected the stabilized Small near model.'
        }
        if ($card.variant -cne 'depthor_near_v1' -or $card.update_sha256 -cnotmatch '^[0-9a-f]{64}$' -or
            $card.updated_parameters -le 0 -or $contract -cnotmatch $expected) {
            throw "Unqualified DEPTHOR near update: $key"
        }
    }
    if ($extra -and (!$card.relative -or $card.shapes.relative_inv -join ',' -ne '1,1,640,480' -or
        @($card.frames | Where-Object { $null -eq $_.relative_inv_max -or $_.relative_inv_max -ge .001 }).Count)) {
        throw "Unqualified relative inverse depth: $key"
    }
    if ($card.size -cne $key.Substring(0,1) -or $card.gpu -ne 'NVIDIA GeForce RTX 3080 Ti' -or $card.trt -ne '10.16.1.11' -or
        $card.precision -ne 'fp32' -or $card.tf32 -ne $false -or $card.frames.Count -lt 4 -or
        $null -eq $card.mean_m -or $card.mean_m -ge 1e-5 -or $null -eq $card.max_m -or $card.max_m -ge 0.005 -or
        $card.mask_flips -gt $card.frames.Count -or $card.engine -notmatch '^[0-9a-f]{64}$' -or
        $contract -notmatch ('"' + [regex]::Escape($file) + '",\s*"' + $card.engine + '",\s*"' + $card.graph + '"') -or
        !$contract.Contains($card.checkpoint) -or !$contract.Contains($card.backbone) -or
        (Get-FileHash -LiteralPath $plan).Hash -ne $card.engine -or
        (Get-FileHash -LiteralPath "$directory/$key.onnx").Hash -ne $card.graph) {
        throw "Unqualified DEPTHOR $key plan. Review FP32 numerical equivalence and pin the verified graph and plan first."
    }
    $inputs[$file]=$plan
    $cards[$key]=$card
}
& $MSBuild "$root/tools/fusion640/Fusion640Worker.vcxproj" /t:Build /p:Configuration=Release /p:Platform=x64 "/p:Fusion640QtRoot=$QtRoot" "/p:Fusion640TrtSdk=$TensorRtSdk" "/p:Fusion640CudaRoot=$CudaRoot" "/p:Fusion640CudaCrtInclude=$CudaCrtInclude" /nologo /v:minimal
if ($LASTEXITCODE) {throw "Native DEPTHOR worker build failed"}
$inputs['DctsFusion640Worker.exe']="$root/x64/fusion640_worker/DctsFusion640Worker.exe"
$inputs['Qt6Core.dll']="$QtRoot/bin/Qt6Core.dll"
$inputs['cudart64_12.dll']="$CudaRoot/bin/cudart64_12.dll"
$inputs['nvinfer_10.dll']="$TensorRtLibraries/nvinfer_10.dll"
$inputs['nvinfer_plugin_10.dll']="$TensorRtLibraries/nvinfer_plugin_10.dll"
$files=[ordered]@{}
foreach ($name in $inputs.Keys) { $files[$name]=(Get-FileHash -LiteralPath $inputs[$name]).Hash.ToLowerInvariant() }
$null=New-Item -ItemType Directory -Path $target -Force
foreach ($name in $inputs.Keys) {
    $dest=Join-Path $target $name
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
[IO.File]::WriteAllText((Join-Path $target 'runtime.json'),($manifest | ConvertTo-Json -Depth 10),[Text.UTF8Encoding]::new($false))
Write-Output "DEPTHOR local GPU runtime ready: $target"
