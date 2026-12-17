# One-click Windows starter for Clock Tower II: The Struggle Within.
#
#   Play.cmd                       choose a disc image/archive, build once, open launcher
#   Play.cmd -Disc "path\to\disc"  do the same without the file dialog
#   Play.cmd -NoLaunch             prepare/build only
#
# Supported inputs: cue (with its bin), chd, iso/img, and zip/7z archives
# containing a cue/bin, chd or iso. Archives are unpacked into .\disc\.
param(
    [Parameter(Position = 0)]
    [string]$Disc = '',
    [switch]$NoLaunch,
    [switch]$Rebuild,
    [string]$StatusFile = ''
)

$ErrorActionPreference = 'Stop'
$script:StatusFile = $StatusFile
$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
Set-Location -LiteralPath $Root
# CMake writes batch files in UTF-8 and cmd.exe reads them in the console's code page, so
# without this an accent in the toolchain's path stops the build. There may be no console.
try { [Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false) } catch { }

$ToolchainVersion = '1.0.14'
$ToolchainUrl = "https://github.com/RetroPortingToolKit/RetroPorting-Toolchains/releases/download/v$ToolchainVersion/cmake-clang-v1-windows-x64.zip"
$ToolchainSha256 = '28da9742385e7ff875b3d9311e8ed89dbdc84f27b6ecba2bc0d0acc11f6d2b4d'

function Set-Status([string]$Message) {
    if ($script:StatusFile) {
        try {
            $parent = Split-Path -Parent $script:StatusFile
            if ($parent -and -not (Test-Path -LiteralPath $parent)) {
                New-Item -ItemType Directory -Force -Path $parent | Out-Null
            }
            $utf8 = New-Object System.Text.UTF8Encoding($false)
            [IO.File]::WriteAllText($script:StatusFile, $Message, $utf8)
        } catch { }
    }
}

function Write-Step([string]$Message) {
    Write-Host ""
    Write-Host "==> $Message" -ForegroundColor Cyan
    Set-Status $Message
}

# One setup per folder. Windows drops the lock when the process ends, however it ends.
function Enter-SetupLock {
    $build = Join-Path $Root 'build'
    New-Item -ItemType Directory -Force -Path $build | Out-Null
    try {
        $script:SetupLock = [IO.File]::Open((Join-Path $build 'quick-start.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
    } catch [IO.IOException] {
        throw 'The setup is already running in this folder. Wait for it to finish, or close it.'
    }
}

# Paths of the empty submodule folders, also inside submodules.
function Get-MissingSource([string]$Dir) {
    $list = Join-Path $Dir '.gitmodules'
    if (-not (Test-Path -LiteralPath $list)) { return }
    foreach ($m in Select-String -LiteralPath $list -Pattern '^\s*path\s*=\s*(.+?)\s*$') {
        $sub = Join-Path $Dir $m.Matches[0].Groups[1].Value.Replace('/', '\')
        if (Get-ChildItem -LiteralPath $sub -Force -ErrorAction SilentlyContinue | Select-Object -First 1) { Get-MissingSource $sub }
        else { $sub.Substring($Root.Length + 1) }
    }
}

# Why the build would refuse this disc, in plain words; nothing when it is the right one.
# The build tools make the same comparison, but only after the toolchain download.
function Get-DiscProblem([string]$Path) {
    $toml = Get-Content -LiteralPath (Join-Path $Root 'game.toml') -Raw
    $size = [long][regex]::Match($toml, 'known_sizes\s*=\s*\[\s*(\d+)').Groups[1].Value
    $sha1 = [regex]::Match($toml, 'known_sha1\s*=\s*\[\s*"([0-9a-fA-F]{40})"').Groups[1].Value
    $want = 'This port needs the USA version of Clock Tower II: The Struggle Within (SLUS-00695).'
    $name = [IO.Path]::GetFileName($Path)
    $latin1 = [Text.Encoding]::GetEncoding(28591)

    if ([IO.Path]::GetExtension($Path) -ieq '.cue') {
        $bin = [regex]::Match([IO.File]::ReadAllText($Path), '(?im)^\s*FILE\s+(?:"([^"]+)"|(\S+))')
        $bin = $bin.Groups[1].Value + $bin.Groups[2].Value
        if (-not $bin) { return "$name does not name a disc image. $want" }
        $Path = Join-Path (Split-Path -Parent $Path) $bin
        if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
            return "$bin is missing. It belongs in the same folder as $name."
        }
        $name = $bin
    }

    $file = [IO.File]::OpenRead($Path)
    try {
        $read = {
            param([long]$At, [int]$Count)
            $bytes = New-Object byte[] $Count
            [void]$file.Seek($At, 'Begin')
            $latin1.GetString($bytes, 0, $file.Read($bytes, 0, $Count))
        }
        if ([IO.Path]::GetExtension($Path) -ieq '.chd') {
            $head = & $read 0 64
            if (-not $head.StartsWith('MComprHD')) { return "$name is not a CHD disc image, or it is damaged." }
            # shortcut: compares the length of track 1 and only in CHD version 5; the build hashes the tracks.
            if ($head.Length -eq 64 -and [int]$head[15] -eq 5) {
                $at = 0L
                foreach ($c in $head.Substring(48, 8).ToCharArray()) { $at = $at * 256 + [int]$c }
                $frames = [regex]::Match((& $read $at 272), 'FRAMES:(\d+)').Groups[1].Value
                if ($frames -and [long]$frames * 2352 -ne $size) { return "$name is another game, another version or an incomplete copy. $want" }
            }
            return
        }
        $length = $file.Length
        $start = & $read 0 4MB
    } finally { $file.Close() }

    if ($length -eq $size -and (Get-FileHash -LiteralPath $Path -Algorithm SHA1).Hash -ieq $sha1) { return }
    $serial = [regex]::Match($start, 'BOOT\s*=\s*cdrom:\\*([A-Z]{4})[_-](\d{3})\.?(\d{2})')
    $serial = if ($serial.Success) { '{0}-{1}{2}' -f $serial.Groups[1].Value, $serial.Groups[2].Value, $serial.Groups[3].Value } else { '' }
    if (-not $serial) { return "$name is not a PlayStation disc image, or it is damaged. $want" }
    if ($serial -ne 'SLUS-00695') { return "$name is $serial, a different game or version. $want" }
    if (-not $start.StartsWith([string][char]0 + ([string][char]255) * 10 + [char]0)) {
        return "$name has lost the game's movies and voices, as 2048-byte .iso copies do. Use a .cue with its .bin, or a .chd."
    }
    if ($length -lt $size) {
        return ('{0} is incomplete: it has {1:N0} of {2:N0} MB. Copy or unpack it again.' -f $name, ($length / 1MB), ($size / 1MB))
    }
    return "$name is the right game, but a different or damaged copy. The port is built from the standard (Redump) image of SLUS-00695."
}

function Test-Toolchain([string]$Dir) {
    if ([string]::IsNullOrWhiteSpace($Dir)) { return $false }
    return (Test-Path -LiteralPath (Join-Path $Dir 'bin\cmake.exe')) -and
           (Test-Path -LiteralPath (Join-Path $Dir 'bin\clang.exe')) -and
           (Test-Path -LiteralPath (Join-Path $Dir 'deps\include\SDL3\SDL.h'))
}

function Find-Toolchain {
    $candidates = @()
    if ($env:PSXRECOMP_TOOLCHAIN_DIR) { $candidates += $env:PSXRECOMP_TOOLCHAIN_DIR }
    $sharedRoot = Join-Path $env:USERPROFILE '.local\share\retcomm\toolchains\cmake-clang-v1'
    $candidates += (Join-Path $sharedRoot 'latest')
    $candidates += (Join-Path $sharedRoot $ToolchainVersion)
    $cacheRoot = Join-Path $env:LOCALAPPDATA 'ClockTower2Recomp\toolchain'
    $localDir = Join-Path $cacheRoot "cmake-clang-v1-$ToolchainVersion"
    $candidates += $localDir
    foreach ($c in $candidates) {
        if (Test-Toolchain $c) { return (Resolve-Path -LiteralPath $c).Path }
    }

    Write-Step "Downloading the pinned build toolchain (about 200 MB, one time)"
    New-Item -ItemType Directory -Force -Path $cacheRoot | Out-Null
    $zip = Join-Path $cacheRoot "cmake-clang-v1-windows-x64-$ToolchainVersion.zip"
    $needDownload = $true
    if (Test-Path -LiteralPath $zip) {
        $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($hash -eq $ToolchainSha256) { $needDownload = $false }
        else { Remove-Item -LiteralPath $zip -Force }
    }
    if ($needDownload) {
        $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
        if ($curl) {
            & $curl.Source -L --fail --retry 3 -o $zip $ToolchainUrl
            if ($LASTEXITCODE -ne 0) { throw "Toolchain download failed (curl exit $LASTEXITCODE)." }
        } else {
            [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
            Invoke-WebRequest -Uri $ToolchainUrl -OutFile $zip -UseBasicParsing
        }
        $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($hash -ne $ToolchainSha256) {
            Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
            throw "Toolchain download failed its SHA-256 check."
        }
    }

    Write-Step "Extracting the build toolchain (one time)"
    $extract = Join-Path $cacheRoot 'extract-tmp'
    if (Test-Path -LiteralPath $extract) { Remove-Item -LiteralPath $extract -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $extract | Out-Null
    $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
    if (Test-Path -LiteralPath $tar) {
        & $tar -xf $zip -C $extract
        if ($LASTEXITCODE -ne 0) { throw "Could not extract the toolchain archive (tar exit $LASTEXITCODE)." }
    } else {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $extract)
    }
    $extractedRoot = $extract
    if (-not (Test-Toolchain $extractedRoot)) {
        foreach ($child in Get-ChildItem -LiteralPath $extract -Directory) {
            if (Test-Toolchain $child.FullName) { $extractedRoot = $child.FullName; break }
        }
    }
    if (-not (Test-Toolchain $extractedRoot)) { throw "The downloaded toolchain has an unexpected layout." }
    if (Test-Path -LiteralPath $localDir) { Remove-Item -LiteralPath $localDir -Recurse -Force }
    Move-Item -LiteralPath $extractedRoot -Destination $localDir
    if (Test-Path -LiteralPath $extract) { Remove-Item -LiteralPath $extract -Recurse -Force -ErrorAction SilentlyContinue }
    Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
    return $localDir
}

function Use-Toolchain([string]$Dir) {
    $bin = Join-Path $Dir 'bin'
    $pythonDir = Join-Path $Dir 'python'
    $env:Path = "$bin;$pythonDir;$env:Path"
    $env:PSXRECOMP_TOOLCHAIN_DIR = $Dir
    $env:CC = Join-Path $bin 'clang.exe'
    $env:CXX = Join-Path $bin 'clang++.exe'
    $env:AR = Join-Path $bin 'llvm-ar.exe'
    $env:RANLIB = Join-Path $bin 'llvm-ranlib.exe'
    $env:ZLIB_ROOT = Join-Path $Dir 'deps'
    $env:SDL3_DIR = Join-Path $Dir 'deps\lib\cmake\SDL3'
    $env:PYTHONHOME = ''
    $env:PYTHONPATH = ''
    $env:PYTHONNOUSERSITE = '1'
    $env:PYTHONUTF8 = '1'       # or printing a path outside the ANSI code page stops the build
}

function Find-DiscInDir([string]$Dir) {
    if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { return $null }
    $files = @(Get-ChildItem -LiteralPath $Dir -Recurse -File -ErrorAction SilentlyContinue)
    foreach ($pattern in @('*.cue', '*.chd', '*.iso', '*.img')) {
        $hit = $files | Where-Object { $_.Extension -ieq $pattern.Substring(1) } | Sort-Object FullName | Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

function Resolve-CueForBin([string]$BinPath) {
    $base = [IO.Path]::GetFileNameWithoutExtension($BinPath)
    $dir = Split-Path -Parent $BinPath
    $same = Join-Path $dir ($base + '.cue')
    if (Test-Path -LiteralPath $same -PathType Leaf) { return $same }
    $cue = Get-ChildItem -LiteralPath $dir -Filter '*.cue' -File -ErrorAction SilentlyContinue |
        Where-Object { (Get-Content -LiteralPath $_.FullName -Raw -ErrorAction SilentlyContinue) -match [regex]::Escape((Split-Path -Leaf $BinPath)) } |
        Select-Object -First 1
    if ($cue) { return $cue.FullName }
    return $null
}

function Expand-DiscArchive([string]$Archive) {
    $ext = [IO.Path]::GetExtension($Archive).ToLowerInvariant()
    $stem = [IO.Path]::GetFileNameWithoutExtension($Archive)
    if ([string]::IsNullOrWhiteSpace($stem)) { $stem = 'disc' }
    $stem = ($stem -replace '[^A-Za-z0-9._ -]', '_').Trim()
    if ([string]::IsNullOrWhiteSpace($stem)) { $stem = 'disc' }
    # The folder name carries the archive's size and date, so another archive of the
    # same name gets its own folder. It only ever appears complete: see the move below.
    $info = Get-Item -LiteralPath $Archive
    $stem = '{0} {1:x}-{2:x}' -f $stem, $info.Length, [long]($info.LastWriteTimeUtc.Ticks / 10000000)
    $discRoot = Join-Path $Root 'disc'
    $final = Join-Path $discRoot $stem
    $existing = Find-DiscInDir $final
    if ($existing -and -not (Get-DiscProblem $existing)) { return $existing }
    if (Test-Path -LiteralPath $final) { Remove-Item -LiteralPath $final -Recurse -Force }

    Write-Step "Unpacking $([IO.Path]::GetFileName($Archive)) into .\disc\$stem"
    New-Item -ItemType Directory -Force -Path $discRoot | Out-Null
    # Outside disc/, where nothing looks for discs.
    $dest = Join-Path $Root 'build\unpack.partial'
    if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    try {
        $done = $false
        $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
        if (Test-Path -LiteralPath $tar) {
            # tar.exe cannot open names outside the ANSI code page: run it beside the target
            # and give it a plain name for the archive.
            $build = Join-Path $Root 'build'
            $source = $Archive
            if ($Archive -match '[^\x20-\x7e]') {
                $source = 'unpack.archive' + $ext
                $link = Join-Path $build $source
                if (Test-Path -LiteralPath $link) { Remove-Item -LiteralPath $link -Force }
                try { New-Item -ItemType HardLink -Path $link -Value $Archive -ErrorAction Stop | Out-Null }
                catch { Copy-Item -LiteralPath $Archive -Destination $link }      # another drive
            }
            Push-Location -LiteralPath $build
            try { & $tar -xf $source -C 'unpack.partial' } finally { Pop-Location }
            $done = $LASTEXITCODE -eq 0
        }
        if (-not $done) {
            # tar.exe is missing, or the archive is damaged or holds names it cannot write.
            $failed = "Could not unpack $Archive. It may be damaged or only partly downloaded, or the disk may be full."
            Remove-Item -LiteralPath $dest -Recurse -Force
            New-Item -ItemType Directory -Force -Path $dest | Out-Null
            if ($ext -eq '.zip') {
                Add-Type -AssemblyName System.IO.Compression.FileSystem
                try { [IO.Compression.ZipFile]::ExtractToDirectory($Archive, $dest) } catch { throw $failed }
            } else {
                $seven = @(
                    'C:\Program Files\7-Zip\7z.exe',
                    'C:\Program Files (x86)\7-Zip\7z.exe'
                ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
                if (-not $seven) {
                    $sevenCmd = Get-Command 7z.exe -ErrorAction SilentlyContinue
                    if ($sevenCmd) { $seven = $sevenCmd.Source }
                }
                if (-not $seven) { throw "$failed If the archive is fine, unpack it yourself and choose the .cue file inside." }
                & $seven x -y "-o$dest" $Archive | Out-Null
                if ($LASTEXITCODE -ne 0) { throw $failed }
            }
        }
        $found = Find-DiscInDir $dest
        if (-not $found) { throw "No .cue/.bin or .chd was found inside $Archive." }
        $problem = Get-DiscProblem $found
        if ($problem) { throw $problem }
        Move-Item -LiteralPath $dest -Destination $final
    } finally {
        if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force -ErrorAction SilentlyContinue }
        if ($link) { Remove-Item -LiteralPath $link -Force -ErrorAction SilentlyContinue }
    }
    return (Find-DiscInDir $final)
}

function Resolve-Disc([string]$Provided) {
    $path = $Provided
    if ([string]::IsNullOrWhiteSpace($path)) {
        $discDir = Join-Path $Root 'disc'
        if (Test-Path -LiteralPath $discDir) {
            $existing = Find-DiscInDir $discDir
            if ($existing) { return $existing }
            $archive = Get-ChildItem -LiteralPath $discDir -File -ErrorAction SilentlyContinue |
                Where-Object { $_.Extension -ieq '.zip' -or $_.Extension -ieq '.7z' } |
                Sort-Object FullName | Select-Object -First 1
            if ($archive) { return (Expand-DiscArchive $archive.FullName) }
        }

        Add-Type -AssemblyName System.Windows.Forms
        $dlg = New-Object System.Windows.Forms.OpenFileDialog
        $dlg.Title = 'Select your Clock Tower II - The Struggle Within (USA) disc'
        $dlg.Filter = 'Clock Tower II disc (*.cue;*.bin;*.iso;*.img;*.chd;*.zip;*.7z)|*.cue;*.bin;*.iso;*.img;*.chd;*.zip;*.7z|All files (*.*)|*.*'
        $dlg.CheckFileExists = $true
        $downloads = Join-Path $env:USERPROFILE 'Downloads'
        if (Test-Path -LiteralPath $downloads) { $dlg.InitialDirectory = $downloads }
        elseif (Test-Path -LiteralPath (Join-Path $Root 'disc')) { $dlg.InitialDirectory = Join-Path $Root 'disc' }
        else { $dlg.InitialDirectory = $Root }
        if ($dlg.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) {
            throw 'No disc selected.'
        }
        $path = $dlg.FileName
    }

    if (-not (Test-Path -LiteralPath $path)) { throw "Disc file not found: $path" }
    $resolved = (Resolve-Path -LiteralPath $path).Path
    if (Test-Path -LiteralPath $resolved -PathType Container) {
        $found = Find-DiscInDir $resolved
        if (-not $found) { throw "No disc image found in folder: $resolved" }
        $resolved = $found
    }

    $ext = [IO.Path]::GetExtension($resolved).ToLowerInvariant()
    if ($ext -eq '.zip' -or $ext -eq '.7z') { return (Expand-DiscArchive $resolved) }
    if ($ext -eq '.bin' -or $ext -eq '.img') {
        $cue = Resolve-CueForBin $resolved
        if ($cue) { return $cue }
        if ($ext -eq '.bin') { throw 'Select the .cue file that goes with this .bin image.' }
    }
    if (@('.cue', '.chd', '.iso', '.img') -notcontains $ext) {
        throw "Unsupported disc file: $resolved"
    }
    return $resolved
}

function Test-NeedsBuild([string]$DiscPath) {
    $launcher = Join-Path $Root 'build\quick\ClockTower2.exe'
    $game = Join-Path $Root 'build\quick\Clock_Tower_II_-_The_Struggle_Within.exe'
    if ($Rebuild -or -not (Test-Path -LiteralPath $launcher) -or -not (Test-Path -LiteralPath $game)) { return $true }
    $stamp = Join-Path $Root 'build\quick\.quick-start-disc'
    if (-not (Test-Path -LiteralPath $stamp)) { return $true }
    $saved = @(Get-Content -LiteralPath $stamp -Encoding UTF8 -ErrorAction SilentlyContinue)
    if ($saved.Count -lt 2) { return $true }
    if ($saved[0] -ne $DiscPath) { return $true }
    try {
        $discTime = (Get-Item -LiteralPath $DiscPath).LastWriteTimeUtc.Ticks.ToString()
        if ($saved[1] -ne $discTime) { return $true }
    } catch { return $true }

    # The stamp carries the time the last good build started. The exe's own time will not do:
    # a change that leaves the exe alone would then count as new at every start.
    $built = (Get-Item -LiteralPath $stamp).LastWriteTimeUtc
    $watch = @('src', 'launcher', 'mods', 'seeds', 'game.toml', 'title.toml', 'CMakeLists.txt', 'VERSION', 'psxrecomp', 'recomp-ui')
    foreach ($rel in $watch) {
        $item = Join-Path $Root $rel
        if (-not (Test-Path -LiteralPath $item)) { continue }
        if (Test-Path -LiteralPath $item -PathType Leaf) {
            if ((Get-Item -LiteralPath $item).LastWriteTimeUtc -gt $built) { return $true }
        } else {
            $newer = Get-ChildItem -LiteralPath $item -Recurse -File -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName.Substring($Root.Length) -notmatch '\\(build|docs|\.cache|__pycache__)\\' -and $_.LastWriteTimeUtc -gt $built } |
                Select-Object -First 1
            if ($newer) { return $true }
        }
    }
    return $false
}

try {
    Enter-SetupLock
    # psxrecomp's check_generated_sources.cmake drops such letters from its list of files.
    if ($Root -match '[^\x20-\x7e]') {
        throw "The build tools cannot work in this folder, because its path has accents or other non-English letters:`n$Root`n`nMove the folder to a path without them, for example C:\Games\ClockTower2."
    }
    $missing = @(Get-MissingSource $Root)
    if ($missing) {
        throw ("Parts of the source code are missing: $($missing -join ', ').`n`n" +
               "GitHub's ZIP download leaves them out. Clone the repository with`ngit clone --recurse-submodules`n" +
               "or, in a clone you already have, run`ngit submodule update --init --recursive")
    }
    $discPath = Resolve-Disc $Disc

    if (Test-NeedsBuild $discPath) {
        Write-Step "Checking your disc"
        $problem = Get-DiscProblem $discPath
        if ($problem) { throw $problem }
        if (-not (Get-Command git.exe -ErrorAction SilentlyContinue)) {       # title_build_data.py asks it for the commit
            throw "The build needs Git for Windows, and Windows does not find it. GitHub Desktop's own copy is not enough.`nInstall it from https://git-scm.com/downloads/win, then start this again."
        }

        $toolchain = Find-Toolchain
        Use-Toolchain $toolchain
        $python = Join-Path $toolchain 'python\python.exe'
        if (-not (Test-Path -LiteralPath $python)) {
            $pyCmd = Get-Command python.exe -ErrorAction SilentlyContinue
            if (-not $pyCmd) { throw 'No Python interpreter found.' }
            $python = $pyCmd.Source
        }

        Write-Step "Building the port (first run takes a few minutes)"
        $buildDir = Join-Path $Root 'build\quick'
        New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
        $log = Join-Path $Root 'build\quick-start-build.log'
        $started = (Get-Date).ToUniversalTime()
        $titlePy = Join-Path $Root 'psxrecomp\tools\title.py'
        $oldEap = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        & $python $titlePy build --project-root $Root --mode quick --cmake-arg=-DCMAKE_BUILD_TYPE=Release --disc $discPath 2>&1 |
            Tee-Object -FilePath $log |
            ForEach-Object {
                $line = "$_"
                if ($line -match '^\+ |^\[[0-9]+/[0-9]+\] |Rebuild complete|^Using toolchain|^Checking disc|^Building psxrecomp|^Running psxrecomp|^Generate complete|^-- (Configuring|Generating|Build files)|^error|^FAILED') {
                    Write-Host $line
                }
            }
        $buildCode = $LASTEXITCODE
        $ErrorActionPreference = $oldEap
        if ($buildCode -ne 0) {
            $tail = (Get-Content -LiteralPath $log -Tail 8 -ErrorAction SilentlyContinue) -join "`n"
            throw "The build failed (exit $buildCode). Full log: $log`n`n$tail"
        }
        $discTime = (Get-Item -LiteralPath $discPath).LastWriteTimeUtc.Ticks.ToString()
        $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
        $stamp = Join-Path $buildDir '.quick-start-disc'
        [IO.File]::WriteAllLines($stamp, [string[]]@($discPath, $discTime), $utf8NoBom)
        (Get-Item -LiteralPath $stamp).LastWriteTimeUtc = $started
    } else {
        Write-Step "Build is up to date"
    }

    $launcher = Join-Path $Root 'build\quick\ClockTower2.exe'
    $game = Join-Path $Root 'build\quick\Clock_Tower_II_-_The_Struggle_Within.exe'
    if (-not (Test-Path -LiteralPath $launcher) -or -not (Test-Path -LiteralPath $game)) {
        throw 'The build finished but the launcher or game executable is missing.'
    }
    Write-Step "Ready to play"
    if ($NoLaunch) {
        Write-Host "Ready: $launcher"
        Write-Host "Disc:  $discPath"
        exit 0
    }

    Write-Step "Opening the Clock Tower II launcher"
    $quotedDisc = '"' + $discPath + '"'
    Start-Process -FilePath $launcher -ArgumentList ('--no-default-search --disc ' + $quotedDisc) -WorkingDirectory (Join-Path $Root 'build\quick') | Out-Null
    Write-Host "Pick your disc in the launcher if needed, then press PLAY."
    exit 0
} catch {
    Write-Host ""
    Write-Host ("ERROR: " + $_.Exception.Message) -ForegroundColor Red
    Set-Status ("ERROR: " + $_.Exception.Message)
    exit 1
}
