param([string]$PreviewDir = "")
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

$outDir = Join-Path $PSScriptRoot "..\resources"
if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Path $outDir | Out-Null
}
$icoPath = Join-Path $outDir "reliver.ico"

function New-RoundedRectPath([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $r * 2.0
    $p.AddArc($x, $y, $d, $d, 180, 90)
    $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

function Render-ReliverBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $s = [float]$size
    $pad = $s * 0.055
    $box = $s - 2.0 * $pad
    $rad = $s * 0.235

    # 1. Мягкая внешняя тень на крупных размерах (>= 32px)
    if ($size -ge 32) {
        $shPad = $s * 0.042
        $shBox = $s - 2.0 * $shPad
        $shPath = New-RoundedRectPath $shPad ($shPad + $s * 0.014) $shBox $shBox ($rad * 1.03)
        $shBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(75, 0, 0, 0))
        $g.FillPath($shBrush, $shPath)
        $shBrush.Dispose()
        $shPath.Dispose()
    }

    # 2. Матовый анодированный обсидиановый корпус
    $bodyPath = New-RoundedRectPath $pad $pad $box $box $rad
    $bgBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(0, $pad)),
        (New-Object System.Drawing.PointF(0, ($pad + $box))),
        [System.Drawing.Color]::FromArgb(255, 34, 38, 46),
        [System.Drawing.Color]::FromArgb(255, 11, 13, 17)
    )
    $cb = New-Object System.Drawing.Drawing2D.ColorBlend
    $cb.Positions = [float[]]@(0.0, 0.45, 1.0)
    $cb.Colors = [System.Drawing.Color[]]@(
        [System.Drawing.Color]::FromArgb(255, 35, 39, 48),
        [System.Drawing.Color]::FromArgb(255, 19, 21, 27),
        [System.Drawing.Color]::FromArgb(255, 10, 12, 16)
    )
    $bgBrush.InterpolationColors = $cb
    $g.FillPath($bgBrush, $bodyPath)

    # 3. Верхний металлический блик-фаска (1px..2px)
    $rimW = [Math]::Max(1.0, $s * 0.022)
    $rimBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(0, $pad)),
        (New-Object System.Drawing.PointF(0, ($pad + $box))),
        [System.Drawing.Color]::FromArgb(78, 255, 255, 255),
        [System.Drawing.Color]::FromArgb(18, 255, 255, 255)
    )
    $rimPen = New-Object System.Drawing.Pen($rimBrush, $rimW)
    $g.DrawPath($rimPen, $bodyPath)

    # 4. Лёгкое утопленное кольцо объектива на средних/крупных размерах (>= 32px)
    if ($size -ge 32) {
        $wellR = $s * 0.345
        $wellRect = New-Object System.Drawing.RectangleF(($s * 0.5 - $wellR), ($s * 0.5 - $wellR), ($wellR * 2.0), ($wellR * 2.0))
        $wellBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(130, 9, 10, 14))
        $g.FillEllipse($wellBrush, $wellRect)
        $wellPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(20, 255, 255, 255), [Math]::Max(1.0, $s * 0.012))
        $g.DrawEllipse($wellPen, $wellRect)
        $wellPen.Dispose()
        $wellBrush.Dispose()
    }

    # 5. Строгая титаново-белая дуга мгновенного повтора (260 градусов: круглая пятка + плоский стык со стрелкой)
    $arcR = $s * 0.245
    $arcStroke = [Math]::Max(1.65, $s * 0.086)
    $arcRect = New-Object System.Drawing.RectangleF(($s * 0.5 - $arcR), ($s * 0.5 - $arcR), ($arcR * 2.0), ($arcR * 2.0))
    $arcGrad = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(0, ($s * 0.2))),
        (New-Object System.Drawing.PointF(0, ($s * 0.8))),
        [System.Drawing.Color]::FromArgb(255, 247, 248, 250),
        [System.Drawing.Color]::FromArgb(255, 198, 205, 216)
    )
    $arcPen = New-Object System.Drawing.Pen($arcGrad, $arcStroke)
    $arcPen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $arcPen.EndCap = [System.Drawing.Drawing2D.LineCap]::Flat
    $startDeg = 48.0
    $sweepDeg = 260.0
    $endDeg = $startDeg + $sweepDeg - 360.0  # -52.0 градусов (верхне-правый сектор)
    $g.DrawArc($arcPen, $arcRect, $startDeg, $sweepDeg)

    # 6. Бесшовный острый геометричный наконечник стрелки на конце дуги (-52 градуса)
    $radAng = $endDeg * [Math]::PI / 180.0
    $tipCx = $s * 0.5 + $arcR * [Math]::Cos($radAng)
    $tipCy = $s * 0.5 + $arcR * [Math]::Sin($radAng)
    $tx = -[Math]::Sin($radAng)
    $ty = [Math]::Cos($radAng)
    $nx = [Math]::Cos($radAng)
    $ny = [Math]::Sin($radAng)

    $aw = [Math]::Max(2.4, $s * 0.128)
    $pApex    = New-Object System.Drawing.PointF(($tipCx + $tx * $aw * 0.92), ($tipCy + $ty * $aw * 0.92))
    $pBaseOut = New-Object System.Drawing.PointF(($tipCx - $tx * $aw * 0.10 + $nx * $aw * 0.72), ($tipCy - $ty * $aw * 0.10 + $ny * $aw * 0.72))
    $pBaseIn  = New-Object System.Drawing.PointF(($tipCx - $tx * $aw * 0.10 - $nx * $aw * 0.72), ($tipCy - $ty * $aw * 0.10 - $ny * $aw * 0.72))

    $arrowPath = New-Object System.Drawing.Drawing2D.GraphicsPath
    $arrowPath.AddPolygon([System.Drawing.PointF[]]@($pApex, $pBaseOut, $pBaseIn))
    $arrowBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 245, 247, 250))
    $g.FillPath($arrowBrush, $arrowPath)

    # 7. Центральная студийная точка записи (Leica Red Tally Dot)
    $dotR = [Math]::Max(1.55, $s * 0.088)
    $dotRect = New-Object System.Drawing.RectangleF(($s * 0.5 - $dotR), ($s * 0.5 - $dotR), ($dotR * 2.0), ($dotR * 2.0))
    $dotGrad = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(($s * 0.4), ($s * 0.4))),
        (New-Object System.Drawing.PointF(($s * 0.6), ($s * 0.6))),
        [System.Drawing.Color]::FromArgb(255, 248, 88, 88),
        [System.Drawing.Color]::FromArgb(255, 214, 38, 38)
    )
    $g.FillEllipse($dotGrad, $dotRect)

    $dotGrad.Dispose()
    $arrowBrush.Dispose()
    $arrowPath.Dispose()
    $arcPen.Dispose()
    $arcGrad.Dispose()
    $rimPen.Dispose()
    $rimBrush.Dispose()
    $bgBrush.Dispose()
    $bodyPath.Dispose()
    $g.Dispose()

    return $bmp
}

$sizes = @(256, 128, 64, 48, 32, 24, 16)
$pngFrames = @()

if ($PreviewDir -ne "" -and -not (Test-Path $PreviewDir)) {
    New-Item -ItemType Directory -Path $PreviewDir | Out-Null
}

foreach ($sz in $sizes) {
    $bmp = Render-ReliverBitmap $sz
    if ($PreviewDir -ne "" -and ($sz -in @(256, 64, 32, 16))) {
        $bmp.Save((Join-Path $PreviewDir "icon_$sz.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    }
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $pngFrames += ,($ms.ToArray())
    $ms.Dispose()
    $bmp.Dispose()
}

$fs = [System.IO.File]::Open($icoPath, [System.IO.FileMode]::Create)
$bw = New-Object System.IO.BinaryWriter($fs)

# ICONDIR header (6 bytes)
$bw.Write([uint16]0)
$bw.Write([uint16]1)
$bw.Write([uint16]$sizes.Count)

$offset = 6 + (16 * $sizes.Count)
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $sz = $sizes[$i]
    $data = $pngFrames[$i]
    $wByte = if ($sz -ge 256) { [byte]0 } else { [byte]$sz }
    $hByte = if ($sz -ge 256) { [byte]0 } else { [byte]$sz }

    $bw.Write($wByte)
    $bw.Write($hByte)
    $bw.Write([byte]0)
    $bw.Write([byte]0)
    $bw.Write([uint16]1)
    $bw.Write([uint16]32)
    $bw.Write([uint32]$data.Length)
    $bw.Write([uint32]$offset)
    $offset += $data.Length
}

for ($i = 0; $i -lt $sizes.Count; $i++) {
    $bw.Write($pngFrames[$i])
}

$bw.Flush()
$bw.Dispose()
$fs.Dispose()

Write-Host "Generated Obsidian Studio icon: $icoPath ($((Get-Item $icoPath).Length) bytes)"
