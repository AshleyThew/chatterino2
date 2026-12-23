# Stages a finished Release build and compiles the Chatterino Multichat installer.
#
# Run this from a Visual Studio developer shell (needs VCToolsRedistDir and dumpbin)
# with Qt's bin directory on the PATH (needs windeployqt).
param (
    [string] $BuildDir = "$PSScriptRoot\..\build",
    [string] $OutputDir = "$BuildDir\installer",
    [string] $InstallerBaseName = "ChatterinoMultichat.Installer",
    [string] $Iscc = "$Env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
)
$ErrorActionPreference = 'Stop';

function Assert-ExitCode([string] $What) {
    if ($LASTEXITCODE -ne 0) {
        throw "$What failed with exit code $LASTEXITCODE";
    }
}

if ($null -eq $Env:VCToolsRedistDir) {
    throw "VCToolsRedistDir is not set. Forgot to set Visual Studio environment variables?";
}
if (-not (Select-String -Quiet -Path "$BuildDir\CMakeCache.txt" -Pattern '^CHATTERINO_UPDATER:BOOL=(OFF|0|FALSE|NO)$')) {
    throw "The updater is enabled in '$BuildDir'. Reconfigure with -DCHATTERINO_UPDATER=OFF and rebuild.";
}

$BuildDir = (Resolve-Path $BuildDir).Path;
$OutputDir = (New-Item -ItemType Directory -Force $OutputDir).FullName;
# The installer script expects the files in a folder with this name.
$stage = "$OutputDir\Chatterino2";
if (Test-Path $stage) {
    Remove-Item -Recurse -Force $stage;
}
New-Item -ItemType Directory $stage | Out-Null;

# Same flags as in .github/workflows/build.yml.
# There's intentionally no 'modes' file: an installed copy isn't portable.
windeployqt "$BuildDir\bin\chatterino.exe" --release --no-compiler-runtime --no-translations --no-opengl-sw --dir $stage --force-openssl;
Assert-ExitCode 'windeployqt';
Copy-Item "$BuildDir\bin\chatterino.exe", "$BuildDir\bin\libcrypto-3-x64.dll", "$BuildDir\bin\libssl-3-x64.dll" $stage;
& "$PSScriptRoot\deploy-crt.ps1" $stage;

$redist = "$Env:VCToolsRedistDir\vc_redist.x64.exe";
if ((Get-AuthenticodeSignature $redist).Status -ne 'Valid') {
    throw "'$redist' doesn't have a valid signature";
}
Copy-Item $redist $OutputDir;
$vcrt = (Get-Item $redist).VersionInfo;

& $Iscc /Qp `
    "/DWORKING_DIR=$OutputDir\" `
    "/DINSTALLER_BASE_NAME=$InstallerBaseName" `
    "/DSHIPPED_VCRT_MINOR=$($vcrt.FileMinorPart)" `
    "/DSHIPPED_VCRT_VERSION=$($vcrt.FileDescription)" `
    "/O$OutputDir" `
    "$PSScriptRoot\chatterino-installer.iss";
Assert-ExitCode 'ISCC';

Get-Item "$OutputDir\$InstallerBaseName.exe" | Select-Object FullName, Length;
