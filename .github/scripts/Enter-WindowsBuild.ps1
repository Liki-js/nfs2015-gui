$ErrorActionPreference = 'Stop'
if (!$env:RUNNER_TEMP) { throw 'This script provisions the tools on a GitHub Actions runner.' }

$lock = Get-Content -LiteralPath "$PSScriptRoot/../../cmake/WindowsToolchain.json" -Raw | ConvertFrom-Json
$tools = Join-Path $env:RUNNER_TEMP 'nfs-build-tools'
$null = New-Item -ItemType Directory -Force $tools
$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"

function Get-VerifiedDownload($Package, [string]$Name) {
    $file = Join-Path $tools $Name
    Invoke-WebRequest -Uri $Package.url -OutFile $file
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $Package.sha256) {
        throw "Unexpected SHA-256 for $Name."
    }
    if ($Name.EndsWith('.exe')) {
        $signature = Get-AuthenticodeSignature -LiteralPath $file
        if ($signature.Status -ne 'Valid' -or
            $signature.SignerCertificate.Subject -notlike '*Microsoft Corporation*') {
            throw "Unexpected signature for $Name."
        }
    }
    return $file
}

function Find-VisualStudio {
    & $vswhere -products '*' -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json |
        ConvertFrom-Json | Where-Object {
            $_.isComplete -and !$_.isPrerelease -and $_.installationVersion -eq $lock.visualStudio.version -and
            (Test-Path -LiteralPath (Join-Path $_.installationPath "VC/Tools/MSVC/$($lock.msvc.directory)/bin/Hostx64/x64/cl.exe"))
        } | Select-Object -First 1
}

function Test-Sdk {
    $kit = (Get-ItemProperty -LiteralPath 'HKLM:/SOFTWARE/Microsoft/Windows Kits/Installed Roots').KitsRoot10
    $registered = Get-ItemProperty -Path 'HKLM:/SOFTWARE/Microsoft/Windows/CurrentVersion/Uninstall/*',
        'HKLM:/SOFTWARE/WOW6432Node/Microsoft/Windows/CurrentVersion/Uninstall/*' -ErrorAction SilentlyContinue |
        Where-Object {
            $_.DisplayName -eq "Windows Software Development Kit - Windows $($lock.sdk.version)" -and
            $_.DisplayVersion -eq $lock.sdk.bundleVersion
        }
    $fxc = Get-Item -LiteralPath (Join-Path $kit "bin/$($lock.sdk.directory)/x64/fxc.exe") -ErrorAction SilentlyContinue
    return $registered -and (Test-Path -LiteralPath (Join-Path $kit "Lib/$($lock.sdk.directory)/um/x64/d3d11.lib")) -and
        $fxc.VersionInfo.ProductVersion -eq $lock.sdk.version
}

$cmakeZip = Get-VerifiedDownload $lock.cmake 'cmake.zip'
$ninjaZip = Get-VerifiedDownload $lock.ninja 'ninja.zip'
Expand-Archive -LiteralPath $cmakeZip -DestinationPath $tools
Expand-Archive -LiteralPath $ninjaZip -DestinationPath $tools
$cmakeBin = Join-Path $tools "cmake-$($lock.cmake.version)-windows-x86_64/bin"

$instance = Find-VisualStudio
if (!$instance) {
    $bootstrap = Get-VerifiedDownload $lock.visualStudio 'vs_BuildTools.exe'
    $vsRoot = Join-Path $tools 'VisualStudio'
    $result = Start-Process -FilePath $bootstrap -Wait -PassThru -WindowStyle Hidden -ArgumentList @(
        '--installPath', ('"' + $vsRoot + '"'), '--channelUri', $lock.visualStudio.channel,
        '--installChannelUri', $lock.visualStudio.installChannel,
        '--add', 'Microsoft.VisualStudio.Workload.VCTools',
        '--add', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
        '--quiet', '--wait', '--norestart'
    )
    if ($result.ExitCode -notin 0,3010) { throw "Visual Studio Build Tools setup returned $($result.ExitCode)." }
    if ($result.ExitCode -eq 3010) { Write-Warning 'Build Tools setup requested a restart. Verifying the effective tools before use.' }
    $instance = Find-VisualStudio
}
if (!$instance) { throw "Visual Studio $($lock.visualStudio.version) with the pinned x64 tools is unavailable." }

if (!(Test-Sdk)) {
    $setup = Get-VerifiedDownload $lock.sdk 'winsdksetup.exe'
    $result = Start-Process -FilePath $setup -Wait -PassThru -WindowStyle Hidden -ArgumentList @(
        '/quiet', '/norestart', '/features', 'OptionId.DesktopCPPx64', 'OptionId.UWPCPP'
    )
    if ($result.ExitCode -notin 0,3010) { throw "Windows SDK setup returned $($result.ExitCode)." }
    if ($result.ExitCode -eq 3010) { Write-Warning 'Windows SDK setup requested a restart. Verifying the effective SDK before use.' }
}
if (!(Test-Sdk)) { throw "Windows SDK $($lock.sdk.version) is unavailable." }

$vsRoot = $instance.installationPath
Import-Module "$vsRoot/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
$devOptions = "-winsdk=$($lock.sdk.directory) -vcvars_ver=$($lock.msvc.directory) -no_logo"
Enter-VsDevShell -VsInstallPath $vsRoot -Arch amd64 -HostArch amd64 -SkipAutomaticLocation -DevCmdArguments $devOptions
$env:PATH = "$cmakeBin;$tools;$env:PATH"
$compiler = (Get-Command cl.exe -CommandType Application | Select-Object -First 1).Source
$linker = (Get-Command link.exe -CommandType Application | Select-Object -First 1).Source
$cmake = (Get-Command cmake.exe -CommandType Application | Select-Object -First 1).Source
$ninja = (Get-Command ninja.exe -CommandType Application | Select-Object -First 1).Source
$identity = [ordered]@{
    image = $env:ImageVersion
    visualStudio = $instance.installationVersion
    msbuild = (Get-Item -LiteralPath "$vsRoot/MSBuild/Current/Bin/amd64/MSBuild.exe").VersionInfo.FileVersion
    compiler = $compiler
    compilerVersion = (Get-Item -LiteralPath $compiler).VersionInfo.FileVersion
    linker = $linker
    linkerVersion = (Get-Item -LiteralPath $linker).VersionInfo.FileVersion
    sdk = $env:WindowsSDKVersion.TrimEnd('\')
    sdkPackage = $lock.sdk.version
    sdkPath = $env:WindowsSdkDir
    fxcVersion = (Get-Item -LiteralPath "$env:WindowsSdkDir/bin/$($lock.sdk.directory)/x64/fxc.exe").VersionInfo.ProductVersion
    cmake = $cmake
    cmakeVersion = (& $cmake --version | Select-Object -First 1)
    ninja = $ninja
    ninjaVersion = (& $ninja --version)
    runtime = (Get-Item -LiteralPath "$env:windir/System32/msvcp140.dll").VersionInfo.FileVersion
}
$identity | ConvertTo-Json
if ($identity.compilerVersion -ne $lock.msvc.compiler -or $identity.linkerVersion -ne $lock.msvc.linker -or
    $identity.sdk -ne $lock.sdk.directory -or $identity.fxcVersion -ne $lock.sdk.version -or
    $env:VSCMD_ARG_TGT_ARCH -ne 'x64' -or
    $identity.cmakeVersion -ne "cmake version $($lock.cmake.version)" -or
    $identity.ninjaVersion -ne $lock.ninja.version -or
    [version]$identity.runtime -lt [version]$lock.msvc.redistributable) {
    throw 'The effective x64 toolchain does not match cmake/WindowsToolchain.json.'
}
