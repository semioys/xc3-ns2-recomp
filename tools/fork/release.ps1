# SPDX-License-Identifier: GPL-3.0-or-later
# Fork release: bump the version, tag, build the package and publish it as a GitHub release on this fork.
#
#   pwsh tools\fork\release.ps1 -Version 0.0.4                 # everything
#   pwsh tools\fork\release.ps1 -Version 0.0.4 -NoPublish      # build the zip only, no tag/push/release
#   pwsh tools\fork\release.ps1 -Version 0.0.4 -Note '**Fixed:** ...', '...'   # extra lines on top of the notes
#
# Run tools\fork\sync_upstream.py first. Needs the toolchain from $env:XC3_ENV (default D:\Games\xc3-env.local.ps1)
# and third_party\nxrecomp in place (see docs\BUILD.md; the pinned tarball is gone upstream, it was rebuilt from the
# 0.0.2 package's bundled lifter).
[CmdletBinding(PositionalBinding = $false)]
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [string]$Dist = 'D:\Games\dist',
    [string]$GitHubRepo = 'semioys/xc3-ns2-recomp',
    [string[]]$Note = @(),    # markdown lines put first in the notes (fixes, reverts: what the merge list does not show)
    [switch]$NoPublish
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
if (-not $env:XC3_ENV) { $env:XC3_ENV = 'D:\Games\xc3-env.local.ps1' }
. $env:XC3_ENV
function Step($t) { Write-Host "`n== $t" -ForegroundColor Cyan }
function Invoke-GitChecked { & git.exe @args; if ($LASTEXITCODE -ne 0) { throw "git $args failed" } }

if (git status --porcelain) { throw 'working tree is not clean' }
$prev = (git describe --tags --abbrev=0).Trim()

# --- 1. version bump (same five files upstream bumps) --------------------------------------------------------------
Step "version $prev -> $Version"
$l = Join-Path $root 'launcher'
foreach ($f in 'package.json', 'src-tauri\tauri.conf.json') {
    $p = Join-Path $l $f; $s = Get-Content $p -Raw
    $s = [regex]::new('"version": "[^"]+"').Replace($s, "`"version`": `"$Version`"", 1)
    [IO.File]::WriteAllText($p, $s)
}
$p = Join-Path $l 'package-lock.json'; $s = Get-Content $p -Raw
$s = [regex]::new('"version": "[^"]+"').Replace($s, "`"version`": `"$Version`"", 2)   # top level + packages[""]
[IO.File]::WriteAllText($p, $s)
$p = Join-Path $l 'src-tauri\Cargo.toml'; $s = Get-Content $p -Raw
$s = [regex]::new('(?m)^version = "[^"]+"').Replace($s, "version = `"$Version`"", 1)
[IO.File]::WriteAllText($p, $s)
$p = Join-Path $l 'src-tauri\Cargo.lock'; $s = Get-Content $p -Raw
$s = [regex]::Replace($s, '(name = "xc3-launcher"\r?\nversion = )"[^"]+"', "`$1`"$Version`"")
[IO.File]::WriteAllText($p, $s)

# release notes: the PRs merged since the last tag
$merged = git log "$prev..HEAD" --merges --format='%s' | Where-Object { $_ -match '^Merge upstream PR #(\d+)' } |
    ForEach-Object { '- ' + ($_ -replace '^Merge upstream PR ', '') } | Sort-Object -Unique
if (-not $merged) { $merged = @('- (no new upstream PRs since ' + $prev + ')') }
$noteText = if ($Note) { ($Note | ForEach-Object { "- $_" }) -join "`n" } else { '' }
$section = "## $Version (community build)`n`n" + $(if ($noteText) { "$noteText`n`n" } else { '' }) +
    "Upstream pull requests merged since $prev (as submitted):`n`n" + ($merged -join "`n") + "`n`n"
$rn = Join-Path $root 'docs\RELEASE-NOTES.md'
$s = Get-Content $rn -Raw
$s = [regex]::new('(?m)^## ').Replace($s, $section + '## ', 1)
[IO.File]::WriteAllText($rn, $s)
Invoke-GitChecked add -A
Invoke-GitChecked commit -q -m "Bump version to $Version and add the $Version release notes"
# Tag before building so the runtime's build stamp reads the version.
Invoke-GitChecked tag -a $Version -m "$Version (community build)"

# --- 2. build ------------------------------------------------------------------------------------------------------
Step 'lifter patches'
# third_party/nxrecomp is git-ignored inside this repo, so apply with paths rebased onto it from the repo root.
foreach ($pf in Get-ChildItem (Join-Path $root 'tools\lifter\patches') -Filter *.patch | Sort-Object Name) {
    & git apply --directory=third_party/nxrecomp --reverse --check $pf.FullName 2>$null
    if ($LASTEXITCODE -ne 0) {
        & git apply --directory=third_party/nxrecomp $pf.FullName
        if ($LASTEXITCODE -ne 0) { throw "lifter patch $($pf.Name) does not apply" }
        Write-Host "  applied $($pf.Name)"
    }
}
# The shader translator is not built reproducibly (its own six DLLs/exe differ on every publish), and the launcher
# re-translates every shader of the game when their hash changes - as long as a first setup, on every update. So the
# published translator is kept in a snapshot keyed by the git tree of its sources, and reused while they are unchanged.
$harnessPub = Join-Path $root 'third_party\fefw-recomp\tools\shaders\build\publish\win-x64'
$snap = Join-Path $Dist 'spirv_harness-snapshot'
$snapStamp = Join-Path $snap '.source-tree'
$tree = (git rev-parse 'HEAD:third_party/fefw-recomp/tools/shaders').Trim()
$reuse = (Test-Path (Join-Path $snap 'spirv_harness.exe')) -and (Test-Path $snapStamp) -and ((Get-Content $snapStamp -Raw).Trim() -eq $tree)
function Mirror($from, $to) {
    $null = robocopy $from $to /MIR /XF .source-tree /NFL /NDL /NJH /NJS /NP
    if ($LASTEXITCODE -ge 8) { throw "robocopy $from -> $to failed ($LASTEXITCODE)" }
}
Step 'runtime DLL, shader harness, embedded Python'
if ($reuse) {
    Write-Host "  shader translator sources unchanged ($($tree.Substring(0, 12))): reusing the published translator, players keep their shader cache"
    Mirror $snap $harnessPub
    & (Join-Path $root 'tools\build\build-release.ps1') -SkipExe -SkipHarness
} else {
    Write-Host "  shader translator sources changed or no snapshot: rebuilding it - players will re-translate their shaders once"
    & (Join-Path $root 'tools\build\build-release.ps1') -SkipExe
    Mirror $harnessPub $snap
    [IO.File]::WriteAllText($snapStamp, $tree)
}
Step 'launcher'
Push-Location $l
& npm ci --no-audit --no-fund | Out-Null; if ($LASTEXITCODE -ne 0) { throw 'npm ci failed' }
& npm run tauri build -- --no-bundle; if ($LASTEXITCODE -ne 0) { throw 'launcher build failed' }
Pop-Location
Step 'package'
$pkg = Join-Path $Dist "XC3-package-dist-$Version"
& (Join-Path $root 'tools\build\make-package.ps1') -Out $pkg
Get-ChildItem (Join-Path $pkg 'tools\spirv_harness') -Filter *.pdb | Remove-Item
& (Join-Path $root 'tools\build\verify-package.ps1') -Path $pkg
if ($LASTEXITCODE -ne 0) { throw 'verify-package failed' }
& (Join-Path $root 'tools\build\zip-package.ps1') -Package $pkg -OutDir $Dist
$zip = Join-Path $Dist "XC3-package-dist-$Version.zip"
$sha = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
$mb = [math]::Round((Get-Item $zip).Length / 1MB)

if ($NoPublish) { Write-Host "`nbuilt $zip ($mb MB, sha256 $sha); tag $Version is local only"; return }

# --- 3. publish ----------------------------------------------------------------------------------------------------
Step 'publish'
$notes = @"
# $Version (community build)

**Unofficial build** from [$GitHubRepo](https://github.com/$GitHubRepo): upstream main plus the open pull requests of
[MorpheusCode117/xc3-ns2-recomp](https://github.com/MorpheusCode117/xc3-ns2-recomp), merged as submitted and not reviewed by the upstream maintainer. No game data in this package.

## Download

``XC3-package-dist-$Version.zip`` ($mb MB)

SHA-256: ``$sha``

    Get-FileHash .\XC3-package-dist-$Version.zip -Algorithm SHA256

$(if ($noteText) { "## Changes`n`n$noteText`n`n" })## Merged upstream PRs since $prev

$($merged -join "`n")

## Updating

Close the game and the launcher, unpack the zip over your existing install (replace files), run ``xc3-launcher.exe``,
press **Finish upgrade**, then **Play**. Saves, settings, the extracted game and the shader cache stay as they are.
"@
$nf = Join-Path $Dist "notes-$Version.md"
[IO.File]::WriteAllText($nf, $notes)
Invoke-GitChecked push -q origin HEAD
Invoke-GitChecked push -q origin $Version
& gh release create $Version -R $GitHubRepo --title "v$Version (community build)" --notes-file $nf --latest $zip
if ($LASTEXITCODE -ne 0) { throw 'gh release create failed' }
