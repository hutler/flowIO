param(
    [Parameter(Mandatory)][string]$EngineRoot,
    [ValidateSet('Listen','Dedicated','Both')][string]$Mode='Both',
    [int]$Port=0
)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$exe=Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$project=Join-Path $root 'FlowIOHost.uproject'
$folder=Join-Path $root ('Saved\Network-'+[guid]::NewGuid().ToString('N'))
New-Item $folder -ItemType Directory | Out-Null
Write-Output "Logs $folder"
$cache=if ((Get-Content "$EngineRoot\Engine\Build\Build.version" -Raw | ConvertFrom-Json).MinorVersion -ge 9) {
    '-DDC=(InstalledEnginePak,Local(Path=%GAMEDIR%DerivedDataCache))'
} else {'-DDC=InstalledNoZenLocalFallback'}
function Start-FactoryPeer([string]$Role,[string[]]$Options) {
    $log=Join-Path $folder "$kind-$Role.log"
    $arguments=@(('"' + $project + '"')) + $Options + @('-NullRHI','-NoSound','-NoSplash','-NoLiveCoding',
        '-unattended','-nop4','-NoSteam','-NoCrashDialog','-FlowIONetTest',
        '-Multiprocess','-FORCELOGFLUSH','-multihome=127.0.0.1','-ExecCmds="t.MaxFPS 45"',$cache,('"-abslog='+$log+'"'))
    $p=Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -ArgumentList $arguments
    $peers[$Role]=@{ Process=$p; Log=$log }
}
function Wait-FactoryEvent([string]$Role,[string]$Pattern) {
    $deadline=[DateTime]::UtcNow.AddSeconds(100)
    do {
        foreach ($entry in $peers.Values) {
            if ($entry.Process.HasExited -or ((Test-Path $entry.Log) -and (Select-String -Path $entry.Log -Quiet -Pattern 'FLOWIO_NET FAIL|Fatal error:|Assertion failed:|TravelFailure:|NetworkFailure:'))) {
                throw "Failed peer. See $($entry.Log)"
            }
        }
        $log=$peers[$Role].Log
        if (Test-Path $log) {
            $line=Select-String -Path $log -Pattern $Pattern | Select-Object -First 1
            if ($line) { Write-Output "$Role $($line.Line)"; return }
        }
        Start-Sleep -Milliseconds 250
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "Timeout waiting for $Pattern in $log"
}
$kinds=if ($Mode -eq 'Both') {'Listen','Dedicated'} else {$Mode}
foreach ($kind in $kinds) {
    $peers=@{}
    $number=if ($Port) {$Port} else {Get-Random -Minimum 18000 -Maximum 29000}
    $url="127.0.0.1:$number"
    $map='/Game/FlowIOExamples/Factory'
    try {
        if ($kind -eq 'Listen') { Start-FactoryPeer HostGame @("$($map)?listen",'-game',"-port=$number");$expected=2 }
        else { Start-FactoryPeer HostGame @($map,'-server',"-port=$number");$expected=1 }
        Wait-FactoryEvent HostGame "FLOWIO_NET READY mode=$expected .*active=1"
        Start-FactoryPeer Observer @($url,'-game')
        Wait-FactoryEvent Observer 'FLOWIO_NET READY mode=3 .*active=0'
        Start-FactoryPeer Sender @($url,'-game','-FlowIOPress')
        Wait-FactoryEvent Sender 'FLOWIO_NET PRESS'
        Wait-FactoryEvent HostGame "FLOWIO_NET PASS mode=$expected opens=1,1,0 commands=1"
        foreach ($name in 'Observer','Sender') { Wait-FactoryEvent $name 'FLOWIO_NET PASS mode=3 opens=1,1,0 commands=0' }
        Start-FactoryPeer Late @($url,'-game')
        Wait-FactoryEvent Late 'FLOWIO_NET PASS mode=3 opens=1,1,0 commands=0'
        Write-Output "$kind PASS"
    } finally {
        foreach ($entry in $peers.Values) {
            if (!$entry.Process.HasExited) { $entry.Process.Kill(); $entry.Process.WaitForExit() }
            $entry.Process.Dispose()
        }
    }
}
