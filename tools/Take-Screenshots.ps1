#requires -Version 7
# מצלם את תמונות התוכנה לרידמי ולאתר: בונה, פותח עם נתונים בדויים בתיקייה זמנית, מצלם ומניח על רקע תלמידהון.
# ההגדרות ב-screenshots.json. רץ בכל גרסה חדשה, ולא צריך שמישהו יסתכל כדי לדעת אם הצליח: כל בעיה עוצרת, והתמונות הקודמות נשארות.
#   ./tools/Take-Screenshots.ps1
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [switch]$NoBuild)
$ErrorActionPreference = 'Stop'; $PSNativeCommandUseErrorActionPreference = $false
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$configPath = Join-Path $Root 'screenshots.json'
if (-not (Test-Path -LiteralPath $configPath)) { throw 'חסר screenshots.json. דוגמה: ב-README של הערכה' }
$config = Get-Content -LiteralPath $configPath -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable

Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
if (-not ('KitShot' -as [type])) {
  Add-Type @'
using System; using System.Runtime.InteropServices;
public static class KitShot {
  public struct Box { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr window, IntPtr target, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out Box box);
  [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtrW(IntPtr window, int index);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
  [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr window, int what, out Box box, int size);
}
'@
}
[void][KitShot]::SetProcessDpiAwarenessContext([IntPtr](-4))
$element = [Windows.Automation.AutomationElement]

function Find-Named($Window, [string]$Name, [switch]$Edit) {
  $is = [Windows.Automation.PropertyCondition]::new($element::NameProperty, $Name)
  foreach ($e in $Window.FindAll('Descendants', $is)) {
    foreach ($pattern in $Edit ? @([Windows.Automation.ValuePattern]::Pattern) : @([Windows.Automation.InvokePattern]::Pattern, [Windows.Automation.SelectionItemPattern]::Pattern, [Windows.Automation.TogglePattern]::Pattern)) {
      $found = $null
      if ($e.TryGetCurrentPattern($pattern, [ref]$found)) { return $found }
    }
  }
}
function Invoke-Step($Window, [hashtable]$Step) {
  if ($Step.wait) { Start-Sleep -Milliseconds $Step.wait; return }
  $name = $Step.click ?? $Step.type
  # הפקד עשוי להופיע רק אחרי הצעד הקודם
  for ($i = 0; $i -lt 20; $i++) { $target = Find-Named $Window $name -Edit:([bool]$Step.type); if ($target) { break }; Start-Sleep -Milliseconds 250 }
  if (-not $target) { throw "לא נמצא במסך: $name" }
  if ($Step.type) { $target.SetValue($Step.text) }
  elseif ($target -is [Windows.Automation.InvokePattern]) { $target.Invoke() }
  elseif ($target -is [Windows.Automation.SelectionItemPattern]) { $target.Select() }
  else { $target.Toggle() }
  Start-Sleep -Milliseconds 700
}
function Get-Window([IntPtr]$Handle) {
  $all = [KitShot+Box]::new(); $seen = [KitShot+Box]::new()
  [void][KitShot]::GetWindowRect($Handle, [ref]$all)
  if ([KitShot]::DwmGetWindowAttribute($Handle, 9, [ref]$seen, 16)) { $seen = $all }
  $full = [Drawing.Bitmap]::new($all.R - $all.L, $all.B - $all.T)
  $g = [Drawing.Graphics]::FromImage($full); $dc = $g.GetHdc()
  $ok = [KitShot]::PrintWindow($Handle, $dc, 2); $g.ReleaseHdc($dc); $g.Dispose()
  if (-not $ok) { throw 'צילום החלון נכשל' }
  # חלון בעברית מצולם במראה
  if ([KitShot]::GetWindowLongPtrW($Handle, -20).ToInt64() -band 0x400000) { $full.RotateFlip('RotateNoneFlipX') }
  # בלי המסגרת שסביב החלון, שיוצאת שחורה בצילום
  $seen.L += 3; $seen.R -= 3; $seen.B -= 3
  $cut = $full.Clone([Drawing.Rectangle]::new($seen.L - $all.L, $seen.T - $all.T, $seen.R - $seen.L, $seen.B - $seen.T), $full.PixelFormat)
  $full.Dispose()
  $colors = [Collections.Generic.HashSet[int]]::new()
  for ($x = 5; $x -lt $cut.Width; $x += 9) { for ($y = 5; $y -lt $cut.Height; $y += 9) { [void]$colors.Add($cut.GetPixel($x, $y).ToArgb()) } }
  if ($colors.Count -lt 8) { throw 'החלון יצא ריק בצילום' }
  $cut
}
function New-Rounded([double]$X, [double]$Y, [double]$W, [double]$H, [double]$R) {
  $path = [Drawing.Drawing2D.GraphicsPath]::new(); $d = $R * 2
  $path.AddArc($X, $Y, $d, $d, 180, 90); $path.AddArc($X + $W - $d, $Y, $d, $d, 270, 90)
  $path.AddArc($X + $W - $d, $Y + $H - $d, $d, $d, 0, 90); $path.AddArc($X, $Y + $H - $d, $d, $d, 90, 90); $path.CloseFigure(); $path
}
# החלון ממלא את התמונה: מסביבו רק שוליים דקים במעבר הצבע של תלמידהון, צל עדין ופינות מעוגלות. רוחב עד 1600
function New-Picture([Drawing.Bitmap]$Window) {
  $edge = 28
  $scale = [Math]::Min([double]1, [double](1600 - 2 * $edge) / $Window.Width); $w = [int][Math]::Round($Window.Width * $scale); $h = [int][Math]::Round($Window.Height * $scale)
  $W0 = $w + 2 * $edge; $H0 = $h + 2 * $edge; $x = $edge; $y = $edge
  $made = [Drawing.Bitmap]::new($W0, $H0, [Drawing.Imaging.PixelFormat]::Format24bppRgb); $g = [Drawing.Graphics]::FromImage($made)
  $g.SmoothingMode = 'AntiAlias'; $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'
  $back = [Drawing.Drawing2D.LinearGradientBrush]::new([Drawing.Point]::new(0, 0), [Drawing.Point]::new($W0, $H0), [Drawing.Color]::Black, [Drawing.Color]::Black)
  $blend = [Drawing.Drawing2D.ColorBlend]::new(3)
  $blend.Colors = '#2DD9CF', '#3B82F6', '#7C4DFF' | ForEach-Object { [Drawing.ColorTranslator]::FromHtml($_) }; $blend.Positions = [single[]](0, 0.5, 1)
  $back.InterpolationColors = $blend; $g.FillRectangle($back, 0, 0, $W0, $H0)
  for ($i = 20; $i -gt 0; $i -= 2) {
    $brush = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(4, 0, 0, 40)); $g.FillPath($brush, (New-Rounded ($x - $i) ($y - $i + 6) ($w + 2 * $i) ($h + 2 * $i) (14 + $i))); $brush.Dispose()
  }
  $small = [Drawing.Bitmap]::new([int]$w, [int]$h); $sg = [Drawing.Graphics]::FromImage($small); $sg.InterpolationMode = 'HighQualityBicubic'; $sg.PixelOffsetMode = 'HighQuality'
  $sg.DrawImage($Window, 0, 0, [int]$w, [int]$h); $sg.Dispose()
  $fill = [Drawing.TextureBrush]::new($small); $fill.TranslateTransform($x, $y); $g.FillPath($fill, (New-Rounded $x $y $w $h 14))
  $g.Dispose(); $small.Dispose()
  # הרקע חייב להיראות מכל הצדדים, אחרת החלון נחתך
  foreach ($at in @(5, 5), @(($W0 - 6), ($H0 - 6)), @(($W0 / 2), 6), @(($W0 / 2), ($H0 - 6)), @(6, ($H0 / 2)), @(($W0 - 7), ($H0 / 2))) {
    $c = $made.GetPixel($at[0], $at[1])
    if ($c.GetSaturation() -lt 0.5) { throw 'החלון נחתך בתמונה' }
  }
  $made
}

Push-Location -LiteralPath $Root
$temp = Join-Path ([IO.Path]::GetTempPath()) "kit-shot-$([guid]::NewGuid().ToString('N').Substring(0, 8))"; New-Item -ItemType Directory $temp | Out-Null
$ready = [ordered]@{}; $old = @{}
try {
  if ($config.build -and -not $NoBuild) {
    if ($config.build -match 'msbuild' -and -not (Get-Command msbuild -ErrorAction SilentlyContinue)) {
      $found = Get-Item "$env:ProgramFiles\Microsoft Visual Studio\*\*\MSBuild\Current\Bin\MSBuild.exe" -ErrorAction SilentlyContinue | Select-Object -Last 1
      if ($found) { $env:PATH += ";$($found.DirectoryName)" }
    }
    $log = & ([scriptblock]::Create($config.build)) 2>&1
    if ($LASTEXITCODE) { throw "הבנייה נכשלה:`n$(($log | Select-String 'error' | Select-Object -Unique -First 8) -join "`n")" }
  }
  $exe = Get-Item -Path (Join-Path $Root $config.exe) -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
  if (-not $exe) { throw "לא נמצא קובץ להפעלה: $($config.exe)" }

  $number = 0
  foreach ($shot in $config.shots) {
    $data = Join-Path $temp "data$((++$number))"; New-Item -ItemType Directory $data | Out-Null
    if ($config.data) { Copy-Item -Path (Join-Path $Root "$($config.data)/*") -Destination $data -Recurse }
    $variables = @{ KIT_DEMO = '1'; KIT_TEST = '1'; KIT_TEST_DATA = $data }
    foreach ($from in $config.env, $shot.env) { if ($from) { foreach ($k in $from.Keys) { $variables[$k] = "$($from[$k])".Replace('{data}', $data) } } }
    foreach ($k in $variables.Keys) { if (-not $old.ContainsKey($k)) { $old[$k] = [Environment]::GetEnvironmentVariable($k) }; [Environment]::SetEnvironmentVariable($k, $variables[$k]) }
    $app = Start-Process -FilePath $exe.FullName -ArgumentList ($shot.args ?? $config.args ?? '--theme=light') -PassThru
    try {
      for ($i = 0; $i -lt 80 -and -not $app.MainWindowHandle -and -not $app.HasExited; $i++) { Start-Sleep -Milliseconds 250; $app.Refresh() }
      if ($app.HasExited) { throw 'התוכנה נסגרה מיד. אולי עותק אחר שלה פתוח' }
      if (-not $app.MainWindowHandle) { throw 'החלון לא נפתח' }
      Start-Sleep -Milliseconds 2500
      $window = $element::FromHandle($app.MainWindowHandle)
      foreach ($step in $shot.steps) { Invoke-Step $window $step }
      # שום דבר מהמחשב הזה לא נכנס לתמונה
      $texts = @($window.FindAll('Descendants', [Windows.Automation.Condition]::TrueCondition) | ForEach-Object { $_.Current.Name } | Where-Object { $_ })
      foreach ($mine in $env:USERNAME, $env:COMPUTERNAME, $env:USERPROFILE) {
        if ($mine -and ($texts | Where-Object { $_ -match "(?<![\w])$([regex]::Escape($mine))(?![\w])" })) { throw 'במסך מופיע שם המשתמש, שם המחשב או נתיב אישי' }
      }
      foreach ($must in $shot.shows) { if (-not ($texts | Where-Object { $_.Contains($must) })) { throw "במסך לא מופיע: $must" } }
      $picture = Get-Window $app.MainWindowHandle
      $file = Join-Path $temp "$number.png"; $final = New-Picture $picture
      $final.Save($file, [Drawing.Imaging.ImageFormat]::Png); $final.Dispose(); $picture.Dispose()
      $ready[$shot.file] = $file
    }
    catch { throw "$($shot.file): $($_.Exception.Message)" }
    finally {
      if (-not $app.HasExited) { Stop-Process -Id $app.Id; [void]$app.WaitForExit(5000) }
      # משתנה של תמונה אחת לא עובר לתמונה הבאה
      foreach ($k in $old.Keys) { [Environment]::SetEnvironmentVariable($k, ($old[$k] ?? [NullString]::Value)) }
    }
  }
  # מחליפים רק אחרי שכולן הצליחו
  foreach ($to in $ready.Keys) { $target = Join-Path $Root $to; New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null; Copy-Item -LiteralPath $ready[$to] -Destination $target -Force }
  Write-Host "צולמו: $($ready.Keys -join ', ')"
}
finally {
  foreach ($k in $old.Keys) { [Environment]::SetEnvironmentVariable($k, ($old[$k] ?? [NullString]::Value)) }
  Pop-Location; Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
}
