# Windows / PowerShell. Input: local/moon-source/moon.webp in the project.
# This script reads no game files and changes no system settings.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationCore

$local = Join-Path (Split-Path -Parent $PSScriptRoot) 'local'
$source = Join-Path $local 'moon-source\moon.webp'
$target = Join-Path $local 'cursors'
$decoder = [Windows.Media.Imaging.BitmapDecoder]::Create(
    [Uri]$source, [Windows.Media.Imaging.BitmapCreateOptions]::PreservePixelFormat,
    [Windows.Media.Imaging.BitmapCacheOption]::OnLoad)
$sheet = $decoder.Frames[0]
if ($sheet.PixelWidth -ne 128 -or $sheet.PixelHeight -ne 32) {
    throw 'Expected four 32x32 frames in a single row.'
}
if ($sheet.Format -ne [Windows.Media.PixelFormats]::Bgra32) {
    $sheet = [Windows.Media.Imaging.FormatConvertedBitmap]::new(
        $sheet, [Windows.Media.PixelFormats]::Bgra32, $null, 0)
}
$names = 'Gold', 'Cyan', 'Ruby', 'Pink'
# Each point is (x,y) measured from the top left of a single 32x32 frame, starting at 0.
$spots = [ordered]@{ Tip = @(12,6); Notch = @(11,12) }
$sizes = 32,48,64
if (!(Test-Path -LiteralPath $target)) { $null = New-Item -ItemType Directory -Path $target }
if ((Get-Item -LiteralPath $target).Attributes -band [IO.FileAttributes]::ReparsePoint) {
    throw 'Choose a regular output folder.'
}
for ($frame = 0; $frame -lt 4; $frame++) {
    $pixels = [byte[]]::new(4096)
    $sheet.CopyPixels([Windows.Int32Rect]::new(32*$frame,0,32,32), $pixels, 128, 0)
    # Package three DPI variants. Every output pixel uses one original BGRA sample.
    $images = foreach ($n in $sizes) {
        $stride = 4 * [int][math]::Ceiling($n/32)
        $mask = [byte[]]::new($stride*$n)
        $plane = [byte[]]::new(4*$n*$n)
        $map = for ($i=0; $i -lt $n; $i++) { [int][math]::Floor(($i+0.5)*32/$n) }
        for ($row=0; $row -lt $n; $row++) {
            $sy = $map[$n-1-$row] # DIB scanlines are bottom-up.
            for ($x=0; $x -lt $n; $x++) {
                $p = 4*(32*$sy+$map[$x])
                [Buffer]::BlockCopy($pixels,$p,$plane,4*($row*$n+$x),4)
                if (!$pixels[$p+3]) {
                    $k = $stride*$row+($x -shr 3)
                    $mask[$k] = $mask[$k] -bor (128 -shr ($x % 8))
                }
            }
        }
        [pscustomobject]@{ N=$n; Plane=$plane; Mask=$mask; Bytes=40+$plane.Length+$mask.Length }
    }
    foreach ($variant in $spots.Keys) {
        $file = Join-Path $target "Moon-$($names[$frame])-$variant.cur"
        $w = [IO.BinaryWriter]::new([IO.File]::Open($file,[IO.FileMode]::CreateNew))
        try {
            $w.Write([uint16]0); $w.Write([uint16]2); $w.Write([uint16]$images.Count)
            $offset = 6 + 16*$images.Count
            foreach ($img in $images) {
                $w.Write([byte]$img.N); $w.Write([byte]$img.N); $w.Write([uint16]0)
                foreach ($v in $spots[$variant]) {
                    $w.Write([uint16][math]::Floor($v*$img.N/32+0.5))
                }
                $w.Write([int]$img.Bytes); $w.Write([int]$offset)
                $offset += $img.Bytes
            }
            foreach ($img in $images) {
                # Height includes both the color plane and the 1-bit transparency mask.
                $w.Write([int]40); $w.Write([int]$img.N); $w.Write([int](2*$img.N))
                $w.Write([uint16]1); $w.Write([uint16]32)
                $w.Write([int]0); $w.Write([int]$img.Plane.Length); $w.Write([byte[]]::new(16))
                $w.Write($img.Plane); $w.Write($img.Mask)
            }
        } finally { $w.Dispose() }
    }
}
