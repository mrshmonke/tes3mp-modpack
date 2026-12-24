# Morrowind Multiplayer setup for Windows (TES3MP 0.8.1) - plain PowerShell, no .exe to download.
# Paste into PowerShell:
#   [Net.ServicePointManager]::SecurityProtocol='Tls12'; irm https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/windows-setup.ps1 | iex
#
# It never downloads or copies Morrowind's own game files.

$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
$ProgressPreference = 'SilentlyContinue'

$ServerAddress = 'mcgraw-sears.tun.ply.gg'
$ServerPort = 44277
$Tes3mpUrl = 'https://github.com/TES3MP/TES3MP/releases/download/tes3mp-0.8.1/tes3mp.Win64.release.0.8.1.zip'
$Tes3mpSha = '72d35d574689e698196855c80e27bf79a86a591c2a7d42dddd03de0c597e2bad'
$PlayUrl = 'https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/windows-play.ps1'
$VcUrl = 'https://aka.ms/vs/17/release/vc_redist.x64.exe'

$Install = Join-Path $env:USERPROFILE 'Games\TES3MP'
$CfgDir = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\OpenMW'
$Masters = @('Morrowind.esm', 'Tribunal.esm', 'Bloodmoon.esm')
$Bsas = @('Morrowind.bsa', 'Tribunal.bsa', 'Bloodmoon.bsa')
$Crc = @{ 'morrowind.esm' = @('7B6AF5B9', '34282D67'); 'tribunal.esm' = @('F481F334', '211329EF'); 'bloodmoon.esm' = @('43DD2132', '9EB62F26') }

function Say($m, $c = 'White') { Write-Host $m -ForegroundColor $c }
function Fail($m) { Say ''; Say "PROBLEM: $m" Red; Say ''; Read-Host 'Press Enter to close' | Out-Null; throw $m }
function CfgPath($p) { return '"' + $p.Replace('&', '&&').Replace('"', '&"') + '"' }
function Utf8NoBom { return (New-Object Text.UTF8Encoding $false) }

function Set-IniValues($path, $section, $values) {
    $lines = New-Object System.Collections.Generic.List[string]
    if (Test-Path -LiteralPath $path) { foreach ($l in [IO.File]::ReadAllLines($path)) { $lines.Add($l) } }
    $done = @{}; $cur = $null; $end = -1
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $t = $lines[$i].Trim()
        if ($t.StartsWith('[') -and $t.EndsWith(']')) { $cur = $t.Substring(1, $t.Length - 2).Trim(); if ($cur -eq $section) { $end = $i + 1 }; continue }
        if ($cur -ne $section) { continue }
        if ($t.Length -gt 0) { $end = $i + 1 }
        $eq = $t.IndexOf('='); if ($eq -lt 0 -or $t.StartsWith('#')) { continue }
        $k = $t.Substring(0, $eq).Trim()
        foreach ($key in @($values.Keys)) { if ($key -eq $k) { $lines[$i] = "$key = " + $values[$key]; $done[$key] = $true } }
    }
    $missing = @(); foreach ($key in @($values.Keys)) { if (-not $done.ContainsKey($key)) { $missing += "$key = " + $values[$key] } }
    if ($missing.Count -gt 0) {
        if ($end -ge 0) { $lines.InsertRange($end, [string[]]$missing) }
        else { if ($lines.Count -gt 0 -and $lines[$lines.Count - 1].Trim().Length -gt 0) { $lines.Add('') }; $lines.Add("[$section]"); foreach ($m in $missing) { $lines.Add($m) } }
    }
    [IO.File]::WriteAllText($path, ($lines -join "`r`n") + "`r`n", (Utf8NoBom))
}

function Get-Crc32($path) {
    # PowerShell loops over 80 MB are slow; use a tiny C# helper instead. Returns 8 hex digits.
    if (-not ('MMCrc' -as [type])) {
        Add-Type -TypeDefinition @'
public static class MMCrc {
    public static string Of(string path) {
        uint[] t = new uint[256];
        for (uint i = 0; i < 256; i++) { uint c = i; for (int k = 0; k < 8; k++) c = ((c & 1) != 0) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1); t[i] = c; }
        uint r = 0xFFFFFFFFu; byte[] buf = new byte[1 << 20];
        using (System.IO.FileStream fs = System.IO.File.OpenRead(path)) { int n; while ((n = fs.Read(buf, 0, buf.Length)) > 0) for (int i = 0; i < n; i++) r = t[(r ^ buf[i]) & 0xFF] ^ (r >> 8); }
        return (r ^ 0xFFFFFFFFu).ToString("X8");
    }
}
'@
    }
    return [MMCrc]::Of($path)
}

function Find-Morrowind {
    $cands = New-Object System.Collections.Generic.List[string]
    $steam = @()
    foreach ($k in @('HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam', 'HKLM:\SOFTWARE\Valve\Steam')) {
        try { $v = Get-ItemProperty -Path $k -ErrorAction Stop; if ($v.SteamPath) { $steam += ($v.SteamPath -replace '/', '\') }; if ($v.InstallPath) { $steam += $v.InstallPath } } catch { }
    }
    foreach ($s in ($steam | Select-Object -Unique)) {
        $cands.Add((Join-Path $s 'steamapps\common\Morrowind'))
        $vdf = Join-Path $s 'steamapps\libraryfolders.vdf'
        if (Test-Path -LiteralPath $vdf) {
            foreach ($mm in [regex]::Matches((Get-Content -Raw -LiteralPath $vdf), '"path"\s+"([^"]+)"')) { $cands.Add((Join-Path ($mm.Groups[1].Value -replace '\\\\', '\') 'steamapps\common\Morrowind')) }
        }
    }
    foreach ($k in @('HKLM:\SOFTWARE\WOW6432Node\GOG.com\Games', 'HKLM:\SOFTWARE\GOG.com\Games')) {
        try { Get-ChildItem $k -ErrorAction Stop | ForEach-Object { $p = Get-ItemProperty $_.PSPath; if ("$($p.gameName)" -match 'Morrowind' -and $p.path) { $cands.Add($p.path) } } } catch { }
    }
    foreach ($k in @('HKLM:\SOFTWARE\WOW6432Node\Bethesda Softworks\Morrowind', 'HKLM:\SOFTWARE\Bethesda Softworks\Morrowind')) {
        try { $p = (Get-ItemProperty $k -ErrorAction Stop).'Installed Path'; if ($p) { $cands.Add($p) } } catch { }
    }
    # any installer that registered itself (disc, GOG offline installer, etc.)
    foreach ($k in @('HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall', 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall', 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall')) {
        try { Get-ChildItem $k -ErrorAction Stop | ForEach-Object { $p = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue; if ("$($p.DisplayName)" -match 'Morrowind' -and $p.InstallLocation) { $cands.Add($p.InstallLocation) } } } catch { }
    }
    foreach ($root in @(${env:ProgramFiles(x86)}, $env:ProgramFiles)) { if ($root) { $cands.Add("$root\Steam\steamapps\common\Morrowind"); $cands.Add("$root\GOG Galaxy\Games\Morrowind"); $cands.Add("$root\Bethesda Softworks\Morrowind") } }
    foreach ($d in (Get-PSDrive -PSProvider FileSystem -ErrorAction SilentlyContinue)) { $cands.Add("$($d.Root)GOG Games\Morrowind"); $cands.Add("$($d.Root)SteamLibrary\steamapps\common\Morrowind"); $cands.Add("$($d.Root)Games\Morrowind"); $cands.Add("$($d.Root)Morrowind"); $cands.Add("$($d.Root)Program Files (x86)\Bethesda Softworks\Morrowind")
        foreach ($x in @('XboxGames', 'Program Files\ModifiableWindowsApps')) { $xd = "$($d.Root)$x"; if (Test-Path -LiteralPath $xd) { Get-ChildItem -LiteralPath $xd -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match 'Morrowind' } | ForEach-Object { $cands.Add($_.FullName); $cands.Add((Join-Path $_.FullName 'Content')) } } } }
    foreach ($c in $cands) { $n = Resolve-GameDir $c; if ($n) { return $n } }
    return $null
}

function Resolve-GameDir($p) {
    if (-not $p) { return $null }
    $p = $p.Trim().Trim('"').TrimEnd('\')
    try {
        if ((Split-Path $p -Leaf) -eq 'Data Files' -and (Test-Path -LiteralPath (Join-Path $p 'Morrowind.esm'))) { return (Split-Path $p) }
        if (Test-Path -LiteralPath (Join-Path $p 'Data Files\Morrowind.esm')) { return $p }
    } catch { }
    return $null
}

# ------------------------------------------------------------------ start
$host.UI.RawUI.WindowTitle = 'Morrowind Multiplayer setup'
Clear-Host
Say '=================================================' Yellow
Say '   MORROWIND MULTIPLAYER SETUP (TES3MP 0.8.1)' Yellow
Say '=================================================' Yellow
Say ''
Say 'This sets everything up. Just answer the questions.'
Say ''

# 1) Morrowind
Say '[1/6] Looking for Morrowind...' Cyan
$game = Find-Morrowind
while (-not $game) {
    Say "Couldn't find Morrowind by itself. That's OK for GOG, disc or copied installs." Yellow
    Say "A window will open: pick your Morrowind folder (the one with 'Data Files' inside). Picking 'Data Files' itself works too."
    Add-Type -AssemblyName System.Windows.Forms
    $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
    $dlg.Description = 'Pick your Morrowind folder (it contains "Data Files")'
    if ($dlg.ShowDialog() -ne 'OK') { Fail 'Setup needs your own copy of Morrowind with Tribunal and Bloodmoon. Install it (Steam or GOG), start it once, then run this again.' }
    $game = Resolve-GameDir $dlg.SelectedPath
    if (-not $game) { Say "That folder doesn't have Data Files\Morrowind.esm. Try again." Red }
}
$df = Join-Path $game 'Data Files'
Say "  Found: $game" Green
$miss = @($Masters + $Bsas | Where-Object { -not (Test-Path -LiteralPath (Join-Path $df $_)) })
if ($miss.Count -gt 0) { Fail ('Morrowind is missing: ' + ($miss -join ', ') + '. You need the Game of the Year edition (with Tribunal and Bloodmoon).') }
$hits = @(0, 0)
foreach ($mf in $Masters) { $c = Get-Crc32 (Join-Path $df $mf); $k = $Crc[$mf.ToLower()]; if ($c -eq $k[0]) { $hits[0]++ }; if ($c -eq $k[1]) { $hits[1]++ } }
$edition = if ($hits[0] -eq 3) { 'English' } elseif ($hits[1] -eq 3) { 'Russian' } else { 'unknown' }
if ($edition -eq 'unknown') {
    Say "  Your Morrowind isn't the English or Russian Game of the Year version, so the server may refuse you." Red
    if ((Read-Host '  Continue anyway? (y/n)') -notmatch '^[yY]') { Fail 'Stopped.' }
} else { Say "  $edition edition. The server accepts it." Green }
$enc = if ($edition -eq 'Russian') { 'win1251' } else { 'win1252' }

# 2) password
Say ''
Say '[2/6] Server password' Cyan
$pw = ''
while (-not $pw) { $pw = (Read-Host '  Type the server password (ask whoever sent you this) and press Enter').Trim() }

# 3) screen
Say ''
Say '[3/6] Your screen' Cyan
if (-not ('MMDpi' -as [type])) {
    Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
public static class MMDpi { [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); }
'@
}
try { [void][MMDpi]::SetProcessDPIAware() } catch { }
Add-Type -AssemblyName System.Windows.Forms
$screens = @([System.Windows.Forms.Screen]::AllScreens | Sort-Object @{ e = { -not $_.Primary } }, @{ e = { $_.Bounds.X } })
$pick = 0
if ($screens.Count -gt 1) {
    for ($i = 0; $i -lt $screens.Count; $i++) {
        $s = $screens[$i]; $tag = if ($s.Primary) { ' (main screen)' } else { '' }
        Say ("  {0}) {1} x {2}{3}" -f ($i + 1), $s.Bounds.Width, $s.Bounds.Height, $tag)
    }
    $a = Read-Host '  Which screen will you play on? Type its number and press Enter (just Enter = main screen)'
    $n = 0; if ([int]::TryParse($a, [ref]$n) -and $n -ge 1 -and $n -le $screens.Count) { $pick = $n - 1 }
}
$scr = $screens[$pick]
$w = $scr.Bounds.Width; $h = $scr.Bounds.Height
$scale = if ($h -ge 2880) { 2.5 } elseif ($h -ge 2160) { 2.0 } elseif ($h -ge 1440) { 1.5 } else { 1.0 }
Say ("  Fullscreen {0} x {1}, menu size {2}x" -f $w, $h, $scale) Green

# 4) Visual C++ runtime
Say ''
Say '[4/6] Checking the Microsoft Visual C++ runtime...' Cyan
$vcOk = $false
try { $vcOk = ((Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64' -ErrorAction Stop).Installed -eq 1) -and (Test-Path "$env:WINDIR\System32\vcruntime140_1.dll") } catch { }
if (-not $vcOk) {
    Say '  Installing it from Microsoft. If Windows asks "Do you want to allow this app to make changes", click Yes.' Yellow
    $vc = Join-Path $env:TEMP 'vc_redist.x64.exe'
    Invoke-WebRequest -UseBasicParsing -Uri $VcUrl -OutFile $vc
    try { $p = Start-Process -FilePath $vc -ArgumentList '/install', '/passive', '/norestart' -Verb RunAs -Wait -PassThru; Say ("  Done (code {0})." -f $p.ExitCode) Green }
    catch { Say '  Skipped. If the game will not start later, install "Visual C++ Redistributable x64" from microsoft.com.' Red }
} else { Say '  Already installed.' Green }

# 5) TES3MP
Say ''
Say '[5/6] Downloading TES3MP (about 62 MB)...' Cyan
[void](New-Item -ItemType Directory -Force -Path $Install)
$zip = Join-Path $env:TEMP 'tes3mp.Win64.release.0.8.1.zip'
if (-not ((Test-Path $zip) -and ((Get-FileHash $zip -Algorithm SHA256).Hash.ToLower() -eq $Tes3mpSha))) {
    Invoke-WebRequest -UseBasicParsing -Uri $Tes3mpUrl -OutFile $zip
    if ((Get-FileHash $zip -Algorithm SHA256).Hash.ToLower() -ne $Tes3mpSha) { Remove-Item -Force $zip; Fail 'The TES3MP download was damaged. Run this again.' }
}
Say '  Unpacking...'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = [IO.Path]::GetFullPath($Install).TrimEnd('\') + '\'
$z = [IO.Compression.ZipFile]::OpenRead($zip)
try {
    foreach ($e in $z.Entries) {
        $t = [IO.Path]::GetFullPath((Join-Path $Install ($e.FullName -replace '/', '\')))
        if (-not $t.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) { continue }
        if ($e.FullName.EndsWith('/')) { [void](New-Item -ItemType Directory -Force -Path $t); continue }
        [void](New-Item -ItemType Directory -Force -Path (Split-Path $t))
        [IO.Compression.ZipFileExtensions]::ExtractToFile($e, $t, $true)
    }
} finally { $z.Dispose() }
if (-not (Test-Path (Join-Path $Install 'tes3mp.exe'))) { Fail 'Unpacking failed. Close the game if it is running and run this again.' }
Say "  Installed in $Install" Green

# 6) configuration
Say ''
Say '[6/6] Setting everything up...' Cyan
[void](New-Item -ItemType Directory -Force -Path $CfgDir)
$cfg = Join-Path $CfgDir 'openmw.cfg'
$keep = @()
if (Test-Path -LiteralPath $cfg) {
    Copy-Item -LiteralPath $cfg -Destination ($cfg + '.backup-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
    foreach ($l in [IO.File]::ReadAllLines($cfg)) {
        $k = $l.Split('=')[0].Trim().ToLower()
        if (@('data', 'data-local', 'content', 'fallback-archive', 'encoding') -contains $k -or $l.StartsWith('# Morrowind Multiplayer') -or $l.StartsWith('# TES3MP Friend Setup') -or $l.StartsWith('# Mods from the server')) { continue }
        $keep += $l
    }
}
function Write-BaseCfg {
    $lines = @($keep) + @('# Morrowind Multiplayer: Morrowind data', ('data=' + (CfgPath $df))) + @($Bsas | ForEach-Object { "fallback-archive=$_" }) + @($Masters | ForEach-Object { "content=$_" }) + @("encoding=$enc")
    [IO.File]::WriteAllText($cfg, ($lines -join "`r`n") + "`r`n", (Utf8NoBom))
}
Write-BaseCfg
$ini = Join-Path $game 'Morrowind.ini'
if (Test-Path -LiteralPath $ini) {
    try {
        $p = Start-Process -FilePath (Join-Path $Install 'openmw-iniimporter.exe') -ArgumentList @('--ini', "`"$ini`"", '--cfg', "`"$cfg`"", '--no-archives', '--encoding', $enc) -WorkingDirectory $Install -NoNewWindow -Wait -PassThru
        if ($p.ExitCode -eq 0) { Say '  Imported Morrowind.ini settings.' } else { Say '  (Morrowind.ini import skipped; defaults are fine.)' }
    } catch { Say '  (Morrowind.ini import skipped; defaults are fine.)' }
    # put our data/content lines back exactly
    $keep = @()
    foreach ($l in [IO.File]::ReadAllLines($cfg)) { $k = $l.Split('=')[0].Trim().ToLower(); if (@('data', 'data-local', 'content', 'fallback-archive', 'encoding') -contains $k -or $l.StartsWith('# Morrowind Multiplayer')) { continue }; $keep += $l }
    Write-BaseCfg
}

# settings.cfg: screen + medium graphics
$set = Join-Path $CfgDir 'settings.cfg'
if (Test-Path -LiteralPath $set) { Copy-Item -LiteralPath $set -Destination ($set + '.backup-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
Set-IniValues $set 'Video' ([ordered]@{ 'resolution x' = "$w"; 'resolution y' = "$h"; 'fullscreen' = 'true'; 'window border' = 'true'; 'screen' = "$pick"; 'antialiasing' = '2' })
Set-IniValues $set 'GUI' ([ordered]@{ 'scaling factor' = $scale.ToString('0.0', [Globalization.CultureInfo]::InvariantCulture) })
Set-IniValues $set 'Shaders' ([ordered]@{ 'force shaders' = 'true'; 'force per pixel lighting' = 'true'; 'clamp lighting' = 'false'; 'auto use object normal maps' = 'true'; 'auto use object specular maps' = 'true'; 'auto use terrain normal maps' = 'true'; 'auto use terrain specular maps' = 'true'; 'apply lighting to environment maps' = 'true'; 'radial fog' = 'true'; 'lighting method' = 'shaders'; 'antialias alpha test' = 'true' })
Set-IniValues $set 'Terrain' ([ordered]@{ 'distant terrain' = 'true'; 'object paging' = 'true' })
Set-IniValues $set 'Fog' ([ordered]@{ 'use distant fog' = 'true' })
Set-IniValues $set 'General' ([ordered]@{ 'anisotropy' = '16'; 'texture mipmap' = 'linear' })
Set-IniValues $set 'Water' ([ordered]@{ 'shader' = 'true'; 'refraction' = 'false'; 'reflection detail' = '2' })
Set-IniValues $set 'Camera' ([ordered]@{ 'viewing distance' = '14336' })
Set-IniValues $set 'Shadows' ([ordered]@{ 'enable shadows' = 'true'; 'actor shadows' = 'true'; 'player shadows' = 'true'; 'terrain shadows' = 'false'; 'object shadows' = 'false'; 'enable indoor shadows' = 'false'; 'shadow map resolution' = '1024'; 'maximum shadow map distance' = '4096' })

# server + password
Set-IniValues (Join-Path $Install 'tes3mp-client-default.cfg') 'General' ([ordered]@{ destinationAddress = $ServerAddress; port = "$ServerPort"; password = $pw })

# launcher + shortcuts
$play = Join-Path $Install 'play.ps1'
Invoke-WebRequest -UseBasicParsing -Uri $PlayUrl -OutFile $play
$psExe = Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
$shell = New-Object -ComObject WScript.Shell
$targets = @((Join-Path ([Environment]::GetFolderPath('Desktop')) 'Morrowind Multiplayer.lnk'))
$sm = Join-Path ([Environment]::GetFolderPath('Programs')) 'Morrowind Multiplayer'
[void](New-Item -ItemType Directory -Force -Path $sm)
$targets += (Join-Path $sm 'Morrowind Multiplayer.lnk')
foreach ($lnk in $targets) {
    $sc = $shell.CreateShortcut($lnk)
    $sc.TargetPath = $psExe
    $sc.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + $play + '"'
    $sc.WorkingDirectory = $Install
    $sc.IconLocation = (Join-Path $Install 'tes3mp.exe') + ',0'
    $sc.Description = 'Join the Morrowind multiplayer server'
    $sc.Save()
}
# the custom client (the one to play with): same launcher with -Custom. It installs beside the normal game.
$testTargets = @((Join-Path ([Environment]::GetFolderPath('Desktop')) 'Morrowind Multiplayer (Test Client).lnk'), (Join-Path $sm 'Morrowind Multiplayer (Test Client).lnk'))
foreach ($lnk in $testTargets) {
    try {
        $sc = $shell.CreateShortcut($lnk)
        $sc.TargetPath = $psExe
        $sc.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + $play + '" -Custom'
        $sc.WorkingDirectory = $Install
        $sc.IconLocation = (Join-Path $Install 'tes3mp.exe') + ',0'
        $sc.Description = 'Join the Morrowind multiplayer server with the custom client'
        $sc.Save()
    } catch { }
}
Say '  Made two icons on your desktop and in the Start menu:' Green
Say '    "Morrowind Multiplayer (Test Client)" - play with this one.' Green
Say '    "Morrowind Multiplayer" - the plain game, a spare in case the other one gives trouble.' Green

Say ''
Say '=================================================' Yellow
Say '   ALL DONE!' Green
Say '=================================================' Yellow
Say ''
Say 'To play: double-click "Morrowind Multiplayer (Test Client)" on your desktop.'
Say 'The first time it downloads the server mods (about 330 MB), then the game starts.'
Say 'In game: make up a character name and a password (remember it!). You have 60 seconds.'
Say 'If Windows Firewall asks about tes3mp.exe, click Allow. Press Y to chat.'
Say ''
$a = Read-Host 'Press Enter to play now (or type N and Enter to close)'
if ($a -notmatch '^[nN]') { Start-Process -FilePath $psExe -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$play`"", '-Custom' -WorkingDirectory $Install }
