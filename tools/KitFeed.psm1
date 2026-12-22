#requires -Version 7
# בניית קובץ העדכון. פונקציות בלי רשת, כדי שאפשר יהיה לבדוק אותן.

# הסעיף "מה חדש" מתיאור הגרסה, שורה לכל חידוש.
function Get-Notes([string]$Body, [string]$Heading) {
  $found = [regex]::Match($Body, "(?msi)^##\s*$Heading[ \t]*\r?\n(.*?)(?=^##\s|^</?div|\z)")
  if (-not $found.Success) { return '' }
  (($found.Groups[1].Value -split '\r?\n' | ForEach-Object { $_.Trim() -replace '^[-*]\s*', '' } | Where-Object { $_ }) -join "`n")
}

# v1.2.3 היא גרסה לכולם, ו-v1.2.3.7 היא גרסת ניסיון שרק מי שהצטרף מקבל.
function Get-FeedName([string]$Tag) {
  if ($Tag -match '^v\d+\.\d+\.\d+$') { 'version.json' } elseif ($Tag -match '^v\d+\.\d+\.\d+\.[1-9]\d*$') { 'version.beta.json' }
}

# השדות הישנים נשארים תמיד. שפות נוספות נכנסות לשדות i18n, וגרסאות ישנות מתעלמות מהם.
function New-Feed($Old, [string]$Version, [string]$Url, [string]$Hash, [string]$Body) {
  if (-not (Get-FeedName "v$Version")) { throw 'גרסה להפצה נכתבת בשלושה מספרים, וגרסת ניסיון בארבעה' }
  if ($Hash -notmatch '^[0-9A-Fa-f]{64}$') { throw 'hash לא תקין' }
  if ($Old -and [version]$Old.latest_version -gt [version]$Version) { throw 'אי אפשר לפרסם גרסה ישנה יותר' }
  $hebrew = Get-Notes $Body 'מה\s+חדש'
  $english = Get-Notes $Body "What['’]?s\s+new"
  if (-not $hebrew) { throw 'בתיאור הגרסה חסר הסעיף "## מה חדש"' }
  $entry = [ordered]@{ version = $Version; text = $hebrew }
  if ($english) { $entry.text_i18n = [ordered]@{ en = $english } }
  $history = @([pscustomobject]$entry) + @(@($Old.history) | Where-Object { $_ -and $_.version -ne $Version })
  $feed = [ordered]@{ latest_version = $Version; download_url = $Url; sha256 = $Hash.ToUpperInvariant(); message = ''; title = ''; whats_new = $hebrew }
  if ($english) { $feed.whats_new_i18n = [ordered]@{ en = $english } }
  $feed.button_text = ''; $feed.button_url = ''; $feed.is_critical = $false; $feed.rules = @()
  # המבנה הישן של Acer: גרסה 1.0.0 קוראת ממנו את ההודעה
  if ($Old.messages) { $feed.messages = $Old.messages; $feed.rules = @($Old.rules | Where-Object { $_ }) }
  $feed.history = @($history | Select-Object -First 20)
  # גרסאות ותיקות דוחות קובץ מעל 64KB
  while ((Get-FeedSize $feed) -gt 60KB) {
    if ($feed.history.Count -le 1) { throw 'קובץ העדכון גדול מדי' }
    $feed.history = @($feed.history | Select-Object -SkipLast 1)
  }
  $feed
}

function Get-FeedText($Feed) { ($Feed | ConvertTo-Json -Depth 8) + "`n" }
function Get-FeedSize($Feed) { [Text.Encoding]::UTF8.GetByteCount((Get-FeedText $Feed)) }
# בלי BOM: קורא ה-JSON של התוכנות דוחה אותו
function Save-Feed($Feed, [string]$Path) { [IO.File]::WriteAllText($Path, (Get-FeedText $Feed), [Text.UTF8Encoding]::new($false)) }
function Read-Json([string]$Path) { if (Test-Path -LiteralPath $Path) { Get-Content -LiteralPath $Path -Raw -Encoding utf8 | ConvertFrom-Json } }

function Read-KitConfig([string]$Root) {
  $kit = Read-Json (Join-Path $Root 'kit.json')
  if (-not $kit) { throw 'חסר kit.json' }
  if ($kit.repository -notmatch '^talmidhon/[\w.-]+$' -or $kit.file -notmatch $($kit.type -eq 'extension' ? '^[\w.-]+\.zip$' : '^[\w.-]+\.exe$') -or $kit.name -notmatch '^\w+$' -or $kit.type -notin 'portable', 'installer', 'extension') { throw 'kit.json לא תקין' }
  $kit
}
# הגרסה שכתובה בתוך הקובץ להורדה עצמו. הקובץ צריך להיות בתיקייה זמנית, כי הוא נפתח לידו.
function Get-PackageVersion([string]$File, $Kit, [bool]$Trial) {
  $to = Join-Path (Split-Path $File) 'x'
  if ($Kit.type -eq 'portable') {
    $run = Start-Process -FilePath $File -ArgumentList "-o$to", '-y' -PassThru -Wait
    if ($run.ExitCode -ne 0) { throw 'פתיחת החבילה נכשלה' }
    (Read-Json (Join-Path $to "$($Kit.name)/App/portable.manifest.json")).Version
  } elseif ($Kit.type -eq 'extension') {
    Expand-Archive -LiteralPath $File -DestinationPath $to
    (Read-Json (Join-Path $to 'manifest.json')).version
  } else {
    $v = (Get-Item -LiteralPath $File).VersionInfo.FileVersionRaw
    "$($v.Major).$($v.Minor).$($v.Build)" + $($Trial ? ".$($v.Revision)" : '')
  }
}
Export-ModuleMember -Function *
