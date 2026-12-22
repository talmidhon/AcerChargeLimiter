#requires -Version 7
# אחרי פרסום גרסה: מוריד את הקובץ שפורסם, מאמת אותו ומעדכן את version.json, או את version.beta.json לגרסת ניסיון.
param([Parameter(Mandatory)][string]$Tag)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'KitFeed.psm1') -Force
$root = Split-Path $PSScriptRoot -Parent
$kit = Read-KitConfig $root
$name = Get-FeedName $Tag
if (-not $name) { throw 'תג לא תקין' }
$trial = $name -eq 'version.beta.json'
$version = $Tag.Substring(1)

$token = if ($env:GH_TOKEN) { $env:GH_TOKEN } else { gh auth token }
# לא דרך gh: פלט שלו עובר בקידוד של המסוף ועלול לקלקל עברית
$headers = @{ Authorization = "Bearer $token"; 'User-Agent' = 'talmidhon-kit' }
$release = Invoke-RestMethod "https://api.github.com/repos/$($kit.repository)/releases/tags/$Tag" -Headers $headers
if ($release.draft) { throw 'הגרסה עוד טיוטה' }
# גרסת ניסיון שמסומנת כרשמית תהפוך להורדה הראשית, וגרסה רשמית שמסומנת כניסיון עוד לא מיועדת לכולם
if ($trial -and -not $release.prerelease) { throw 'גרסת ניסיון חייבת להיות מסומנת ב-GitHub כ-pre-release' }
if (-not $trial -and $release.prerelease) { Write-Output '::warning::pre-release: version.json לא עודכן'; exit 0 }
if (-not $trial -and (Invoke-RestMethod "https://api.github.com/repos/$($kit.repository)/releases/latest" -Headers $headers).tag_name -ne $Tag) { throw 'הגרסה אינה האחרונה שפורסמה' }
$asset = @($release.assets | Where-Object name -EQ $kit.file)
if ($asset.Count -ne 1) { throw "חסר $($kit.file) בגרסה" }

$temp = Join-Path ([IO.Path]::GetTempPath()) ('kit-feed-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $temp | Out-Null
try {
  gh release download $Tag --repo $kit.repository --dir $temp --pattern $kit.file
  if ($LASTEXITCODE -ne 0) { throw 'ההורדה נכשלה' }
  $exe = Join-Path $temp $kit.file
  $hash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
  if ($asset[0].digest -and $asset[0].digest -ne "sha256:$hash") { throw 'הקובץ שירד אינו הקובץ שפורסם' }
  if ($kit.type -eq 'portable') {
    $run = Start-Process -FilePath $exe -ArgumentList "-o$temp/x", '-y' -PassThru -Wait
    if ($run.ExitCode -ne 0) { throw 'פתיחת החבילה נכשלה' }
    $inside = (Read-Json (Join-Path $temp "x/$($kit.name)/App/portable.manifest.json")).Version
  } elseif ($kit.type -eq 'extension') {
    Expand-Archive -LiteralPath $exe -DestinationPath "$temp/x"
    $inside = (Read-Json (Join-Path $temp 'x/manifest.json')).version
  } else {
    $v = (Get-Item -LiteralPath $exe).VersionInfo.FileVersionRaw
    $inside = "$($v.Major).$($v.Minor).$($v.Build)" + $($trial ? ".$($v.Revision)" : '')
  }
  if ($inside -ne $version) { throw "הגרסה בקובץ ($inside) שונה מהתג ($version)" }

  $path = Join-Path $root $name
  Save-Feed (New-Feed (Read-Json $path) $version $asset[0].browser_download_url $hash $release.body) $path
  Write-Output "${name}: $version $hash"
} finally { Remove-Item -LiteralPath $temp -Recurse -Force }
