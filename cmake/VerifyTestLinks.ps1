param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [string]$Configuration = 'Release'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$reply = Join-Path $BuildDirectory '.cmake/api/v1/reply'
$index = Get-ChildItem -LiteralPath $reply -Filter 'index-*.json' -File |
    Sort-Object Name -Descending | Select-Object -First 1
if (!$index) { throw 'CMake File API reply is missing. Query codemodel-v2 before configuring.' }
$indexData = Get-Content -LiteralPath $index.FullName -Raw | ConvertFrom-Json
$modelFile = Join-Path $reply $indexData.reply.'codemodel-v2'.jsonFile
$model = Get-Content -LiteralPath $modelFile -Raw | ConvertFrom-Json
$config = $model.configurations | Where-Object name -eq $Configuration
if (!$config) { throw "CMake File API has no $Configuration configuration." }

# These are the implicit CMake/MSVC system libraries on Windows x64.
$standardLibraries = @(
    'kernel32.lib', 'user32.lib', 'gdi32.lib', 'winspool.lib', 'shell32.lib',
    'ole32.lib', 'oleaut32.lib', 'uuid.lib', 'comdlg32.lib', 'advapi32.lib'
)
$testLibraries = [ordered]@{
    nfs_gui_core_tests = @('nfs_core.lib', 'nfs_settings.lib')
    nfs_frame_rate_tests = @('nfs_frame_rate.lib')
    nfs_game_lifecycle_tests = @()
    nfs_input_routing_tests = @('nfs_input_routing.lib')
    nfs_settings_storage_tests = @('nfs_core.lib', 'nfs_settings.lib', 'nfs_settings_win32.lib')
    nfs_game_input_tests = @(
        'nfs_core.lib', 'nfs_settings.lib', 'nfs_frame_rate.lib', 'nfs_log_win32.lib', 'nfs_ui.lib',
        'nfs_imgui.lib', 'nfs_imgui_win32.lib', 'nfs_input_routing.lib', 'comctl32.lib', 'dwmapi.lib'
    )
}

foreach ($name in $testLibraries.Keys) {
    $entry = $config.targets | Where-Object name -eq $name
    if (!$entry) { throw "CMake File API has no $name target." }
    $target = Get-Content -LiteralPath (Join-Path $reply $entry.jsonFile) -Raw | ConvertFrom-Json
    $libraries = @(
        foreach ($fragment in $target.link.commandFragments | Where-Object role -eq 'libraries') {
            foreach ($token in [regex]::Matches($fragment.fragment, '"[^"]+"|\S+')) {
                [IO.Path]::GetFileName($token.Value.Trim('"')).ToLowerInvariant()
            }
        }
    )
    $allowed = $standardLibraries + $testLibraries[$name]
    $unexpected = @($libraries | Where-Object { $_ -notin $allowed } | Sort-Object -Unique)
    $missing = @($testLibraries[$name] | Where-Object { $_ -notin $libraries })
    if ($unexpected.Count -or $missing.Count) {
        throw "$name link libraries differ. Unexpected [$unexpected], missing [$missing]."
    }
    Write-Output "PASS $name ($Configuration) links only its approved libraries."
}
