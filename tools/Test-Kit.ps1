#requires -Version 7
# בודק שקובצי הערכה בתוכנה לא שונו, ושהשפות שלמות. רץ גם ב-GitHub.
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$problems = [Collections.Generic.List[string]]::new()

function Get-TextHash([string]$Path) {
  # סוף שורה שונה בין מחשבים אינו שינוי
  $text = [IO.File]::ReadAllText($Path).Replace("`r`n", "`n")
  [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($text)))
}
$lockPath = Join-Path $Root 'kit.lock.json'
if (-not (Test-Path -LiteralPath $lockPath)) { throw 'חסר kit.lock.json. מריצים את Sync-Kit.ps1 מהערכה.' }
$lock = Get-Content -LiteralPath $lockPath -Raw | ConvertFrom-Json -AsHashtable
foreach ($file in $lock.files.Keys) {
  $path = Join-Path $Root $file
  if (-not (Test-Path -LiteralPath $path)) { $problems.Add("חסר קובץ של הערכה: $file") }
  elseif ((Get-TextHash $path) -ne $lock.files[$file]) { $problems.Add("קובץ של הערכה שונה כאן במקום במקור: $file") }
}

# בכל תיקיית lang: אותם מפתחות ואותם משתנים בכל השפות
$languageFolders = Get-ChildItem -LiteralPath $Root -Recurse -Directory -Filter lang | Where-Object FullName -NotMatch '[\\/](bin|obj|node_modules|\.git)([\\/]|$)'
foreach ($folder in $languageFolders) {
  $files = @(Get-ChildItem -LiteralPath $folder.FullName -Filter *.json)
  if (-not $files) { continue }
  $place = [IO.Path]::GetRelativePath($Root, $folder.FullName)
  $hebrewPath = Join-Path $folder.FullName 'he.json'
  if (-not (Test-Path -LiteralPath $hebrewPath)) { $problems.Add("$place`: חסר he.json"); continue }
  $hebrew = Get-Content -LiteralPath $hebrewPath -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable
  foreach ($file in $files) {
    $other = Get-Content -LiteralPath $file.FullName -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable
    foreach ($key in $hebrew.Keys) {
      if ([string]::IsNullOrWhiteSpace($other[$key])) { $problems.Add("$place/$($file.Name): חסר $key"); continue }
      $vars = { param($t) ([regex]::Matches($t, '\{\w+\}').Value | Sort-Object -Unique) -join ',' }
      if ((& $vars $hebrew[$key]) -ne (& $vars $other[$key])) { $problems.Add("$place/$($file.Name): משתנים שונים ב-$key") }
    }
    foreach ($key in $other.Keys) { if (-not $hebrew.ContainsKey($key)) { $problems.Add("$place/$($file.Name): $key לא קיים בעברית") } }
  }
}

# עברית בתוך הקוד. היומן נקרא אצל המפתח ולא מוצג, ולכן הוא תמיד בעברית ולא נספר. בתוכנה שעוד בתהליך מעבר, kit.json מתיר מספר שרק יורד.
$kit = Get-Content -LiteralPath (Join-Path $Root 'kit.json') -Raw -Encoding utf8 | ConvertFrom-Json
$skip = '[\\/](bin|obj|tests|tools|artifacts|node_modules|\.git|\.research)[\\/]|[\\/]texts\.js$'
$quoted = '"[^"]*[א-ת][^"]*"'
$inCode = @(foreach ($group in @{ files = '*.cs', '*.xaml', '*.cpp', '*.h'; pattern = , $quoted },
  @{ files = '*.js', '*.html'; pattern = $quoted, "'[^']*[א-ת][^']*'", '`[^`]*[א-ת][^`]*`', '>[^<>]*[א-ת][^<>]*<' }) {
  Get-ChildItem -LiteralPath $Root -Recurse -File -Include $group.files | Where-Object FullName -NotMatch $skip |
    Select-String -Pattern $group.pattern | Where-Object { $_.Line -notmatch '^\s*(//|\*|<!--)|\bLog\.(Write|Detail)\(' }
})
if ($inCode.Count -gt [int]$kit.hebrewInCode) {
  $problems.Add("$($inCode.Count) שורות עם עברית בתוך הקוד (מותר $([int]$kit.hebrewInCode)):")
  $inCode | Select-Object -First 5 | ForEach-Object { $problems.Add("  $([IO.Path]::GetRelativePath($Root, $_.Path)):$($_.LineNumber)") }
}

if ($problems.Count) { $problems | ForEach-Object { Write-Host $_ }; exit 1 }
Write-Host "הערכה $($lock.version) תקינה"
