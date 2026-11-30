param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [Parameter(Mandatory)][ValidateSet('20','23')][string]$Standard
)

$ErrorActionPreference = 'Stop'
if ($env:CL -or $env:_CL_) {
    throw 'Clear CL and _CL_ for a build with verified compiler commands.'
}

if (!('NfsCompilerCommand' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;

public static class NfsCompilerCommand
{
    [DllImport("shell32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
    private static extern IntPtr CommandLineToArgvW(string commandLine, out int argc);

    [DllImport("kernel32.dll")]
    private static extern IntPtr LocalFree(IntPtr memory);

    public static string[] Parse(string commandLine)
    {
        int count;
        IntPtr args = CommandLineToArgvW(commandLine, out count);
        if (args == IntPtr.Zero)
            throw new Win32Exception(Marshal.GetLastWin32Error());
        try
        {
            string[] result = new string[count];
            for (int i = 0; i < count; ++i)
                result[i] = Marshal.PtrToStringUni(Marshal.ReadIntPtr(args, i * IntPtr.Size));
            return result;
        }
        finally
        {
            LocalFree(args);
        }
    }
}
'@
}

$database = Join-Path $BuildDirectory 'compile_commands.json'
$commands = Get-Content -LiteralPath $database -Raw | ConvertFrom-Json
$cxx = 0
$c = 0
foreach ($unit in $commands) {
    $ext = [IO.Path]::GetExtension($unit.file).ToLowerInvariant()
    if ($ext -notin '.c','.cc','.cpp','.cxx') { continue }
    if (!$unit.command) { throw "No compiler command for $($unit.file)." }
    $arguments = @([NfsCompilerCommand]::Parse($unit.command) | Select-Object -Skip 1)
    if ($arguments -match '^@') {
        throw "Unexpected response file in the exported compiler command for $($unit.file)."
    }
    if ($arguments -match '^[-/]link$') {
        throw "Unexpected linker arguments in the exported compiler command for $($unit.file)."
    }
    $modes = @($arguments -match '^[/-]std:')
    if ($ext -eq '.c') {
        if (($modes -match '^[-/]std:c\+\+') -or ($arguments -cmatch '^[-/]T[Pp]')) {
            throw "A C source has C++ options: $($unit.file)."
        }
        ++$c
        continue
    }
    if ($modes.Count -ne 1 -or $modes[0] -cnotin "/std:c++$Standard","-std:c++$Standard" -or
        ($arguments -cmatch '^[-/]T[Cc]')) {
        throw "Expected one /std:c++$Standard for $($unit.file)."
    }
    ++$cxx
}
if ($cxx -eq 0) { throw 'No C++ commands were found.' }
Write-Output "PASS $cxx C++ commands with /std:c++$Standard, $c C commands without a C++ mode."
