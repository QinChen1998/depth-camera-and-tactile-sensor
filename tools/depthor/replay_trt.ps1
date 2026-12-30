# File-only Normal-build comparison. The only workstation app command is the early return in DepthCameraCommands.
param(
    [Parameter(Mandatory=$true)][string[]]$Capture,
    [ValidateSet('Release','Debug')][string]$Configuration='Release',
    [switch]$Near,
    [string]$Python='',
    [string]$OutputDirectory=''
)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$exe=Join-Path $root "x64/$Configuration/触想工作台.exe"
# Do not launch an older build that might ignore an unknown command-line switch.
$binary=[Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($exe))
foreach ($marker in '--depthor-offline-test','DCTS_DEPTHOR_COMPARE','host_depthor_l_edge_16_3m','host_depthor_s_edge_16_3m') {
    if (!$binary.Contains($marker)) {throw 'Build the Normal edition with the DEPTHOR file-only entry point first.'}
}
if ($Near -and (!$binary.Contains('host_depthor_l_near_16_3m') -or !$binary.Contains('host_depthor_s_near_16_3m'))) {
    throw 'Build the Normal edition with both near profiles first.'
}
$binary=$null
if (!$Python) {
    $Python=(Get-Content -Raw -Encoding UTF8 -LiteralPath "$root/DepthorRuntime/runtime.json" | ConvertFrom-Json).python
}
if (!(Test-Path -LiteralPath $Python -PathType Leaf)) {throw 'Specify a Python interpreter with NumPy and Pillow.'}
$Python=(Resolve-Path -LiteralPath $Python).Path
if (!$OutputDirectory) {
    $OutputDirectory=Join-Path $root ('x64/validation/depthor-trt-'+(Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
}
$paths=foreach ($path in $Capture) {
    $folder=(Get-Item -LiteralPath $path)
    if (!$folder.PSIsContainer) {throw 'Expected a capture directory.'}
    foreach ($name in 'native.bin','xyz.f32','uvzi.bin') {
        if (!(Test-Path -LiteralPath (Join-Path $folder.FullName $name) -PathType Leaf)) {
            throw "Cannot replay this capture without the paired ToF inputs. Missing $name."
        }
    }
    $folder.FullName
}
if (!$paths -or @($paths|Select-Object -Unique).Count -ne @($paths).Count) {throw 'Supply distinct capture folders.'}
if (Test-Path -LiteralPath $OutputDirectory) {throw 'Select a fresh output directory.'}
$out=(New-Item -ItemType Directory -Path $OutputDirectory).FullName
$report=Join-Path $out 'report.json'
$opts=@('--depthor-offline-test',('"'+$report+'"'))
foreach ($path in $paths) {$opts+=('"'+$path+'"')}
$envBefore=@{}
try {
    $flags=@{RV_TEST_OFFLINE_ONLY='1';DCTS_LIVE_ENABLE='0';DCTS_FUSION_SAVE_FIXTURES='1';DCTS_DEPTHOR_COMPARE='trt'}
    if ($Near) {$flags.DCTS_DEPTHOR_COMPARE='near'}
    foreach ($name in $flags.Keys) {
        $envBefore[$name]=[Environment]::GetEnvironmentVariable($name,'Process')
        [Environment]::SetEnvironmentVariable($name,$flags[$name],'Process')
    }
    $proc=Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $opts -WindowStyle Hidden -Wait -PassThru -RedirectStandardError (Join-Path $out 'stderr.log')
    if ($proc.ExitCode -ne 0) {throw "File replay failed. Check $report and stderr.log."}
    & $Python -I -B -X utf8 (Join-Path $PSScriptRoot 'compare.py') $out (Join-Path $out 'compare.html')
    if ($LASTEXITCODE) {throw 'Failed to generate the comparison.'}
}
finally {
    foreach ($name in $envBefore.Keys) {[Environment]::SetEnvironmentVariable($name,$envBefore[$name],'Process')}
}
