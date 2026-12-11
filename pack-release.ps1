param(
    [string]$Version = "dev",
    [switch]$VerifyUrls
)

$ErrorActionPreference = "Stop"
$RepoRoot   = "S:\BlackQuest-ondevice"
$BuilderDir = Join-Path $RepoRoot "builder"
$PipelineCs = Join-Path $BuilderDir "Pipeline.cs"
$StageDir   = Join-Path $RepoRoot "release-stage"
$OutZip     = Join-Path $RepoRoot "BlackQuestBuilder-$Version.zip"

# 1. Build Release BlackQuestBuilder.exe
Write-Host "Building BlackQuestBuilder (Release)..." -ForegroundColor Cyan
dotnet build (Join-Path $BuilderDir "BlackQuestBuilder.csproj") -c Release

$ExePath = Get-ChildItem -Path (Join-Path $RepoRoot "out\builder\bin\Release") -Filter "BlackQuestBuilder.exe" -Recurse |
           Select-Object -First 1 -ExpandProperty FullName
if (-not $ExePath) { throw "BlackQuestBuilder.exe not found in builder\bin\Release" }

# 2. Stage release folder with Builder EXE + prebuilt recompiler (tools\bin)
if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $StageDir "tools") | Out-Null

Copy-Item $ExePath -Destination $StageDir
Get-ChildItem -Path (Split-Path $ExePath) -Filter "*.dll" | Copy-Item -Destination $StageDir
Get-ChildItem -Path (Split-Path $ExePath) -Filter "*.config" | Copy-Item -Destination $StageDir

# the recompiler prebuilt with a static C runtime (tools/package.py's out\build\prebuilt-tools), with its licences:
# the Builder then needs no Visual Studio. This repo's first, then S:\BlackQuest's
$StageBin = Join-Path $StageDir "tools\bin"
New-Item -ItemType Directory -Path $StageBin | Out-Null
$RecompBin = @(
    (Join-Path $RepoRoot "tools\bin"),
    (Join-Path $RepoRoot "out\build\prebuilt-tools"),
    "S:\BlackQuest\tools\bin",
    "S:\BlackQuest\out\build\prebuilt-tools"
) | Where-Object { (Test-Path (Join-Path $_ "xbe_recomp.exe")) -and (Test-Path (Join-Path $_ "xbe_symbols.exe")) } |
    Select-Object -First 1
if (-not $RecompBin) { throw "No prebuilt recompiler (xbe_recomp.exe, xbe_symbols.exe) in tools\bin or out\build\prebuilt-tools" }
Write-Host "Recompiler: $RecompBin" -ForegroundColor Cyan
Copy-Item (Join-Path $RecompBin "xbe_recomp.exe"), (Join-Path $RecompBin "xbe_symbols.exe") -Destination $StageBin

$RefRecomp = @((Join-Path $RepoRoot "ref\XboxXBE-Recomp"), "S:\BlackQuest\ref\XboxXBE-Recomp") |
    Where-Object { Test-Path (Join-Path $_ "LICENSE") } | Select-Object -First 1
$Licences = [ordered]@{
    "LICENSE-XboxXBE-Recomp.txt"   = if ($RefRecomp) { Join-Path $RefRecomp "LICENSE" } else { "" }
    "THIRD_PARTY-XboxXBE-Recomp.txt" = if ($RefRecomp) { Join-Path $RefRecomp "THIRD_PARTY.txt" } else { "" }
    "LICENSE-zydis.txt"            = Join-Path $RecompBin "_deps\zydis-src\LICENSE"
    "LICENSE-tomlplusplus.txt"     = Join-Path $RecompBin "_deps\tomlplusplus-src\LICENSE"
}
foreach ($name in $Licences.Keys) {
    $src = $Licences[$name]
    if ($src -and (Test-Path $src)) { Copy-Item $src -Destination (Join-Path $StageBin $name) }
    else { Write-Warning "Licence missing for tools\bin: $name" }
}

# 3. Optional: Verify all hardcoded tool download URLs in Pipeline.cs return HTTP 200
if ($VerifyUrls -and (Test-Path $PipelineCs)) {
    Write-Host "Checking tool URLs in Pipeline.cs..." -ForegroundColor Cyan
    $urls = Select-String -Path $PipelineCs -Pattern 'https://[^"\s]+' -AllMatches |
            ForEach-Object { $_.Matches.Value } | Sort-Object -Unique
    foreach ($u in $urls) {
        try {
            $resp = Invoke-WebRequest -Uri $u -Method Head -MaximumRedirection 5 -TimeoutSec 15 -UseBasicParsing
            Write-Host "  [OK $($resp.StatusCode)] $u" -ForegroundColor Green
        } catch {
            Write-Warning "  [FAIL] $u -> $($_.Exception.Message)"
        }
    }
}

# 4. Create final distributable ZIP
if (Test-Path $OutZip) { Remove-Item $OutZip -Force }
Compress-Archive -Path "$StageDir\*" -DestinationPath $OutZip -CompressionLevel Optimal
Remove-Item $StageDir -Recurse -Force

$SizeMB = [math]::Round((Get-Item $OutZip).Length / 1MB, 2)
Write-Host "`nCreated: $OutZip ($SizeMB MB)" -ForegroundColor Green
