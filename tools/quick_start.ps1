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

$ToolchainVersion = '1.0.14'
$ToolchainUrl = "https://github.com/RetroPortingToolKit/RetroPorting-Toolchains/releases/download/v$ToolchainVersion/cmake-clang-v1-windows-x64.zip"
$ToolchainSha256 = '28da9742385e7ff875b3d9311e8ed89dbdc84f27b6ecba2bc0d0acc11f6d2b4d'

function Write-Step([string]$Message) {
    Write-Host ""
    Write-Host "==> $Message" -ForegroundColor Cyan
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
    $discRoot = Join-Path $Root 'disc'
    $dest = Join-Path $discRoot $stem
    $existing = Find-DiscInDir $dest
    if ($existing) { return $existing }

    Write-Step "Unpacking $([IO.Path]::GetFileName($Archive)) into .\disc\$stem"
    New-Item -ItemType Directory -Force -Path $discRoot | Out-Null
    if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $dest | Out-Null

    $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
    if (Test-Path -LiteralPath $tar) {
        & $tar -xf $Archive -C $dest
        if ($LASTEXITCODE -ne 0) { throw "Could not unpack $Archive (tar exit $LASTEXITCODE)." }
    } elseif ($ext -eq '.zip') {
        Expand-Archive -LiteralPath $Archive -DestinationPath $dest -Force
    } else {
        $seven = @(
            'C:\Program Files\7-Zip\7z.exe',
            'C:\Program Files (x86)\7-Zip\7z.exe'
        ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
        if (-not $seven) {
            $sevenCmd = Get-Command 7z.exe -ErrorAction SilentlyContinue
            if ($sevenCmd) { $seven = $sevenCmd.Source }
        }
        if (-not $seven) {
            throw "This Windows build cannot unpack .7z archives. Install 7-Zip or extract the archive yourself, then point Play.cmd at its .cue file."
        }
        & $seven x -y "-o$dest" $Archive | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Could not unpack $Archive (7-Zip exit $LASTEXITCODE)." }
    }
    $found = Find-DiscInDir $dest
    if (-not $found) { throw "No .cue/.bin, .chd or .iso was found inside $Archive." }
    return $found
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
    $saved = @(Get-Content -LiteralPath $stamp -ErrorAction SilentlyContinue)
    if ($saved.Count -lt 2) { return $true }
    if ($saved[0] -ne $DiscPath) { return $true }
    try {
        $discTime = (Get-Item -LiteralPath $DiscPath).LastWriteTimeUtc.Ticks.ToString()
        if ($saved[1] -ne $discTime) { return $true }
    } catch { return $true }

    $built = (Get-Item -LiteralPath $game).LastWriteTimeUtc
    $watch = @('src', 'launcher', 'mods', 'game.toml', 'title.toml', 'CMakeLists.txt', 'VERSION',
               'psxrecomp\cmake', 'psxrecomp\runtime\src', 'psxrecomp\runtime\include', 'psxrecomp\recompiler\src')
    foreach ($rel in $watch) {
        $item = Join-Path $Root $rel
        if (-not (Test-Path -LiteralPath $item)) { continue }
        if (Test-Path -LiteralPath $item -PathType Leaf) {
            if ((Get-Item -LiteralPath $item).LastWriteTimeUtc -gt $built) { return $true }
        } else {
            $newer = Get-ChildItem -LiteralPath $item -Recurse -File -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName -notmatch '\\build\\' -and $_.LastWriteTimeUtc -gt $built } |
                Select-Object -First 1
            if ($newer) { return $true }
        }
    }
    return $false
}

try {
    $discPath = Resolve-Disc $Disc
    $toolchain = Find-Toolchain
    Use-Toolchain $toolchain
    $python = Join-Path $toolchain 'python\python.exe'
    if (-not (Test-Path -LiteralPath $python)) {
        $pyCmd = Get-Command python.exe -ErrorAction SilentlyContinue
        if (-not $pyCmd) { throw 'No Python interpreter found.' }
        $python = $pyCmd.Source
    }

    if (Test-NeedsBuild $discPath) {
        Write-Step "Building the port (first run takes a few minutes)"
        $buildDir = Join-Path $Root 'build\quick'
        New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
        $log = Join-Path $Root 'build\quick-start-build.log'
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
            if (Test-Path -LiteralPath $log) {
                Write-Host "--- last build log lines ---"
                Get-Content -LiteralPath $log -Tail 30 | ForEach-Object { Write-Host $_ }
            }
            throw "Build failed (exit $buildCode). Full log: $log"
        }
        $discTime = (Get-Item -LiteralPath $discPath).LastWriteTimeUtc.Ticks.ToString()
        $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
        [IO.File]::WriteAllLines((Join-Path $buildDir '.quick-start-disc'), [string[]]@($discPath, $discTime), $utf8NoBom)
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
    exit 1
}
