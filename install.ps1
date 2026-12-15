# Yenv installer for Windows. Installs Git, CMake and the Visual Studio 2022 C++ Build Tools when they are missing
# (winget, else choco), builds Yenv from source and puts it in %USERPROFILE%\.yenv\bin, which it adds to the user PATH.
#
#   irm https://raw.githubusercontent.com/phdgamer0/yenv/main/install.ps1 | iex
#
# Environment: YENV_REF (branch or tag, default main), YENV_REPO (clone URL), YENV_SOURCE (a local checkout to build
# instead of cloning).
$ErrorActionPreference = 'Stop'

$Repo = if ($env:YENV_REPO) { $env:YENV_REPO } else { 'https://github.com/phdgamer0/yenv.git' }
$Ref = if ($env:YENV_REF) { $env:YENV_REF } else { 'main' }
$Prefix = Join-Path $env:USERPROFILE '.yenv'

function Say($m) { Write-Host "==> $m" -ForegroundColor Magenta }
function Have($c) { [bool](Get-Command $c -ErrorAction SilentlyContinue) }
function Refresh-Path {
	$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
}
function Have-Msvc {
	$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
	if (-not (Test-Path $vswhere)) { return $false }
	$p = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
	return [bool]$p
}
function Install-Package($wingetId, $chocoName, $override) {
	if (Have winget) {
		$a = @('install', '--id', $wingetId, '-e', '--accept-package-agreements', '--accept-source-agreements', '--disable-interactivity')
		if ($override) { $a += @('--override', $override) }
		& winget @a
		if ($LASTEXITCODE -eq 0) { Refresh-Path; return }
	}
	if (Have choco) {
		& choco install -y $chocoName
		if ($LASTEXITCODE -eq 0) { Refresh-Path; return }
	}
	throw "Could not install $wingetId (no winget or choco, or both failed). Install it by hand and run this again."
}

# ---- build tools
if (-not (Have git)) { Say 'Installing Git'; Install-Package 'Git.Git' 'git' $null }
if (-not (Have cmake)) { Say 'Installing CMake'; Install-Package 'Kitware.CMake' 'cmake' $null }
if (-not (Have-Msvc)) {
	Say 'Installing the Visual Studio 2022 C++ Build Tools (a few GB; this takes a while)'
	Install-Package 'Microsoft.VisualStudio.2022.BuildTools' 'visualstudio2022buildtools' `
		'--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'
}
if (-not ((Have git) -and (Have cmake) -and (Have-Msvc))) { throw 'Git, CMake and the Visual Studio C++ Build Tools are still missing.' }

# ---- source
if ($env:YENV_SOURCE) {
	$Src = $env:YENV_SOURCE
} else {
	$Src = Join-Path $Prefix 'src\yenv'
	if (Test-Path (Join-Path $Src '.git')) {
		Say "Updating the Yenv source in $Src"
		git -C $Src fetch --quiet origin $Ref; if ($LASTEXITCODE) { throw 'git fetch failed' }
		git -C $Src checkout --quiet --detach FETCH_HEAD; if ($LASTEXITCODE) { throw 'git checkout failed' }
	} else {
		Say "Cloning Yenv ($Ref)"
		New-Item -ItemType Directory -Force (Join-Path $Prefix 'src') | Out-Null
		git clone --quiet --branch $Ref $Repo $Src; if ($LASTEXITCODE) { throw 'git clone failed' }
	}
}

# ---- build and install
Say 'Building Yenv'
$Build = Join-Path $Src 'build'
cmake -S $Src -B $Build; if ($LASTEXITCODE) { throw 'CMake configuration failed' }
cmake --build $Build --config Release --parallel; if ($LASTEXITCODE) { throw 'Build failed' }
$Exe = Join-Path $Build 'Release\yenv.exe'
if (-not (Test-Path $Exe)) { $Exe = Join-Path $Build 'yenv.exe' }
$Bin = Join-Path $Prefix 'bin'
New-Item -ItemType Directory -Force $Bin | Out-Null
$Dest = Join-Path $Bin 'yenv.exe'
if (Test-Path $Dest) { Move-Item -Force $Dest "$Dest.old" } # a running yenv.exe can be moved, not overwritten
Copy-Item $Exe $Dest

# ---- PATH
$UserPath = [Environment]::GetEnvironmentVariable('Path', 'User')
if (-not (($UserPath -split ';') -contains $Bin)) {
	[Environment]::SetEnvironmentVariable('Path', ("$UserPath".TrimEnd(';') + ";$Bin").TrimStart(';'), 'User')
	Say "Added $Bin to the user PATH"
}
$env:Path += ";$Bin"

& $Dest help | Out-Null
Say "Yenv is installed in $Bin. Open a new terminal, then: yenv install ymm"
