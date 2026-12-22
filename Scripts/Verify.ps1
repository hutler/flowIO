param(
    [Parameter(Mandatory)][string]$EngineRoot,
    [switch]$SkipBuild,
    [switch]$EditorOnly,
    [switch]$Benchmark,
    [switch]$BenchmarkOnly,
    [switch]$Capture
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$project = Join-Path $root 'FlowIOHost.uproject'
$engine = Join-Path (Resolve-Path $EngineRoot) 'Engine'
if (!$SkipBuild) {
    $targets = @('FlowIOHostEditor')
    if (!$EditorOnly) { $targets += 'FlowIOHost' }
    New-Item -ItemType Directory -Force -Path "$root\Saved" | Out-Null
    foreach ($targetName in $targets) {
        & "$engine\Build\BatchFiles\Build.bat" $targetName Win64 Development "-Project=$project" "-Log=$root\Saved\UBT-$targetName.log" -WaitMutex -NoHotReloadFromIDE
        if ($LASTEXITCODE) { throw "Build failed for $targetName" }
    }
}

$report = Join-Path $root ('Saved\Automation\FlowIO-' + [guid]::NewGuid().ToString('N'))
$version = Get-Content -Raw (Join-Path $engine 'Build\Build.version') | ConvertFrom-Json
$cache = if ($version.MinorVersion -ge 9) {
    '-DDC=(InstalledEnginePak,Local(Path=%GAMEDIR%DerivedDataCache))'
} else {
    '-DDC=InstalledNoZenLocalFallback'
}
$filter = if ($BenchmarkOnly) { 'FlowIO.Performance.Registry' } else { 'FlowIO.' }
$argsList = @(
    ('"' + $project + '"'), '-unattended', '-nosplash', '-nop4',
    '-nosound', '-NoLiveCoding', $cache, '-FlowIOCheckUndo',
    ('"-ExecCmds=Automation RunTests ' + $filter + '"'),
    '"-TestExit=Automation Test Queue Empty"', ('"-ReportExportPath=' + $report + '"')
)
if ($Benchmark -or $BenchmarkOnly) {
    $argsList += '-FlowIOBenchmark'
    Write-Output "Benchmark $root\Saved\FlowIO-Benchmark.csv"
}
if ($Capture) {
    $argsList += @('-RenderOffscreen', '-dx11', '-FlowIOCapture')
    Write-Output "Screenshots $root\Saved\FlowIOCaptures"
} else {
    $argsList += '-NullRHI'
}
$started = [DateTime]::UtcNow
$process = Start-Process -FilePath "$engine\Binaries\Win64\UnrealEditor-Cmd.exe" -ArgumentList $argsList -PassThru -WindowStyle Hidden
if (!$process.WaitForExit(600000)) {
    $process.Kill()
    throw 'Automation timed out after 10 minutes'
}
Write-Output "Report $report"
$index = Join-Path $report 'index.json'
if (!(Test-Path $index)) { throw "No report. See $root\Saved\Logs\FlowIOHost.log" }
$results = Get-Content -Raw -LiteralPath $index | ConvertFrom-Json
$results.tests | Format-Table fullTestPath, state, warnings, errors
if ($process.ExitCode -ne 0 -or $results.failed -or !$results.succeeded -or $results.succeededWithWarnings -or $results.notRun -or $results.inProcess) {
    throw "FlowIO test run failed. See $index"
}
if (!$BenchmarkOnly) {
    $passed = $results.tests | Where-Object state -eq 'Success' | Select-Object -ExpandProperty fullTestPath
    foreach ($case in 'FlowIO.Mission.Assets','FlowIO.Mission.Play','FlowIO.Mission.ListenerPins',
                      'FlowIO.Graph.ControlDataPins','FlowIO.Editor.ServerTrace') {
        if ($case -notin $passed) { throw "Required test missing: $case" }
    }
    if ($Capture) {
        foreach ($name in 'FG_Authority','FG_Mission_01','MissionChain_Start','MissionChain_Trace','MissionChain_Trigger') {
            $png = Get-Item -LiteralPath "$root/Saved/FlowIOCaptures/$name.png"
            if (!$png.Length -or $png.LastWriteTimeUtc -lt $started) { throw "Capture was not refreshed: $name" }
        }
    }
}
if ($Benchmark -or $BenchmarkOnly) {
    $file = Get-Item -LiteralPath "$root/Saved/FlowIO-Benchmark.csv"
    if ($file.LastWriteTimeUtc -lt $started) { throw 'Benchmark CSV was not refreshed' }
    $rows = Import-Csv -LiteralPath $file
    foreach ($n in 100,1000,10000) {
        foreach ($kind in 'lookup','dispatch','wide','chain','trace','mission_event','lines_off','lines_on','schedule','idle_timers') {
            $sample = @($rows | Where-Object { $_.components -eq "$n" -and $_.case -eq $kind })
            if ($sample.Count -ne 1 -or [double]$sample[0].p95_us -lt [double]$sample[0].p50_us) {
                throw "Incomplete benchmark: $n $kind"
            }
        }
    }
}
