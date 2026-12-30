param(
    [string]$Viewer = (Join-Path $PSScriptRoot "..\..\build\win-clang-debug\vk_renderer.exe"),
    [string]$Assets = (Join-Path $PSScriptRoot "..\..\assets\feature_test"),
    [string]$OutDir = (Join-Path $PSScriptRoot "..\..\build\feature_shots"),
    [string[]]$Only = @()
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

function Convert-PpmToPng {
    param([string]$PpmPath, [string]$PngPath)
    $data = [System.IO.File]::ReadAllBytes($PpmPath)
    $nl1 = [Array]::IndexOf($data, [byte]10, 0)
    $nl2 = [Array]::IndexOf($data, [byte]10, $nl1 + 1)
    $nl3 = [Array]::IndexOf($data, [byte]10, $nl2 + 1)
    $magic = [System.Text.Encoding]::ASCII.GetString($data, 0, $nl1)
    if ($magic -ne "P6") { throw "unsupported PPM header in $PpmPath" }
    $dims = [System.Text.Encoding]::ASCII.GetString($data, $nl1 + 1, $nl2 - $nl1 - 1).Trim().Split(" ")
    $width = [int]$dims[0]
    $height = [int]$dims[1]
    $offset = $nl3 + 1
    $bitmap = New-Object System.Drawing.Bitmap(
        $width, $height, [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
    $rect = New-Object System.Drawing.Rectangle(0, 0, $width, $height)
    $lock = $bitmap.LockBits(
        $rect, [System.Drawing.Imaging.ImageLockMode]::WriteOnly,
        [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
    try {
        $stride = $lock.Stride
        $row = New-Object byte[] $stride
        for ($y = 0; $y -lt $height; ++$y) {
            $src = $offset + $y * $width * 3
            for ($x = 0; $x -lt $width; ++$x) {
                $row[$x * 3 + 2] = $data[$src + $x * 3]
                $row[$x * 3 + 1] = $data[$src + $x * 3 + 1]
                $row[$x * 3] = $data[$src + $x * 3 + 2]
            }
            [System.Runtime.InteropServices.Marshal]::Copy($row, 0, [IntPtr]($lock.Scan0.ToInt64() + $y * $stride), $stride)
        }
    } finally {
        $bitmap.UnlockBits($lock)
    }
    $bitmap.Save($PngPath, [System.Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
}

$captures = @(
    @{ Name = "materials";                 Model = "materials.glb";    Args = @() },
    @{ Name = "materials_debug_basecolor"; Model = "materials.glb";    Args = @("--debug-view", "1") },
    @{ Name = "materials_debug_normal";    Model = "materials.glb";    Args = @("--debug-view", "2") },
    @{ Name = "materials_debug_metallic";  Model = "materials.glb";    Args = @("--debug-view", "3") },
    @{ Name = "materials_debug_roughness"; Model = "materials.glb";    Args = @("--debug-view", "4") },
    @{ Name = "geometry";                  Model = "geometry.glb";     Args = @() },
    @{ Name = "lighting";                  Model = "lighting.glb";     Args = @() },
    @{ Name = "lighting_legacy_lights";    Model = "lighting.glb";     Args = @("--no-clustered-lights") },
    @{ Name = "shadows_post";              Model = "shadows_post.glb"; Args = @() },
    @{ Name = "shadows_post_cascades";     Model = "shadows_post.glb"; Args = @("--debug-view", "6") },
    @{ Name = "animation_t0";              Model = "animation.glb";    Args = @("--anim-time", "0") },
    @{ Name = "animation_t1";              Model = "animation.glb";    Args = @("--anim-time", "1") },
    @{ Name = "animation_t2";              Model = "animation.glb";    Args = @("--anim-time", "2") },
    @{ Name = "animation_t3";              Model = "animation.glb";    Args = @("--anim-time", "3") }
)

if (-not (Test-Path -LiteralPath $Viewer)) { throw "viewer not found: $Viewer" }
$viewerPath = (Resolve-Path -LiteralPath $Viewer).Path
$assetsPath = (Resolve-Path -LiteralPath $Assets).Path
$outPath = [System.IO.Path]::GetFullPath($OutDir)
$workRoot = Join-Path $outPath ".work"
New-Item -ItemType Directory -Force -Path $outPath | Out-Null
New-Item -ItemType Directory -Force -Path $workRoot | Out-Null

foreach ($capture in $captures) {
    if ($Only.Count -gt 0 -and ($Only -notcontains $capture.Name)) { continue }
    $runDir = Join-Path $workRoot $capture.Name
    if (Test-Path -LiteralPath $runDir) { Remove-Item -LiteralPath $runDir -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $runDir | Out-Null
    $modelPath = Join-Path $assetsPath $capture.Model
    $argsList = @("--model", $modelPath, "--frames", "40", "--no-ui", "--capture", "--no-taa") + $capture.Args
    Push-Location $runDir
    try {
        & $viewerPath @argsList | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "viewer exited with code $LASTEXITCODE for $($capture.Name)" }
    } finally {
        Pop-Location
    }
    $ppm = Join-Path $runDir "screenshot_ui_0.ppm"
    if (-not (Test-Path -LiteralPath $ppm)) { throw "no capture produced for $($capture.Name)" }
    $png = Join-Path $outPath ($capture.Name + ".png")
    Convert-PpmToPng -PpmPath $ppm -PngPath $png
    Write-Host "captured $($capture.Name) -> $png"
}
