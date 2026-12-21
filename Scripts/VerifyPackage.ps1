param(
    [Parameter(Mandatory)][string]$EngineRoot,
    [switch]$SkipPackage
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$project = Join-Path $root 'FlowIOHost.uproject'
$engine = Join-Path (Resolve-Path $EngineRoot) 'Engine'
if (!$SkipPackage) {
    & "$engine\Build\BatchFiles\RunUAT.bat" BuildCookRun -WaitForUATMutex "-project=$project" -nop4 -platform=Win64 -clientconfig=Development -build -cook -stage -pak -iostore -package -map=/Game/FlowIOExamples/Factory -unattended -utf8output "-AdditionalCookerOptions=-DDC=InstalledNoZenLocalFallback -SkipZenStore"
    if ($LASTEXITCODE) { throw "Packaging failed with exit code $LASTEXITCODE" }
}
$exe = Join-Path $root 'Saved\StagedBuilds\Windows\FlowIOHost\Binaries\Win64\FlowIOHost.exe'
$log = Join-Path $root ('Saved\Factory-' + [guid]::NewGuid().ToString('N') + '.log')
$process = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -ArgumentList @(
    '-NullRHI', '-NoSound', '-unattended', '-FlowIOAcceptance', ('"-abslog=' + $log + '"')
)
if (!$process.WaitForExit(90000)) {
    $process.Kill()
    throw "Timeout in Factory. See $log"
}
Write-Output "Log $log"
$checks = Select-String -LiteralPath $log -Pattern 'FLOWIO_CHECK|FLOWIO_ACCEPTANCE'
$checks | ForEach-Object { Write-Output $_.Line }
if ($process.ExitCode -ne 0 -or !($checks.Line -match 'FLOWIO_ACCEPTANCE PASS') -or ($checks.Line -match 'FLOWIO_CHECK FAIL')) {
    throw "Factory acceptance failed. See $log"
}
