param(
    [Parameter(Mandatory)][string]$EngineRoot,
    [switch]$Shipping,
    [switch]$SkipPackage
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$project = Join-Path $root 'FlowIOHost.uproject'
$engine = Join-Path (Resolve-Path $EngineRoot) 'Engine'
$config = if ($Shipping) { 'Shipping' } else { 'Development' }
$cache = if ((Get-Content "$engine\Build\Build.version" -Raw | ConvertFrom-Json).MinorVersion -ge 9) {
    '-DDC=(InstalledEnginePak,Local(Path=%GAMEDIR%DerivedDataCache))'
} else { '-DDC=InstalledNoZenLocalFallback' }
if (!$SkipPackage) {
    & "$engine\Build\BatchFiles\RunUAT.bat" BuildCookRun -WaitForUATMutex "-project=$project" -nop4 -platform=Win64 "-clientconfig=$config" -build -cook -stage -pak -iostore -package -map=/Game/FlowIOExamples/Factory+/Game/FlowIOExamples/StreamCampus+/Game/FlowIOExamples/StreamRoom+/Game/FlowIOExamples/Mission_01 -unattended -utf8output "-AdditionalCookerOptions=$cache -SkipZenStore"
    if ($LASTEXITCODE) { throw "Packaging failed with exit code $LASTEXITCODE" }
}
$exe = Join-Path $root 'Saved\StagedBuilds\Windows\FlowIOHost\Binaries\Win64\FlowIOHost.exe'
if ($Shipping) {
    # Never accept a silent zero exit without proof from this run.
    $exe = Join-Path $root 'Saved\StagedBuilds\Windows\FlowIOHost\Binaries\Win64\FlowIOHost-Win64-Shipping.exe'
    foreach ($case in @(
        @{ Flag='-FlowIOAcceptance'; Map='Factory' }
        @{ Flag='-FlowIOStreamTest'; Map='StreamCampus' }
        @{ Flag='-FlowIOMissionTest'; Map='Mission_01' }
    )) {
        $id=[guid]::NewGuid().ToString('N')
        $proof=Join-Path ([IO.Path]::GetTempPath()) "FlowIO-$id.pass"
        if (Test-Path -LiteralPath $proof) { throw "Existing proof $proof" }
        $p=Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -ArgumentList @(
            ('/Game/FlowIOExamples/'+$case.Map),'-NullRHI','-NoSound','-unattended',$case.Flag,"-FlowIOProof=$id"
        )
        if (!$p.WaitForExit(120000)) { $p.Kill(); throw "Shipping timeout $($case.Map)" }
        if ($p.ExitCode -ne 0 -or !(Test-Path -LiteralPath $proof) -or (Get-Content -Raw -LiteralPath $proof) -ne $case.Map) {
            throw "Shipping $($case.Map) missing success proof or failed with $($p.ExitCode)"
        }
        Remove-Item -LiteralPath $proof
        Write-Output "Shipping $($case.Map) PASS"
    }
    return
}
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

$streamLog = Join-Path $root ('Saved\StreamCampus-' + [guid]::NewGuid().ToString('N') + '.log')
$stream = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -ArgumentList @(
    '/Game/FlowIOExamples/StreamCampus', '-NullRHI', '-NoSound', '-unattended',
    '-FlowIOStreamTest', ('"-abslog=' + $streamLog + '"')
)
if (!$stream.WaitForExit(120000)) {
    $stream.Kill()
    throw "Timeout in StreamCampus. See $streamLog"
}
Write-Output "Log $streamLog"
$events = Select-String -LiteralPath $streamLog -Pattern 'FLOWIO_STREAM|FLOWIO_ROOMS'
$events | ForEach-Object { Write-Output $_.Line }
if ($stream.ExitCode -ne 0 -or !($events.Line -match 'FLOWIO_STREAM PASS') -or ($events.Line -match 'FLOWIO_STREAM FAIL')) {
    throw "StreamCampus acceptance failed. See $streamLog"
}

$missionLog = Join-Path $root ('Saved\Mission-' + [guid]::NewGuid().ToString('N') + '.log')
$mission = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -ArgumentList @(
    '/Game/FlowIOExamples/Mission_01','-NullRHI','-NoSound','-unattended',
    '-FlowIOMissionTest', ('"-abslog=' + $missionLog + '"')
)
if (!$mission.WaitForExit(90000)) { $mission.Kill(); throw "Timeout in Mission_01. See $missionLog" }
if ($mission.ExitCode -ne 0 -or !(Select-String -Quiet -LiteralPath $missionLog -Pattern 'FLOWIO_MISSION PASS restored=1 opens=1 state=Complete seconds=2 zone=Exited,Entered')) {
    throw "Mission acceptance failed. See $missionLog"
}
Write-Output 'Mission_01 PASS'
