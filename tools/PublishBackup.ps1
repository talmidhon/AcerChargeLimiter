#requires -Version 7
# Copies a published release to GitLab, the source the app falls back to when GitHub fails.
# Run by hand, only if GitHub stops working for users. Nothing syncs the two automatically.
# Normally: PublishBackup.ps1 -Tag v1.2.3 (takes the EXE from GitHub).
# If GitHub is gone: add -ExePath with a locally built EXE.
param([Parameter(Mandatory)][string]$Tag,[string]$ExePath,[string]$Remote)
$ErrorActionPreference='Stop'
Import-Module (Join-Path $PSScriptRoot 'KitFeed.psm1') -Force
if($Tag -notmatch '^v\d+\.\d+\.\d+$') { throw 'Unexpected tag' }
$version=$Tag.Substring(1)
$root=Split-Path $PSScriptRoot -Parent
$kit=Read-KitConfig $root
if(-not $Remote) { $Remote="git@gitlab.com:$($kit.repository).git" }
function Invoke-Git { git -C $root @args; if($LASTEXITCODE -ne 0) { throw "git $($args[0]) failed" } }

$temp=Join-Path ([IO.Path]::GetTempPath()) ('kit-backup-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $temp | Out-Null
try {
 if(-not $ExePath) {
  gh release download $Tag --repo $kit.repository --dir $temp --pattern $kit.file
  if($LASTEXITCODE -ne 0) { throw 'Release asset download failed' }
  $ExePath=Join-Path $temp $kit.file
 }
 $hash=(Get-FileHash -LiteralPath $ExePath -Algorithm SHA256).Hash

 $feedPath=Join-Path $root 'version.json'
 $feed=Read-Json $feedPath
 # Zeros stand for the first release: nobody is offered the version they already run,
 # and the whole history can stay a single commit.
 $first=$feed.latest_version -eq $version -and $feed.sha256 -match '^0{64}$'
 if($feed.latest_version -eq $version -and -not $first -and $feed.sha256 -ne $hash) { throw 'EXE does not match version.json' }
 $feed.latest_version=$version
 if(-not $first) { $feed.sha256=$hash }
 $feed.download_url="https://gitlab.com/$($kit.repository)/-/raw/bin-$version/$($kit.file)"

 # The EXE lives alone in its own branch, so the source history stays small.
 $blob=Invoke-Git hash-object -w --no-filters (Resolve-Path -LiteralPath $ExePath).Path
 # A separate index: a tree with this one file, without touching the working copy.
 $env:GIT_INDEX_FILE=Join-Path $temp 'index'
 try {
  Invoke-Git update-index --add --cacheinfo "100644,$blob,$($kit.file)"
  $tree=Invoke-Git write-tree
 } finally { Remove-Item Env:GIT_INDEX_FILE }
 # GitLab may protect the branch, so a file that is already there is not pushed again.
 git -C $root fetch -q --depth 1 $Remote "refs/heads/bin-$version" 2>$null
 $there=if($LASTEXITCODE -eq 0) { git -C $root rev-parse 'FETCH_HEAD^{tree}' }
 if($there -ne $tree) {
  $sign=@(); if((git -C $root config --bool commit.gpgsign) -eq 'true') { $sign=@('-S') }
  $commit=Invoke-Git commit-tree @sign $tree -m "$($kit.name) $version"
  Invoke-Git push --force $Remote "${commit}:refs/heads/bin-$version"
 }

 $backupPath=Join-Path $root 'version.gitlab.json'
 Save-Feed $feed $backupPath
 Invoke-Git add version.gitlab.json
 git -C $root diff --cached --quiet
 if($LASTEXITCODE -ne 0) { Invoke-Git commit -m "Point the backup feed to $version" }
 Invoke-Git push $Remote HEAD:main
 # Only this release's tag: a local clone may hold old tags that were never meant to be public.
 git -C $root rev-parse -q --verify "refs/tags/$Tag" | Out-Null
 if($LASTEXITCODE -eq 0) { Invoke-Git push $Remote "refs/tags/$Tag" }
 # GitHub may be the thing that failed.
 git -C $root push origin HEAD:main
 if($LASTEXITCODE -ne 0) { Write-Warning 'GitHub was not updated' }
 Write-Output "Backup published: $Tag, SHA256=$hash"
} finally {
 if([IO.Path]::GetFullPath($temp).StartsWith([IO.Path]::GetFullPath([IO.Path]::GetTempPath()),[StringComparison]::OrdinalIgnoreCase)) { Remove-Item -LiteralPath $temp -Recurse -Force }
}
