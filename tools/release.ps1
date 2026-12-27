<#
.SYNOPSIS
Builds a program to give to people: it runs on a new PC, and what it needs before `main` comes from System32 alone,
never from beside it.

`blood build` links the runtime of Visual C++ as a DLL (VCRUNTIME140.dll), which a new PC does not have. This puts it
into the program, and keeps the C runtime of Windows, which every PC has. The linker takes both from its variables,
because a package can't ask for them (`ld_flags`).

.EXAMPLE
tools\release.ps1 app.main out\app.exe
#>
param(
    [Parameter(Mandatory)][string]$Entry,
    [Parameter(Mandatory)][string]$Out,
    # The program, when it is not in the PATH.
    [string]$Blood = 'blood'
)
$before = $env:LINK, $env:_LINK_
try {
    $env:LINK = "$env:LINK libvcruntime.lib libcmt.lib".Trim()
    $env:_LINK_ = "$env:_LINK_ /NODEFAULTLIB:libucrt.lib /NODEFAULTLIB:msvcrt.lib /NODEFAULTLIB:vcruntime.lib /DEPENDENTLOADFLAG:0x800".Trim()
    # blood writes to stderr, which is no error.
    $ErrorActionPreference = 'Continue'
    & $Blood build $Entry --release -o $Out 2>&1 | ForEach-Object { "$_" } | Write-Host
    if ($LASTEXITCODE -ne 0) { throw "blood ended with $LASTEXITCODE" }
}
finally { $env:LINK, $env:_LINK_ = $before }
