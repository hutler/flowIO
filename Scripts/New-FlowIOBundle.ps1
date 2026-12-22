# Run in PowerShell 7 from the source checkout. Does not publish to any remote.
param(
    [Parameter(Mandatory)][string]$EngineRoot,
    [string]$PluginPackage,
    [string]$OutputDirectory
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$engine = Join-Path (Resolve-Path $EngineRoot) 'Engine'
$info = Get-Content -Raw -LiteralPath "$engine/Build/Build.version" | ConvertFrom-Json
$branch = "$($info.MajorVersion).$($info.MinorVersion)"
$version = "$branch.$($info.PatchVersion)"
$src = Join-Path $root 'Plugins/FlowIO'
$descriptor = Get-Content -LiteralPath "$src/FlowIO.uplugin" -Raw | ConvertFrom-Json
$name = "FlowIO-$($descriptor.VersionName)-UE$version-Win64"
if (!$OutputDirectory) { $OutputDirectory = Join-Path $root "Saved/Releases/$($descriptor.VersionName)" }
$dest = (New-Item -ItemType Directory -Force -Path $OutputDirectory).FullName
$zip = Join-Path $dest "$name.zip"
if (Test-Path -LiteralPath $zip) { throw "Archive already exists: $zip" }
$work = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ('FlowIO-Bundle-'+[guid]::NewGuid().ToString('N')))
Write-Output "Staging $work"
if (!$PluginPackage) {
    $PluginPackage = Join-Path $work 'BuildPlugin'
    & "$engine/Build/BatchFiles/RunUAT.bat" BuildPlugin "-Plugin=$src/FlowIO.uplugin" "-Package=$PluginPackage" -TargetPlatforms=Win64 -Rocket -NoP4 -UTF8Output -WaitForUATMutex
    if ($LASTEXITCODE) { throw 'BuildPlugin failed' }
}
$pkg = (Resolve-Path -LiteralPath $PluginPackage).Path
$built = Get-Content -LiteralPath "$pkg/FlowIO.uplugin" -Raw | ConvertFrom-Json
if (!$built.Installed -or $built.VersionName -ne $descriptor.VersionName -or $built.EngineVersion -notlike "$branch.*") {
    throw 'Plugin build does not match the requested engine or version'
}
foreach ($item in Get-ChildItem "$src/Source","$src/Resources","$src/ThirdParty","$src/LICENSE" -Recurse -File) {
    $relative = [IO.Path]::GetRelativePath($src,$item.FullName)
    if ((Get-FileHash -LiteralPath $item.FullName).Hash -ne (Get-FileHash -LiteralPath "$pkg/$relative").Hash) {
        throw "Stale plugin file: $relative"
    }
}
foreach ($file in 'Binaries/Win64/UnrealEditor-FlowIO.dll','Binaries/Win64/UnrealEditor-FlowIOEditor.dll',
    'Binaries/Win64/UnrealEditor.modules','LICENSE','ThirdParty/FlowGraph/LICENSE.txt',
    'Intermediate/Build/Win64/x64/UnrealGame/Development/FlowIO/FlowIO.precompiled',
    'Intermediate/Build/Win64/x64/UnrealGame/Shipping/FlowIO/FlowIO.precompiled') {
    if (!(Test-Path -LiteralPath "$pkg/$file" -PathType Leaf)) { throw "Missing $file" }
}
$stage = Join-Path $work 'Bundle'
New-Item -ItemType Directory -Path "$stage/Plugins","$stage/Content" | Out-Null
Copy-Item -LiteralPath $pkg -Destination "$stage/Plugins/FlowIO" -Recurse
foreach ($path in 'Source','Scripts','docs','Config','Content/FlowIOExamples','Content/__ExternalActors__','README.md','CHANGELOG.md','LICENSE') {
    Copy-Item -LiteralPath "$root/$path" -Destination "$stage/$path" -Recurse
}
$project = Get-Content -Raw -LiteralPath "$root/FlowIOHost.uproject" | ConvertFrom-Json
$project.EngineAssociation = $branch
$project | ConvertTo-Json -Depth 20 | Set-Content -Encoding utf8 -LiteralPath "$stage/FlowIOHost.uproject"
$manifest = [ordered]@{}
foreach ($item in Get-ChildItem -LiteralPath $stage -Recurse -File -Force | Sort-Object FullName) {
    $key = [IO.Path]::GetRelativePath($stage,$item.FullName).Replace('\','/')
    $manifest[$key] = (Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
}
$manifest.GetEnumerator() | ForEach-Object { "$($_.Value)  $($_.Key)" } | Set-Content "$stage/MANIFEST.sha256" -Encoding utf8
& "$PSScriptRoot/VerifyInstall.ps1" -EngineRoot $EngineRoot -ProjectRoot $stage
$manifest['MANIFEST.sha256'] = (Get-FileHash -LiteralPath "$stage/MANIFEST.sha256").Hash
[IO.Compression.ZipFile]::CreateFromDirectory($stage,$zip,[IO.Compression.CompressionLevel]::Fastest,$false)
$archive = [IO.Compression.ZipFile]::OpenRead($zip)
try {
    foreach ($entry in $archive.Entries) {
        if (!$entry.Name) {continue}
        $stream = $entry.Open()
        try {
            if (!$manifest.Contains($entry.FullName) -or (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash -ne $manifest[$entry.FullName]) {
                throw "Unexpected or damaged entry: $($entry.FullName)"
            }
            $manifest.Remove($entry.FullName)
        } finally { $stream.Dispose() }
    }
    if ($manifest.Count) { throw "Missing entries: $($manifest.Keys -join ', ')" }
} finally { $archive.Dispose() }
Copy-Item -LiteralPath "$stage/MANIFEST.sha256" -Destination "$dest/$name.files.sha256"
"$((Get-FileHash -LiteralPath $zip).Hash.ToLowerInvariant())  $name.zip" | Set-Content "$zip.sha256" -Encoding ascii
Write-Output "Verified $zip"
# The temporary directory belongs to this invocation. Keep failed stages for diagnosis.
$resolved = (Resolve-Path -LiteralPath $work.FullName).Path
if ($resolved -eq $work.FullName -and (Split-Path $resolved -Parent) -eq (Resolve-Path $env:TEMP).Path -and
    $work.Name -match '^FlowIO-Bundle-[0-9a-f]{32}$' -and !(Get-ChildItem $resolved -Attributes ReparsePoint -Recurse)) {
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
