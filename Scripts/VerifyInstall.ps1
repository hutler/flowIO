# Run against a freshly extracted Win64 bundle before UE generates or rebuilds files.
param(
    [Parameter(Mandatory)][string]$EngineRoot,
    [string]$ProjectRoot = (Split-Path $PSScriptRoot -Parent)
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $ProjectRoot).Path
$engine = Join-Path (Resolve-Path -LiteralPath $EngineRoot) 'Engine'
$manifest = Join-Path $root 'MANIFEST.sha256'
if (!(Test-Path -LiteralPath $manifest -PathType Leaf)) { throw 'Expected a fresh FlowIO bundle with MANIFEST.sha256' }
$expected = @{}
foreach ($line in Get-Content -LiteralPath $manifest -Encoding utf8) {
    if ($line -notmatch '^([0-9a-f]{64})  (.+)$') { throw "Invalid manifest row: $line" }
    $name = $Matches[2]
    if ($expected.ContainsKey($name)) { throw "Duplicate entry: $name" }
    $expected[$name] = $Matches[1]
}
$count = $expected.Count
# Enumerate the actual tree. Never use a manifest path to open a file.
foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -Force -File) {
    if ($file.FullName -eq $manifest) { continue }
    $name = [IO.Path]::GetRelativePath($root, $file.FullName).Replace('\','/')
    if (!$expected.ContainsKey($name)) { throw "Unexpected file in clean install: $name" }
    if ((Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash -ne $expected[$name]) {
        throw "Changed file: $name"
    }
    $expected.Remove($name)
}
if ($expected.Count) { throw "Missing files: $($expected.Keys -join ', ')" }
$project = Get-Content -LiteralPath "$root/FlowIOHost.uproject" -Raw | ConvertFrom-Json
$plugin = "$root/Plugins/FlowIO"
$info = Get-Content -LiteralPath "$plugin/FlowIO.uplugin" -Raw | ConvertFrom-Json
$ue = Get-Content -LiteralPath "$engine/Build/Build.version" -Raw | ConvertFrom-Json
$branch = "$($ue.MajorVersion).$($ue.MinorVersion)"
if (!$info.Installed -or $project.EngineAssociation -ne $branch -or $info.EngineVersion -notlike "$branch.*") {
    throw "Project or plugin version mismatch for UE $branch"
}
$build = Get-Content -LiteralPath "$engine/Binaries/Win64/UnrealEditor.modules" -Raw | ConvertFrom-Json
$modules = Get-Content -LiteralPath "$plugin/Binaries/Win64/UnrealEditor.modules" -Raw | ConvertFrom-Json
if (!$build.BuildId -or $modules.BuildId -ne $build.BuildId) { throw 'UnrealEditor and plugin BuildId mismatch' }
foreach ($module in 'FlowIO','FlowIOEditor') {
    $dll = "UnrealEditor-$module.dll"
    if ($modules.Modules.$module -ne $dll -or !(Test-Path -LiteralPath "$plugin/Binaries/Win64/$dll" -PathType Leaf)) {
        throw "Missing editor module: $module"
    }
}
foreach ($config in 'Development','Shipping') {
    $dir = "$plugin/Intermediate/Build/Win64/x64/UnrealGame/$config/FlowIO"
    $objects = (Get-Content -LiteralPath "$dir/FlowIO.precompiled" -Raw | ConvertFrom-Json).OutputFiles
    if (!$objects.Count) { throw "Empty precompiled module: $config" }
    foreach ($object in $objects) {
        if ([IO.Path]::GetFileName($object) -ne $object -or !(Test-Path -LiteralPath "$dir/$object" -PathType Leaf)) {
            throw "Missing precompiled object: $config/$object"
        }
    }
}
Write-Output "FlowIO $($info.VersionName) / UE $branch.$($ue.PatchVersion) Win64 PASS ($count files, BuildId $($build.BuildId))"
