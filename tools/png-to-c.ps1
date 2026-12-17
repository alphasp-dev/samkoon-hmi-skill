# png-to-c.ps1 - turn a PNG (or JPEG, BMP) into a C header an hmikit app draws with image():
#                one uint32 per pixel, 0xAARRGGBB with straight (not premultiplied) alpha,
#                optionally scaled first. Windows only: it uses System.Drawing (GDI+).
#
# Usage (from the repository root):
#   .\tools\png-to-c.ps1 examples\showcase\img\logo.png -Name LOGO -Height 48
#       -> examples\showcase\img\logo.h, with HK const HkImage IMG_LOGO
#   -Width N scales to N pixels wide instead; with neither the image keeps its size.
#   -Out <file.h> writes somewhere else.
#
# A scaled image is resampled bicubic on premultiplied pixels, so transparent edges do not pick
# up a dark fringe. Each pixel costs 4 bytes of program: a 140 x 48 logo is 27 KB.
param(
  [Parameter(Mandatory = $true)][string]$Image,
  [Parameter(Mandatory = $true)][ValidatePattern('^[A-Z][A-Z0-9_]*$')][string]$Name,
  [int]$Width,
  [int]$Height,
  [string]$Out
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$src = (Resolve-Path $Image).Path
if (-not $Out) { $Out = [IO.Path]::ChangeExtension($src, '.h') }
$img = [System.Drawing.Image]::FromFile($src)
try {
  $w = $img.Width; $h = $img.Height
  if ($Width -gt 0 -and $Height -gt 0) { $w = $Width; $h = $Height }
  elseif ($Width -gt 0) { $h = [int][math]::Round($img.Height * $Width / $img.Width); $w = $Width }
  elseif ($Height -gt 0) { $w = [int][math]::Round($img.Width * $Height / $img.Height); $h = $Height }

  $bmp = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppPArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CompositingMode    = [System.Drawing.Drawing2D.CompositingMode]::SourceCopy
  $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
  $g.InterpolationMode  = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
  $g.PixelOffsetMode    = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
  $attr = New-Object System.Drawing.Imaging.ImageAttributes
  $attr.SetWrapMode([System.Drawing.Drawing2D.WrapMode]::TileFlipXY)   # no grey border from outside the image
  $g.DrawImage($img, (New-Object System.Drawing.Rectangle 0, 0, $w, $h), 0, 0, $img.Width, $img.Height,
               [System.Drawing.GraphicsUnit]::Pixel, $attr)
  $g.Dispose()

  $sb = New-Object System.Text.StringBuilder
  $file = Split-Path $src -Leaf
  $scaled = if ($w -ne $img.Width -or $h -ne $img.Height) { ", scaled from $($img.Width) x $($img.Height)" } else { '' }
  [void]$sb.AppendLine("/* IMG_${Name}: $w x $h pixels, made by tools/png-to-c.ps1 from $file$scaled. Do not edit. */")
  [void]$sb.AppendLine("HK const uint32_t IMG_${Name}_PX[$($w * $h)] = {")
  for ($y = 0; $y -lt $h; $y++) {
    $row = for ($x = 0; $x -lt $w; $x++) {
      $c = $bmp.GetPixel($x, $y)                     # straight alpha, whatever the bitmap stores
      $v = if ($c.A -eq 0) { 0 } else { ([uint32]$c.A -shl 24) -bor ([uint32]$c.R -shl 16) -bor ([uint32]$c.G -shl 8) -bor [uint32]$c.B }
      '0x{0:X8},' -f $v
    }
    [void]$sb.AppendLine('  ' + ($row -join ''))
  }
  [void]$sb.AppendLine('};')
  [void]$sb.AppendLine("HK const HkImage IMG_${Name} = { $w, $h, IMG_${Name}_PX };")
  $bmp.Dispose()
  $outPath = if ([IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path (Get-Location) $Out }
  [IO.File]::WriteAllText($outPath, $sb.ToString().Replace("`r`n", "`n"))
  Write-Host "wrote $Out ($w x $h)"
} finally {
  $img.Dispose()
}
