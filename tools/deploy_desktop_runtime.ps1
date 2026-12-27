param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$QtRoot,
    [Parameter(Mandatory)][string]$CrtDirectory
)
$ErrorActionPreference='Stop'
$destination=Split-Path -Parent (Resolve-Path -LiteralPath $Executable).Path

# Both desktop configurations link release Qt and /MD. Use the x64 redist
# selected by the same VS 2022 installation that built the application.
$crt=Get-ChildItem -LiteralPath $CrtDirectory -File -Filter '*.dll'
foreach($name in 'msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll'){
    if($name -notin $crt.Name){throw "Missing x64 VC143 runtime $name in $CrtDirectory"}
}

# A plain PowerShell window has no developer prompt environment. Let Qt find
# the paired DXC redistributables without changing the caller's search path.
$previousSdk=$env:WindowsSdkDir
$sdk=$previousSdk
if(!$sdk){
    $sdk=Get-ItemPropertyValue -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots' -Name KitsRoot10
}
$d3d=Join-Path $sdk 'Redist/D3D/x64'
$dxc=foreach($name in 'dxcompiler.dll','dxil.dll'){
    Get-Item -LiteralPath (Join-Path $d3d $name)
}
try {
    $env:WindowsSdkDir=$sdk.TrimEnd([char[]]'\/')+'\'
    & (Join-Path $QtRoot 'bin/windeployqt.exe') --release --no-translations --no-compiler-runtime $Executable
    if($LASTEXITCODE){throw "windeployqt failed ($LASTEXITCODE) for $Executable"}
} finally {
    $env:WindowsSdkDir=$previousSdk
}

$crt | Copy-Item -Destination $destination -Force
foreach($file in @($crt)+@($dxc)){
    $target=Join-Path $destination $file.Name
    if((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne
       (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash){
        throw "Runtime mismatch in $target"
    }
}
Write-Output "Verified $($crt.Count) VC143 and $($dxc.Count) DXC runtime libraries in $destination"
