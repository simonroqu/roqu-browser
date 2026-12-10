# personal: Builds Roqu Browser on Windows, packs it into its installer, and installs it for the current user: into
# %LOCALAPPDATA%\Programs\Roqu Browser, with a Start menu entry, and registered as a browser that Windows offers as the
# default (Settings > Apps > Default apps). Run it from the repository in any PowerShell:
#
#     powershell -ExecutionPolicy Bypass -File Meta\personal\install-windows.ps1
#
# -SkipBuild packs and installs what was built last. Needs Visual Studio's C++ tools, LLVM, Python, Rust, pkg-config,
# CMake, Ninja and Inno Setup, as Documentation/BuildInstructionsLadybird.md lists them for Windows.
param([switch]$SkipBuild)

$ErrorActionPreference = 'Stop'
$source = (Resolve-Path "$PSScriptRoot\..\..").Path
$build = Join-Path $source 'Build\release'

# The installer refuses to replace a browser that is running.
$running = Get-Process ladybird -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$env:LOCALAPPDATA\Programs\Roqu Browser\*" }
if ($running) {
    throw 'Roqu Browser is running. Close it first, then run this again.'
}

# The Visual Studio environment that the build expects.
$env:Path = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer;$env:Path"
$vs = & vswhere.exe -products * -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) {
    throw "Visual Studio's C++ tools are missing."
}
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null

# The CMake that comes with Visual Studio runs as a 32-bit process, in which vcpkg takes the machine for x86. The 64-bit
# CMake and Ninja, LLVM, Rust and Inno Setup go first.
$innoSetup = @("$env:LOCALAPPDATA\Programs\Inno Setup 6", "${env:ProgramFiles(x86)}\Inno Setup 6") | Where-Object { Test-Path "$_\ISCC.exe" } | Select-Object -First 1
if (-not $innoSetup) {
    throw 'Inno Setup is missing: winget install JRSoftware.InnoSetup'
}
$ninja = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Filter ninja.exe -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
$first = @("$env:ProgramFiles\CMake\bin", "$env:ProgramFiles\LLVM\bin", "$env:USERPROFILE\.cargo\bin", $innoSetup)
if ($ninja) {
    $first += $ninja.DirectoryName
}
$env:Path = ($first -join ';') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User') + ";$env:Path"

Set-Location $source
if (-not $SkipBuild) {
    & py Meta\ladybird.py build
    if ($LASTEXITCODE -ne 0) {
        throw 'The build failed.'
    }
}

# The installer holds only the browser, not the tests and tools that the build makes as well.
$packages = Join-Path $build 'packages'
Remove-Item $packages -Recurse -Force -ErrorAction SilentlyContinue
& cpack -G INNOSETUP -B $packages --config (Join-Path $build 'CPackConfig.cmake')
if ($LASTEXITCODE -ne 0) {
    throw 'Packing the installer failed.'
}
$installer = Get-ChildItem $packages -Filter roqu-browser-*.exe | Sort-Object LastWriteTime | Select-Object -Last 1
if (-not $installer) {
    throw "The installer is missing in $packages."
}

# For the current user only, so that it needs no administrator.
$process = Start-Process $installer.FullName -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/CURRENTUSER' -Wait -PassThru
if ($process.ExitCode -ne 0) {
    throw "The installer failed with exit code $($process.ExitCode)."
}
Write-Host "Installed Roqu Browser from $($installer.Name). Make it the default in Settings > Apps > Default apps, or on its Settings page."
