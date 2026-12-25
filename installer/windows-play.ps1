# Morrowind Multiplayer launcher for Windows (installed by windows-setup.ps1).
# Every time you play: syncs the server's mods and server address from the mod list, then starts TES3MP.
# Plain PowerShell 5.1, nothing to install.

$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
$ProgressPreference = 'SilentlyContinue'   # makes Invoke-WebRequest much faster on PowerShell 5.1

$ManifestUrl = 'https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/manifest.json'
$Install = Join-Path $env:USERPROFILE 'Games\TES3MP'
$Mods = Join-Path $Install 'mods'
$Pack = Join-Path $Mods 'pack'
$CfgDir = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\OpenMW'
$StateFile = Join-Path $Mods '.state-ps.json'
$LogFile = Join-Path $Install 'launcher-log.txt'
$NameFile = Join-Path $Install 'player-name.txt'
$NamesUrl = 'https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/names.json'
$MadeFile = Join-Path $Install 'new-names.txt'   # characters made from this PC (the server's list can lag a few minutes)
$PlayUrl = 'https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/windows-play.ps1'
$Masters = @('Morrowind.esm', 'Tribunal.esm', 'Bloodmoon.esm')
$Bsas = @('Morrowind.bsa', 'Tribunal.bsa', 'Bloodmoon.bsa')

function Log($m) {
    $line = (Get-Date -Format 'HH:mm:ss') + ' ' + $m
    Write-Host $line
    try { Add-Content -Path $LogFile -Value $line } catch { }
}

function CfgPath($p) { return '"' + $p.Replace('&', '&&').Replace('"', '&"') + '"' }

function Sha256($p) { return (Get-FileHash -Algorithm SHA256 -LiteralPath $p).Hash.ToLower() }

function Get-File($url, $dest, $label) {
    Log "Downloading $label ..."
    $tmp = "$dest.part"
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $tmp -Headers @{ 'User-Agent' = 'TES3MP-Friend-Setup-PS/1.0' }
    Move-Item -Force -LiteralPath $tmp -Destination $dest
}

function Set-IniValues($path, $section, $values) {
    # Sets key = value inside [section], keeping everything else.
    $lines = New-Object System.Collections.Generic.List[string]
    if (Test-Path -LiteralPath $path) { foreach ($l in [IO.File]::ReadAllLines($path)) { $lines.Add($l) } }
    $done = @{}
    $cur = $null; $end = -1
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $t = $lines[$i].Trim()
        if ($t.StartsWith('[') -and $t.EndsWith(']')) { $cur = $t.Substring(1, $t.Length - 2).Trim(); if ($cur -eq $section) { $end = $i + 1 }; continue }
        if ($cur -ne $section) { continue }
        if ($t.Length -gt 0) { $end = $i + 1 }
        $eq = $t.IndexOf('=')
        if ($eq -lt 0 -or $t.StartsWith('#')) { continue }
        $k = $t.Substring(0, $eq).Trim()
        foreach ($key in @($values.Keys)) {
            if ($key -eq $k) { $lines[$i] = "$key = " + $values[$key]; $done[$key] = $true }
        }
    }
    $missing = @()
    foreach ($key in @($values.Keys)) { if (-not $done.ContainsKey($key)) { $missing += "$key = " + $values[$key] } }
    if ($missing.Count -gt 0) {
        if ($end -ge 0) { $lines.InsertRange($end, [string[]]$missing) }
        else {
            if ($lines.Count -gt 0 -and $lines[$lines.Count - 1].Trim().Length -gt 0) { $lines.Add('') }
            $lines.Add("[$section]"); foreach ($m in $missing) { $lines.Add($m) }
        }
    }
    [IO.File]::WriteAllText($path, ($lines -join "`r`n") + "`r`n", (New-Object Text.UTF8Encoding $false))
}

function Get-State {
    if (Test-Path -LiteralPath $StateFile) {
        try { return (Get-Content -Raw -LiteralPath $StateFile | ConvertFrom-Json) } catch { }
    }
    return [pscustomobject]@{ files = [pscustomobject]@{}; dirs = [pscustomobject]@{}; graphics = $null }
}

function Set-Prop($obj, $name, $value) {
    if ($obj.PSObject.Properties[$name]) { $obj.$name = $value } else { $obj | Add-Member -NotePropertyName $name -NotePropertyValue $value }
}

function Save-State($st) {
    [IO.File]::WriteAllText($StateFile, ($st | ConvertTo-Json -Depth 6), (New-Object Text.UTF8Encoding $false))
}

function Find-DataRoot($dir, $depth) {
    $names = @('meshes', 'textures', 'icons', 'bookart', 'sound', 'music', 'fonts', 'splash', 'video', 'shaders')
    $subdirs = @(Get-ChildItem -LiteralPath $dir -Directory -ErrorAction SilentlyContinue)
    $files = @(Get-ChildItem -LiteralPath $dir -File -ErrorAction SilentlyContinue)
    foreach ($d in $subdirs) { if ($names -contains $d.Name.ToLower()) { return $dir } }
    foreach ($f in $files) { if (@('.esp', '.esm', '.omwaddon', '.bsa') -contains $f.Extension.ToLower()) { return $dir } }
    if ($depth -ge 3) { return $null }
    foreach ($d in ($subdirs | Sort-Object Name)) {
        if ($d.Name.StartsWith('.')) { continue }
        $r = Find-DataRoot $d.FullName ($depth + 1)
        if ($r) { return $r }
    }
    return $null
}

function Expand-Mod($archive, $dest) {
    $fs = [IO.File]::OpenRead($archive); $h = New-Object byte[] 4; [void]$fs.Read($h, 0, 4); $fs.Close()
    if ($h[0] -eq 0x50 -and $h[1] -eq 0x4B) {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $sep = [IO.Path]::DirectorySeparatorChar
        $root = [IO.Path]::GetFullPath($dest).TrimEnd($sep) + $sep
        $z = [IO.Compression.ZipFile]::OpenRead($archive)
        try {
            foreach ($e in $z.Entries) {
                $target = [IO.Path]::GetFullPath((Join-Path $dest ($e.FullName.Replace('/', $sep).Replace('\', $sep))))
                if (-not $target.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) { continue }
                if ($e.FullName.EndsWith('/') -or $e.FullName.EndsWith('\')) { [void](New-Item -ItemType Directory -Force -Path $target); continue }
                [void](New-Item -ItemType Directory -Force -Path (Split-Path $target))
                [IO.Compression.ZipFileExtensions]::ExtractToFile($e, $target, $true)
            }
        } finally { $z.Dispose() }
    } elseif ($h[0] -eq 0x37 -and $h[1] -eq 0x7A) {
        $seven = @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
        if (-not $seven) { throw 'This mod is a .7z file. Install 7-Zip from 7-zip.org, then start the game again.' }
        & $seven x -y "-o$dest" $archive | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "7-Zip couldn't unpack $archive" }
    } else { throw "Unknown archive type: $archive" }
}

function Sync-Mods {
    Log 'Checking for mod updates...'
    $json = (Invoke-WebRequest -UseBasicParsing -Uri ($ManifestUrl + '?t=' + [DateTime]::UtcNow.Ticks) -Headers @{ 'Cache-Control' = 'no-cache' }).Content
    $m = $json | ConvertFrom-Json
    $script:Manifest = $m
    $base = $m.baseUrl
    if (-not $base) { $base = $ManifestUrl.Substring(0, $ManifestUrl.LastIndexOf('/') + 1) }
    if (-not $base.EndsWith('/')) { $base += '/' }
    Log ('Mod list version ' + $m.version)

    # server address (password is never in the public list; the saved one is kept)
    if ($m.server -and $m.server.address) {
        $vals = [ordered]@{ destinationAddress = [string]$m.server.address; port = [string]$(if ($m.server.port) { $m.server.port } else { 25565 }) }
        if ($m.server.PSObject.Properties['password']) { $vals['password'] = [string]$m.server.password }
        Set-IniValues (Join-Path $Install 'tes3mp-client-default.cfg') 'General' $vals
        Log ('Server: ' + $m.server.address + ':' + $vals.port)
    }

    [void](New-Item -ItemType Directory -Force -Path $Pack)
    $st = Get-State

    # loose files
    $wanted = @{}
    foreach ($f in @($m.files)) {
        if (-not $f) { continue }
        $rel = ([string]$f.name) -replace '/', '\'
        if ($rel.Contains('..') -or $rel.Contains(':')) { throw "Unsafe file name: $rel" }
        $wanted[$rel.ToLower()] = $true
        $local = Join-Path $Pack $rel
        if ((Test-Path -LiteralPath $local) -and ((Sha256 $local) -eq $f.sha256.ToLower())) { continue }
        [void](New-Item -ItemType Directory -Force -Path (Split-Path $local))
        $url = if ($f.url) { $f.url } else { $base + ((([string]$f.name).Split('/') | ForEach-Object { [Uri]::EscapeDataString($_) }) -join '/') }
        Get-File $url "$local.dl" $f.name
        if ((Sha256 "$local.dl") -ne $f.sha256.ToLower()) { Remove-Item -Force "$local.dl"; throw ("Download of " + $f.name + " was damaged. Try again.") }
        Move-Item -Force -LiteralPath "$local.dl" -Destination $local
        Set-Prop $st.files $rel.ToLower() $rel
    }
    foreach ($p in @($st.files.PSObject.Properties)) {
        if (-not $wanted.ContainsKey($p.Name)) {
            Remove-Item -Force -ErrorAction SilentlyContinue -LiteralPath (Join-Path $Pack $p.Value)
            $st.files.PSObject.Properties.Remove($p.Name)
        }
    }

    # whole mod folders (zip / 7z)
    $dirs = @($m.dataDirs | Where-Object { $_ } | Sort-Object { [double]$_.order })
    $names = @{}
    foreach ($d in $dirs) {
        $name = [string]$d.name
        if ($name -match '[\\/:]' -or $name.StartsWith('.') -or $name -eq 'pack' -or $name -eq 'extras') { throw "Bad folder name in the mod list: $name" }
        $names[$name.ToLower()] = $true
        $fp = (@($d.files) | ForEach-Object { $_.name + ':' + $_.sha256 }) -join ','
        $fp += '|' + ((@($d.subdirs) | Where-Object { $_ }) -join ',')
        $target = Join-Path $Mods $name
        $have = $null; if ($st.dirs.PSObject.Properties[$name]) { $have = $st.dirs.$name }
        if ((Test-Path -LiteralPath $target) -and $have -eq $fp) { continue }
        Log "Installing mod folder $name (this can take a few minutes the first time)"
        $staging = "$target.new"
        if (Test-Path -LiteralPath $staging) { Remove-Item -Recurse -Force -LiteralPath $staging }
        [void](New-Item -ItemType Directory -Force -Path $staging)
        foreach ($f in @($d.files)) {
            $url = if ($f.url) { $f.url } else { $base + ((([string]$f.name).Split('/') | ForEach-Object { [Uri]::EscapeDataString($_) }) -join '/') }
            $tmp = Join-Path $Mods ('.download-' + [IO.Path]::GetFileName(([string]$f.name).Replace('/', '\')))
            Get-File $url $tmp ($name + ' (' + [math]::Round($f.size / 1MB) + ' MB)')
            if ((Sha256 $tmp) -ne $f.sha256.ToLower()) { Remove-Item -Force $tmp; throw ("Download of " + $f.name + " was damaged. Try again.") }
            $fs = [IO.File]::OpenRead($tmp); $h = New-Object byte[] 2; [void]$fs.Read($h, 0, 2); $fs.Close()
            if (($h[0] -eq 0x50 -and $h[1] -eq 0x4B) -or ($h[0] -eq 0x37 -and $h[1] -eq 0x7A)) {
                Log "Unpacking $name ..."
                Expand-Mod $tmp $staging
            } else {
                $dst = Join-Path $staging (([string]$f.name) -replace '/', '\')
                [void](New-Item -ItemType Directory -Force -Path (Split-Path $dst))
                Copy-Item -Force -LiteralPath $tmp -Destination $dst
            }
            Remove-Item -Force -LiteralPath $tmp
        }
        if (-not (Get-ChildItem -LiteralPath $staging -Recurse -File | Select-Object -First 1)) { throw "Mod folder $name came out empty. Try again." }
        if (Test-Path -LiteralPath $target) { Remove-Item -Recurse -Force -LiteralPath $target }
        Move-Item -LiteralPath $staging -Destination $target
        Set-Prop $st.dirs $name $fp
        Save-State $st
    }
    foreach ($p in @($st.dirs.PSObject.Properties)) {
        if (-not $names.ContainsKey($p.Name.ToLower())) {
            Remove-Item -Recurse -Force -ErrorAction SilentlyContinue -LiteralPath (Join-Path $Mods $p.Name)
            $st.dirs.PSObject.Properties.Remove($p.Name)
        }
    }
    Save-State $st

    # load order in openmw.cfg
    $cfg = Join-Path $CfgDir 'openmw.cfg'
    $prefix = (CfgPath $Mods).TrimEnd('"')
    $out = New-Object System.Collections.Generic.List[string]
    foreach ($l in [IO.File]::ReadAllLines($cfg)) {
        $k = $l.Split('=')[0].Trim().ToLower()
        if ($k -eq 'content' -or $k -eq 'fallback-archive' -or $l.StartsWith('# Mods from the server')) { continue }
        if ($k -eq 'data' -and $l.IndexOf($prefix, [StringComparison]::OrdinalIgnoreCase) -ge 0) { continue }
        $out.Add($l)
    }
    $out.Add('# Mods from the server (managed by play.ps1)')
    foreach ($d in $dirs) {
        $dir = Join-Path $Mods $d.name
        $subs = @($d.subdirs | Where-Object { $_ })
        if ($subs.Count -gt 0) { foreach ($s in $subs) { $p = Join-Path $dir ($s -replace '/', '\'); if (Test-Path -LiteralPath $p) { $out.Add('data=' + (CfgPath $p)) } } }
        else { $r = Find-DataRoot $dir 0; if (-not $r) { $r = $dir }; $out.Add('data=' + (CfgPath $r)) }
    }
    $out.Add('data=' + (CfgPath $Pack))
    foreach ($a in ($Bsas + @($m.archives | Where-Object { $_ }))) { $out.Add("fallback-archive=$a") }
    $seen = @{}
    foreach ($c in ($Masters + @($m.loadOrder | Where-Object { $_ }))) { if (-not $seen.ContainsKey($c.ToLower())) { $seen[$c.ToLower()] = $true; $out.Add("content=$c") } }
    [IO.File]::WriteAllText($cfg, ($out -join "`r`n") + "`r`n", (New-Object Text.UTF8Encoding $false))
    Log 'Mods are up to date.'
}

# ---- Custom client (test build) -------------------------------------------------------------------------------
# The custom client is a separate copy in custom\<build>. The stock tes3mp.exe is never touched. It is only used when
# the game is started with the "Test Client" shortcut (play.ps1 -Custom) and the mod list names a client build.
$CustomRoot = Join-Path $Install 'custom'
$UseCustom = ($args -contains '-Custom') -or ($env:MM_CUSTOM -eq '1')

function Sync-Client {
    $m = $script:Manifest
    if (-not $m -or -not $m.client -or -not $m.client.windows) { return $null }
    $build = [string]$m.client.build
    $w = $m.client.windows
    $dir = Join-Path $CustomRoot $build
    $marker = Join-Path $dir '.sha256'
    if ((Test-Path -LiteralPath $marker) -and ((Get-Content -Raw -LiteralPath $marker).Trim() -eq $w.sha256.ToLower()) -and (Test-Path -LiteralPath (Join-Path $dir 'tes3mp.exe'))) {
        return $dir
    }
    [void](New-Item -ItemType Directory -Force -Path $CustomRoot)
    $zip = Join-Path $CustomRoot "client-$build.zip"
    Get-File $w.url $zip "the test client (build $build)"
    if ((Sha256 $zip) -ne $w.sha256.ToLower()) { Remove-Item -Force $zip; throw 'The test client download was damaged. Try again.' }
    if (Test-Path -LiteralPath $dir) { Remove-Item -Recurse -Force -LiteralPath $dir }
    [void](New-Item -ItemType Directory -Force -Path $dir)
    Expand-Mod $zip $dir
    Remove-Item -Force -LiteralPath $zip
    [IO.File]::WriteAllText($marker, $w.sha256.ToLower())
    # keep this build and the one before it, so a bad build can fall back
    $keep = @(Get-ChildItem -LiteralPath $CustomRoot -Directory | Sort-Object LastWriteTime -Descending | Select-Object -First 2 | ForEach-Object { $_.FullName })
    foreach ($d in (Get-ChildItem -LiteralPath $CustomRoot -Directory)) { if ($keep -notcontains $d.FullName) { Remove-Item -Recurse -Force -LiteralPath $d.FullName -ErrorAction SilentlyContinue } }
    Log "Test client build $build is ready."
    return $dir
}

function Add-CustomShortcut {
    try {
        $lnk = Join-Path ([Environment]::GetFolderPath('Desktop')) 'Morrowind Multiplayer (Test Client).lnk'
        if (Test-Path -LiteralPath $lnk) { return }
        $sh = New-Object -ComObject WScript.Shell
        $s = $sh.CreateShortcut($lnk)
        $s.TargetPath = 'powershell.exe'
        $s.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + $PSCommandPath + '" -Custom'
        $s.WorkingDirectory = $Install
        $ico = Join-Path $Install 'tes3mp.exe'; if (Test-Path -LiteralPath $ico) { $s.IconLocation = $ico }
        $s.Save()
        Log 'Added the Test Client shortcut to the desktop.'
    } catch { Log ('Could not add the Test Client shortcut: ' + $_.Exception.Message) }
}

# ---- Graphics choice -------------------------------------------------------------------------------------------
# The "Morrowind Multiplayer (Graphics)" shortcut (play.ps1 -Graphics) lets each player pick how the game looks.
# Fast is for a slow PC: no shaders, shadows or far view. The choice is written to settings.cfg and kept.
function Get-GraphicsValues($preset) {
    $on = 'true'; if ($preset -eq 'fast') { $on = 'false' }
    $v = [ordered]@{}
    $v['Shaders'] = [ordered]@{ 'force shaders' = $on; 'force per pixel lighting' = $on; 'auto use object normal maps' = $on; 'auto use object specular maps' = $on; 'auto use terrain normal maps' = $on; 'auto use terrain specular maps' = $on; 'apply lighting to environment maps' = $on; 'radial fog' = $on; 'antialias alpha test' = $on; 'clamp lighting' = 'false' }
    $v['Terrain'] = [ordered]@{ 'distant terrain' = 'true'; 'object paging' = 'true' }
    $v['Fog'] = [ordered]@{ 'use distant fog' = 'true' }
    $v['General'] = [ordered]@{ 'anisotropy' = '16'; 'texture mipmap' = 'linear' }
    $v['Water'] = [ordered]@{ 'shader' = 'true' }
    $v['Camera'] = [ordered]@{}
    $v['Video'] = [ordered]@{}
    $v['Shadows'] = [ordered]@{}
    $noShadows = [ordered]@{ 'enable shadows' = 'false'; 'actor shadows' = 'false'; 'player shadows' = 'false'; 'terrain shadows' = 'false'; 'object shadows' = 'false'; 'enable indoor shadows' = 'false' }
    if ($preset -eq 'fast') {
        $v['Shaders']['clamp lighting'] = 'true'
        $v['Camera']['viewing distance'] = '7168'
        $v['Video']['antialiasing'] = '0'
        $v['General']['anisotropy'] = '4'
        $v['Water'] = [ordered]@{ 'shader' = 'false'; 'refraction' = 'false'; 'reflection detail' = '0' }
        $v['Terrain']['distant terrain'] = 'false'
        $v['Fog']['use distant fog'] = 'false'
        $v['Shadows'] = $noShadows
    } elseif ($preset -eq 'low') {
        $v['Camera']['viewing distance'] = '7168'
        $v['Video']['antialiasing'] = '0'
        $v['Water']['refraction'] = 'false'; $v['Water']['reflection detail'] = '1'
        $v['Terrain']['distant terrain'] = 'false'
        $v['Shadows'] = $noShadows
    } elseif ($preset -eq 'high') {
        $v['Camera']['viewing distance'] = '24576'
        $v['Video']['antialiasing'] = '2'; $v['Video']['vsync'] = 'true'
        $v['Water']['refraction'] = 'true'; $v['Water']['reflection detail'] = '3'
        $v['Shadows'] = [ordered]@{ 'enable shadows' = 'true'; 'actor shadows' = 'true'; 'player shadows' = 'true'; 'terrain shadows' = 'true'; 'object shadows' = 'true'; 'enable indoor shadows' = 'false'; 'shadow map resolution' = '2048'; 'maximum shadow map distance' = '8192' }
    } else {
        $v['Camera']['viewing distance'] = '14336'
        $v['Video']['antialiasing'] = '2'
        $v['Water']['refraction'] = 'false'; $v['Water']['reflection detail'] = '2'
        $v['Shadows'] = [ordered]@{ 'enable shadows' = 'true'; 'actor shadows' = 'true'; 'player shadows' = 'true'; 'terrain shadows' = 'false'; 'object shadows' = 'false'; 'enable indoor shadows' = 'false'; 'shadow map resolution' = '1024'; 'maximum shadow map distance' = '4096' }
    }
    return $v
}

function Set-Graphics($preset) {
    $set = Join-Path $CfgDir 'settings.cfg'
    if (-not (Test-Path -LiteralPath $CfgDir)) { New-Item -ItemType Directory -Force -Path $CfgDir | Out-Null }
    if (Test-Path -LiteralPath $set) { Copy-Item -Force -LiteralPath $set -Destination ($set + '.before-graphics') }
    $v = Get-GraphicsValues $preset
    foreach ($section in @($v.Keys)) {
        if ($v[$section].Count -gt 0) { Set-IniValues $set $section $v[$section] }
    }
    try { [IO.File]::WriteAllText((Join-Path $Install 'graphics-choice.txt'), $preset) } catch { }
    Log "Graphics set to $preset (player's own choice)"
}

# ---- who is playing: new or existing player, with the name checked against the server's list (names.json, hashes only)
function Get-NameKey($name) {
    # capital letters and extra spaces don't matter
    $norm = (@(("$name").ToLowerInvariant() -split '\s+') | Where-Object { $_ }) -join ' '
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $bytes = $sha.ComputeHash([Text.Encoding]::UTF8.GetBytes('mm-name:' + $norm)) } finally { $sha.Dispose() }
    return ((@($bytes) | ForEach-Object { $_.ToString('x2') }) -join '')
}

function Get-ServerNames {
    # the server's character names as a table of hashes, or nothing when the list can't be read (then nothing is checked)
    try {
        $json = (Invoke-WebRequest -UseBasicParsing -Uri ($NamesUrl + '?t=' + [DateTime]::UtcNow.Ticks) -Headers @{ 'Cache-Control' = 'no-cache' }).Content
        $doc = $json | ConvertFrom-Json
        $set = @{}
        foreach ($k in @($doc.sha256)) { if ($k) { $set[[string]$k] = $true } }
        if ($set.Count -gt 0) { return $set }
    } catch { Log ('Could not get the character list from the server, so the name is not checked this time: ' + $_.Exception.Message) }
    return $null
}

function Select-PlayerName($known) {
    # Returns the character name to type into the game ('' = let the game ask).
    $saved = ''
    try { if (Test-Path -LiteralPath $NameFile) { $saved = ([IO.File]::ReadAllText($NameFile)).Trim() } } catch { }
    $made = @{}
    try { if (Test-Path -LiteralPath $MadeFile) { foreach ($l in [IO.File]::ReadAllLines($MadeFile)) { if ($l.Trim()) { $made[$l.Trim()] = $true } } } } catch { }
    $onServer = { param($n) $k = Get-NameKey $n; return (($null -eq $known) -or $known.ContainsKey($k) -or $made.ContainsKey($k)) }
    Write-Host ''
    if ($saved -and ($null -ne $known) -and -not (& $onServer $saved)) {
        Write-Host "  The saved character name '$saved' is not on the server. Pick again." -ForegroundColor Red
        $saved = ''
    }
    while ($true) {
        Write-Host '  Who is playing?' -ForegroundColor Yellow
        if ($saved) {
            Write-Host "    Enter) Play as '$saved'"
            Write-Host '    1) I have a different character already'
        } else {
            Write-Host '    1) I already have a character'
        }
        Write-Host '    2) I am new: make a new character'
        $a = ("" + (Read-Host '  Type 1 or 2 and press Enter')).Trim()
        if (-not $a -and $saved) { return $saved }
        if ($a -ne '1' -and $a -ne '2') {
            # typed a name straight away, like the old launcher asked for: treat it as an existing character's name
            if ($a.Length -ge 2) { $typed = $a; $wantNew = $false } else { Write-Host '  Please type 1 or 2.' -ForegroundColor Red; continue }
        } else { $typed = $null; $wantNew = ($a -eq '2') }
        while ($true) {
            if ($typed) { $n = $typed; $typed = $null }
            elseif ($wantNew) { $n = "" + (Read-Host '  Make up a name for your NEW character (or just Enter to go back)') }
            else { $n = "" + (Read-Host '  Your character name, exactly as you made it (capital letters do not matter; just Enter to go back)') }
            $n = (@($n -split '\s+') | Where-Object { $_ }) -join ' '
            if (-not $n) { break }
            $there = (& $onServer $n)
            if ($wantNew -and ($null -ne $known) -and $there) {
                Write-Host "  There is already a character called '$n' on the server." -ForegroundColor Red
                $b = ("" + (Read-Host "  If '$n' is yours, type Y and Enter to play as it. Or just press Enter to pick another name")).Trim()
                if ($b -match '^[yY]') { $wantNew = $false } else { continue }
            } elseif (-not $wantNew -and -not $there) {
                Write-Host ''
                Write-Host "  WRONG NAME: there is no character called '$n' on the server." -ForegroundColor Red
                Write-Host '  Check the spelling and type it again.' -ForegroundColor Red
                $b = ("" + (Read-Host "  Press Enter to type the name again. (Only if you really want a NEW character called '$n', type NEW and Enter)")).Trim()
                if ($b -eq 'NEW' -or $b -eq 'new' -or $b -eq 'New') { $wantNew = $true } else { continue }
            }
            try {
                [IO.File]::WriteAllText($NameFile, $n)
                if ($wantNew) { $k = Get-NameKey $n; if (-not $made.ContainsKey($k)) { [IO.File]::AppendAllText($MadeFile, $k + "`r`n") } }
            } catch { }
            Write-Host ''
            if ($wantNew) {
                Write-Host "  New character '$n'. The game will ask you to create a password: remember it, you need it every time." -ForegroundColor Green
            } else {
                Write-Host "  Playing as '$n'. Type your password in the game." -ForegroundColor Green
                Write-Host '  If the game says the password is wrong, try again, or type quit as the password to leave.' -ForegroundColor Green
            }
            return $n
        }
    }
}
# ---- end of who is playing

function Show-GraphicsMenu {
    $names = @('fast', 'low', 'medium', 'high')
    Write-Host ''
    Write-Host '  Morrowind Multiplayer: how should the game look?' -ForegroundColor Yellow
    Write-Host '  Close the game first if it is open.'
    Write-Host ''
    Write-Host '    1) Fast    for a slow PC: no fancy lighting, shadows or far view'
    Write-Host '    2) Low     fancy lighting, no shadows, normal view'
    Write-Host '    3) Medium  what setup chose: shadows and a longer view'
    Write-Host '    4) High    prettiest, needs a strong graphics card'
    Write-Host ''
    $a = Read-Host '  Type a number and press Enter (or just Enter to change nothing)'
    $n = 0
    if (-not [int]::TryParse(("$a").Trim(), [ref]$n) -or $n -lt 1 -or $n -gt 4) { Write-Host '  Nothing changed.'; return }
    Set-Graphics $names[$n - 1]
    Write-Host ''
    Write-Host ('  Done: graphics set to ' + $names[$n - 1] + '. It takes effect the next time you start the game.') -ForegroundColor Green
    Read-Host '  Press Enter to close' | Out-Null
}

function Add-GraphicsShortcut {
    try {
        $lnk = Join-Path ([Environment]::GetFolderPath('Desktop')) 'Morrowind Multiplayer (Graphics).lnk'
        if (Test-Path -LiteralPath $lnk) { return }
        $sh = New-Object -ComObject WScript.Shell
        $s = $sh.CreateShortcut($lnk)
        $s.TargetPath = 'powershell.exe'
        $s.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + $PSCommandPath + '" -Graphics'
        $s.WorkingDirectory = $Install
        $ico = Join-Path $Install 'tes3mp.exe'; if (Test-Path -LiteralPath $ico) { $s.IconLocation = $ico }
        $s.Save()
        Log 'Added the Graphics shortcut to the desktop.'
    } catch { Log ('Could not add the Graphics shortcut: ' + $_.Exception.Message) }
}

if ($args -contains '-Graphics') {
    try { Show-GraphicsMenu } catch { Write-Host ('  Could not change the graphics: ' + $_.Exception.Message) -ForegroundColor Red; Read-Host '  Press Enter to close' | Out-Null }
    exit 0
}

$host.UI.RawUI.WindowTitle = 'Morrowind Multiplayer'
# keep this launcher up to date: if a newer one is online, swap it in and start again (once)
if (-not $env:MM_UPDATED -and $PSCommandPath) {
    try {
        $new = "$PSCommandPath.new"
        Invoke-WebRequest -UseBasicParsing -Uri $PlayUrl -OutFile $new -Headers @{ 'User-Agent' = 'TES3MP-Friend-Setup-PS/1.0' }
        if ((Get-Item -LiteralPath $new).Length -gt 1000 -and (Sha256 $new) -ne (Sha256 $PSCommandPath)) {
            Move-Item -Force -LiteralPath $new -Destination $PSCommandPath
            Log 'Updated the launcher.'
            $env:MM_UPDATED = '1'
            if ($UseCustom) { & powershell -NoProfile -ExecutionPolicy Bypass -File $PSCommandPath -Custom } else { & powershell -NoProfile -ExecutionPolicy Bypass -File $PSCommandPath }
            exit $LASTEXITCODE
        }
        Remove-Item -Force -LiteralPath $new -ErrorAction SilentlyContinue
    } catch { Log ('Could not check for a launcher update: ' + $_.Exception.Message) }
}
Write-Host ''
Write-Host '  Morrowind Multiplayer: checking for mod updates. The game starts by itself after this.' -ForegroundColor Yellow
Write-Host '  (The first time this downloads about 330 MB. Please wait.)' -ForegroundColor Yellow
Write-Host ''
$ok = $true
try { Sync-Mods } catch {
    $ok = $false
    Log ('ERROR: ' + $_.Exception.Message)
    Write-Host ''
    Write-Host "Couldn't update the mods. If the server's mods changed, it may not let you in." -ForegroundColor Red
    $a = Read-Host 'Press Enter to play anyway, or type Q and Enter to quit'
    if ($a -match '^[qQ]') { exit 1 }
}
if ($env:MM_NO_START) { exit 0 }
# the character name: remembered here and typed into the game's name box for you (never the password)
$name = ''
try {
    $name = "" + (Select-PlayerName (Get-ServerNames))
} catch {
    # anything unexpected: fall back to the plain question
    Log ('Could not run the new-or-existing question: ' + $_.Exception.Message)
    try { if (Test-Path -LiteralPath $NameFile) { $name = ([IO.File]::ReadAllText($NameFile)).Trim() } } catch { }
    $a = Read-Host "  Your character name (Enter keeps '$name')"
    if ($a -and $a.Trim()) { $name = $a.Trim() }
    if ($name) { try { [IO.File]::WriteAllText($NameFile, $name) } catch { } }
}
$exe = Join-Path $Install 'tes3mp.exe'; $workDir = $Install; $customDir = $null
if ($script:Manifest -and $script:Manifest.client) { Add-CustomShortcut }
Add-GraphicsShortcut
if ($UseCustom) {
    try { $customDir = Sync-Client } catch { Log ('Test client: ' + $_.Exception.Message) }
    if ($customDir) {
        # same settings as the normal game: copy the stock config files next to the test client each time
        foreach ($f in @('openmw.cfg', 'tes3mp-client-default.cfg', 'settings-default.cfg', 'gamecontrollerdb.txt')) {
            $src = Join-Path $Install $f
            if (Test-Path -LiteralPath $src) { Copy-Item -Force -LiteralPath $src -Destination (Join-Path $customDir $f) }
        }
        $exe = Join-Path $customDir 'tes3mp.exe'; $workDir = $customDir
        Log ('Starting the TEST client (build ' + $script:Manifest.client.build + ')...')
    } else {
        Log 'No test client is available right now, so starting the normal game.'
    }
}
Log 'Starting the game...'
$game = Start-Process -FilePath $exe -WorkingDirectory $workDir -PassThru
if ($name) {
    Write-Host '  Your name will be typed into the game for you. Leave the game window in front for a moment.' -ForegroundColor Yellow
    try {
        $deadline = (Get-Date).AddSeconds(90)
        while ($game.MainWindowHandle -eq 0 -and -not $game.HasExited -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500; $game.Refresh() }
        Start-Sleep -Seconds 12                                   # the name box comes up a little after the window
        if (-not $game.HasExited) {
            $sh = New-Object -ComObject WScript.Shell
            [void]$sh.AppActivate($game.Id); Start-Sleep -Milliseconds 400
            $keys = ($name -replace '([+^%~(){}\[\]])', '{$1}')
            $sh.SendKeys($keys); Start-Sleep -Milliseconds 300; $sh.SendKeys('{ENTER}')
            Log "Typed the name '$name'."
        }
    } catch { Log ('Could not type the name: ' + $_.Exception.Message) }
}

# If the test client closed within 30 seconds of starting, it probably crashed: start the normal game instead
if ($customDir -and $game) {
    try {
        $started = Get-Date
        $game.WaitForExit(30000) | Out-Null
        if ($game.HasExited -and ((Get-Date) - $started).TotalSeconds -lt 30 -and $game.ExitCode -ne 0) {
            Log ('The test client closed right away (code ' + $game.ExitCode + '). Starting the normal game instead.')
            Start-Process -FilePath (Join-Path $Install 'tes3mp.exe') -WorkingDirectory $Install | Out-Null
        }
    } catch { }
}
