param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [ValidatePattern('^[A-Za-z0-9_-]+$')][string]$RunName='',
    [string]$LegacyInstaller='',
    [switch]$SmokeOnly
)
$ErrorActionPreference='Stop'
$work=(Resolve-Path -LiteralPath $BuildDirectory).Path
$suffix=if($RunName){"-$RunName"}else{''}
$inputFolder=Join-Path $work "sandbox-input$suffix"
$results=Join-Path $work "sandbox-results$suffix"
if((Test-Path -LiteralPath $inputFolder) -or (Test-Path -LiteralPath $results)){
    throw 'Sandbox evidence directories already exist. Preserve them before generating a new run.'
}
$receipt=Join-Path $work 'desktop-imaging.json'
$edition=(Get-Content -LiteralPath $receipt -Raw | ConvertFrom-Json).edition
if($edition -cnotin 'Normal','Customer'){throw 'Expected a staged Normal or Customer desktop.'}
$label=if($edition -eq 'Customer'){'客户版'}else{'内测版'}
$installer=@(Get-ChildItem -LiteralPath (Join-Path $work 'delivery') -Filter "触想工作台-$label-v*-x64.exe" -File)
if($installer.Count -ne 1){throw 'Expected a single setup EXE.'}
if($LegacyInstaller){
    $legacy=Get-Item -LiteralPath $LegacyInstaller
    if($legacy.Name -cne "触想工作台-$label-v1.2.1-x64.exe"){throw 'Expected a 1.2.1 installer for the same edition.'}
    $legacyHash=(Get-Content -LiteralPath ($legacy.FullName+'.sha256') -First 1).Split(' ')[0]
    if($legacyHash -ne (Get-FileHash -LiteralPath $legacy.FullName).Hash){throw 'Legacy setup SHA256 mismatch.'}
}
New-Item -ItemType Directory -Path $inputFolder,$results | Out-Null
if($LegacyInstaller){
    Copy-Item -LiteralPath $legacy.FullName -Destination (Join-Path $inputFolder 'legacy.exe')
    $legacyHash | Set-Content -Encoding Ascii -LiteralPath (Join-Path $inputFolder 'legacy.exe.sha256')
}
Copy-Item -LiteralPath $installer[0].FullName -Destination $inputFolder
Copy-Item -LiteralPath ($installer[0].FullName+'.sha256') -Destination $inputFolder
Copy-Item -LiteralPath $receipt -Destination $inputFolder
# The clean VM runs Windows PowerShell 5.1: preserve Chinese paths with a BOM.
[IO.File]::WriteAllText((Join-Path $inputFolder 'sandbox-test.ps1'),
    [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'sandbox-test.ps1')),
    [Text.UTF8Encoding]::new($true))
$inputFolder=[Security.SecurityElement]::Escape($inputFolder)
$results=[Security.SecurityElement]::Escape($results)
$testArguments=" -Edition $edition"
if($SmokeOnly){$testArguments+=' -SmokeOnly'}
@"
<Configuration>
  <MemoryInMB>8192</MemoryInMB>
  <vGPU>Disable</vGPU>
  <Networking>Disable</Networking>
  <ClipboardRedirection>Disable</ClipboardRedirection>
  <MappedFolders>
    <MappedFolder><HostFolder>$inputFolder</HostFolder><SandboxFolder>C:\DctsInstaller</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$results</HostFolder><SandboxFolder>C:\DctsResults</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder>
  </MappedFolders>
  <LogonCommand><Command>powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\DctsInstaller\sandbox-test.ps1$testArguments</Command></LogonCommand>
</Configuration>
"@ | Set-Content -LiteralPath (Join-Path $work "DctsCleanInstall$suffix.wsb") -Encoding utf8
