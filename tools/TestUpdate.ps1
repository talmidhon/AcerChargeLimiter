# בדיקת עדכון מלאה במחשב: גרסת Debug, מתקין בדיקה ושרת מקומי. לא נוגע בתוכנה המותקנת, בסוללה או בהגדרות. PowerShell 7.
# לפני כן בונים: msbuild AcerChargeLimiter.slnx /p:Configuration=Debug /p:Platform=x64
# Work: תיקייה חדשה, שהסקריפט יוצר.
param([Parameter(Mandatory)][string]$Work, [string]$MSBuild = 'msbuild', [Parameter(Mandatory)][string]$Iscc)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$built = Join-Path $root 'x64\Debug\AcerChargeLimiter'
$old = Join-Path $Work 'old'; $web = Join-Path $Work 'web'
if (Test-Path $Work) { throw 'תיקיית העבודה כבר קיימת' }
New-Item -ItemType Directory $Work, $web | Out-Null
$key = 'HKCU:\Software\AcerChargeLimiter_Test'
$log = "$env:LOCALAPPDATA\AcerChargeLimiter_Test\app.log"
$port = 8793; $script:bad = 0

Copy-Item $built $old -Recurse
& $MSBuild "$root\AcerChargeLimiter.slnx" /p:Configuration=Debug /p:Platform=x64 /p:Version=9.0.1 /m /v:q /nologo | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'הבנייה נכשלה' }

# המתקין האמיתי, בלי הרשאות מנהל, בלי קיצורים ובלי הסרה
$iss = Get-Content "$root\installer.iss" -Raw -Encoding utf8
$iss = $iss -replace '(?m)^AppId=.*$', 'AppId=AcerChargeLimiter_Test' -replace 'PrivilegesRequired=admin', "PrivilegesRequired=lowest`r`nUninstallable=no`r`nSourceDir=$root" `
  -replace '(?m)^DefaultDirName=.*$', "DefaultDirName=$Work\app" -replace 'OutputDir=Output', "OutputDir=$web" -replace 'CreateUninstallRegKey=yes', 'CreateUninstallRegKey=no' `
  -replace 'x64\\Release\\', 'x64\Debug\' -replace 'Compression=lzma2', 'Compression=lzma2/fast' `
  -replace '(?ms)^\[Icons\].*?(?=^\[)', '' -replace '(?ms)^\[UninstallRun\].*\z', ''
if ($iss -match 'taskkill|schtasks|EBE90447|autopf') { throw 'מתקין הבדיקה לא מנותק מהאמיתי' }
[IO.File]::WriteAllText("$Work\test.iss", $iss, [Text.UTF8Encoding]::new($true))
& $Iscc /Q /DAppVersion=9.0.1 "$Work\test.iss"
if ($LASTEXITCODE -ne 0) { throw 'בניית המתקין נכשלה' }
$hash = (Get-FileHash "$web\AcerChargeLimiter_Setup.exe").Hash
$app = "$Work\app"; $exe = "$app\AcerChargeLimiter.exe"
Copy-Item $old $app -Recurse

Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type -Namespace T -Name W -MemberDefinition '[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h); [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr a, string c, string t); [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);'
function Get-App { Get-Process AcerChargeLimiter -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe } }
function Test-Visible([uint32]$Id) {
  $h = [IntPtr]::Zero
  while (($h = [T.W]::FindWindowEx([IntPtr]::Zero, $h, 'WinUIDesktopWin32WindowClass', [NullString]::Value)) -ne [IntPtr]::Zero) {
    [uint32]$owner = 0; [void][T.W]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $Id -and [T.W]::IsWindowVisible($h)) { return $true }
  }
  $false
}
function Wait-For([scriptblock]$What, [int]$Seconds) {
  $until = (Get-Date).AddSeconds($Seconds)
  do { if (& $What) { return $true }; Start-Sleep -Milliseconds 400 } while ((Get-Date) -lt $until)
  $false
}
function Check([string]$Name, $Ok) { Write-Host "$($Ok ? 'עבר ' : 'נכשל') $Name"; if (-not $Ok) { $script:bad++ } }
function Get-Version { try { (Get-Item $exe).VersionInfo.ProductVersion } catch { '' } }
function Test-Updated([int]$Before) { $now = Get-App; (Get-Version) -eq '9.0.1' -and $now -and $now.Id -ne $Before }
# מחזיר את הגרסה הישנה למקומה ומפעיל אותה
function Start-Old([string]$Sha, [int]$Auto, [string[]]$Arguments) {
  Get-App | Stop-Process -Force; Start-Sleep -Milliseconds 700
  Copy-Item "$old\*" $app -Recurse -Force
  New-Item $key -Force | Out-Null
  New-ItemProperty $key AutoUpdate -PropertyType QWord -Value $Auto | Out-Null
  New-ItemProperty $key DebugUntil -PropertyType QWord -Value ([DateTimeOffset]::Now.AddDays(6).ToUnixTimeSeconds()) | Out-Null
  @{ latest_version = '9.0.1'; download_url = "http://127.0.0.1:$port/AcerChargeLimiter_Setup.exe"; sha256 = $Sha; whats_new = 'x' } | ConvertTo-Json | Set-Content "$web\version.json"
  $start = @{ FilePath = $exe; PassThru = $true }; if ($Arguments) { $start.ArgumentList = $Arguments }
  (Start-Process @start).Id
}
function Invoke-Update([int]$Id) {
  $window = [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::ProcessIdProperty, $Id)
  $button = [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::AutomationIdProperty, 'UpdateButton')
  $script:found = $null
  $ok = Wait-For { foreach ($w in [Windows.Automation.AutomationElement]::RootElement.FindAll('Children', $window)) { $script:found = $w.FindFirst('Descendants', $button) }; [bool]$script:found } 20
  if ($ok) { $script:found.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke() }
  $ok
}

$env:KIT_TEST = '1'; $env:KIT_TEST_LANG = 'he'; $env:KIT_TEST_FEED = "http://127.0.0.1:$port/version.json"
$server = Start-Process python -ArgumentList '-m', 'http.server', $port, '--bind', '127.0.0.1', '--directory', "`"$web`"" -PassThru -WindowStyle Hidden
try {
  $id = Start-Old ('A' * 64) 0
  Check 'ההצעה מופיעה' (Invoke-Update $id)
  Check 'קובץ שגוי נדחה' (Wait-For { Select-String $log -Pattern 'kit.file.hash' -Quiet } 20)
  Check 'הגרסה הישנה נשארת פתוחה' ((Get-App).Id -eq $id -and (Get-Version) -ne '9.0.1')

  $id = Start-Old $hash 0
  [void](Invoke-Update $id)
  Check 'עדכון בלחיצה מותקן ונפתח מחדש' (Wait-For { Test-Updated $id } 60)
  Check 'החלון נפתח' (Wait-For { Test-Visible (Get-App).Id } 10)
  Check 'ההורדה נמחקה' (Wait-For { -not (Get-ChildItem $env:TEMP -Directory -Filter 'AcerChargeLimiter_Test-update-*') } 15)

  $id = Start-Old $hash 1 '--minimized'
  Check 'עדכון אוטומטי ברקע' (Wait-For { Test-Updated $id } 80)
  Start-Sleep 4
  Check 'התוכנה חזרה ליד השעון בלי חלון' ((Get-App) -and -not (Test-Visible (Get-App).Id))

  # מי שלא קיבל אישור מנהל רואה חלון, גם בפתיחה חוזרת
  $env:KIT_TEST_NO_ADMIN = '1'
  $id = Start-Old $hash 0 '--minimized'
  Check 'בלי אישור מנהל החלון נפתח' (Wait-For { Test-Visible $id } 15)
  Start-Process -FilePath $exe -Wait
  Check 'פתיחה חוזרת מגיעה לאותו חלון' ((Get-App).Id -eq $id -and (Test-Visible $id))
  Get-App | ForEach-Object { [void]$_.CloseMainWindow() }
  Check 'סגירת החלון סוגרת את התוכנה' (Wait-For { -not (Get-App) } 10)
} finally {
  Get-App | Stop-Process -Force
  Stop-Process -Id $server.Id
}
if ($script:bad) { exit 1 }
