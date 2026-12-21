param(
    [Parameter(Mandatory)][string]$EngineRoot,
    [switch]$SkipBuild,
    [switch]$EditorOnly,
    [switch]$Capture
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$project = Join-Path $root 'FlowIOHost.uproject'
$engine = Join-Path (Resolve-Path $EngineRoot) 'Engine'
if (!$SkipBuild) {
    $targets = @('FlowIOHostEditor')
    if (!$EditorOnly) { $targets += 'FlowIOHost' }
    foreach ($targetName in $targets) {
        & "$engine\Build\BatchFiles\Build.bat" $targetName Win64 Development "-Project=$project" -WaitMutex -NoHotReloadFromIDE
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
$argsList = @(
    ('"' + $project + '"'), '-unattended', '-nosplash', '-nop4',
    '-nosound', '-NoLiveCoding', $cache, '-FlowIOCheckUndo',
    '"-ExecCmds=Automation RunTests FlowIO."',
    '"-TestExit=Automation Test Queue Empty"', ('"-ReportExportPath=' + $report + '"')
)
if ($Capture) {
    $argsList += @('-RenderOffscreen', '-dx11', '-FlowIOCapture')
    Write-Output "Screenshots $root\Saved\FlowIOCaptures"
} else {
    $argsList += '-NullRHI'
}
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
