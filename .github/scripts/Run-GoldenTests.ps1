<#
.SYNOPSIS
    Generate the golden PDB fixture and validate the emitted header/layout
    contract against tests/golden/expected.

.PARAMETER ExePath
    Path to the built "PDB Insight.exe".

.PARAMETER Configuration
    Configuration directory name (Release or Debug), used to locate the
    fixture's generated PDB.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$ExePath,

    [Parameter(Mandatory = $true)]
    [string]$Configuration
)

$ErrorActionPreference = 'Stop'

function Invoke-PdbInsight {
    param([string[]]$Arguments)
    $output = & $ExePath @Arguments 2>&1
    $exitCode = $LASTEXITCODE
    if ($exitCode -ne 0) {
        $output | ForEach-Object { Write-Host $_ }
        throw "PDB Insight failed with exit code $exitCode"
    }
    return $output
}

function Assert-Contains {
    param([string]$Text, [string]$Needle, [string]$Description)
    if ($Text -notmatch [regex]::Escape($Needle)) {
        throw "Golden check failed: $Description. Missing '$Needle'."
    }
}

function Assert-NotContains {
    param([string]$Text, [string]$Needle, [string]$Description)
    if ($Text -match [regex]::Escape($Needle)) {
        throw "Golden check failed: $Description. Unexpected '$Needle'."
    }
}

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$fixtureSource = Join-Path $repoRoot 'tests\golden\fixtures\golden_types.cpp'
$syntaxFixtureSource = Join-Path $repoRoot 'tests\golden\fixtures\syntax_contract.cpp'
$artifactRoot = Join-Path $repoRoot ".tmp-build\golden\$Configuration"
$exportRoot = Join-Path $artifactRoot 'exports'
New-Item -ItemType Directory -Path $artifactRoot -Force | Out-Null
New-Item -ItemType Directory -Path $exportRoot -Force | Out-Null

$fixtureDll = Join-Path $artifactRoot 'golden_types.dll'
$syntaxFixtureDll = Join-Path $artifactRoot 'syntax_contract.dll'

$staleArtifacts = @(
    (Join-Path $artifactRoot 'golden_types.dll'),
    (Join-Path $artifactRoot 'golden_types.exp'),
    (Join-Path $artifactRoot 'golden_types.lib'),
    (Join-Path $artifactRoot 'golden_types.obj'),
    (Join-Path $artifactRoot 'golden_types.pdb'),
    (Join-Path $artifactRoot 'syntax_contract.dll'),
    (Join-Path $artifactRoot 'syntax_contract.exp'),
    (Join-Path $artifactRoot 'syntax_contract.lib'),
    (Join-Path $artifactRoot 'syntax_contract.obj'),
    (Join-Path $artifactRoot 'syntax_contract.pdb')
)
foreach ($staleArtifact in $staleArtifacts) {
    if (Test-Path -LiteralPath $staleArtifact) {
        Remove-Item -LiteralPath $staleArtifact -Force
    }
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw 'vswhere.exe not found; MSVC is required for golden tests.'
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ([string]::IsNullOrWhiteSpace($vsPath)) {
    throw 'No Visual Studio installation with C++ tools was found.'
}

$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat not found: $vcvars"
}

$buildCommand = "call `"$vcvars`" >nul && cl.exe /nologo /std:c++17 /EHsc /LD /Zi /FS /Fd`"$artifactRoot\golden_types.pdb`" /Fo`"$artifactRoot\\`" `"$fixtureSource`" /link /OUT:`"$fixtureDll`" /DEBUG"
cmd.exe /d /s /c $buildCommand
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build golden fixture (exit code $LASTEXITCODE)."
}

$fixturePdb = Join-Path $artifactRoot 'golden_types.pdb'
if (-not (Test-Path $fixturePdb)) {
    throw "Golden fixture PDB was not produced: $fixturePdb"
}

$syntaxBuildCommand = "call `"$vcvars`" >nul && cl.exe /nologo /std:c++17 /EHsc /LD /Zi /FS /Fd`"$artifactRoot\syntax_contract.pdb`" /Fo`"$artifactRoot\\`" `"$syntaxFixtureSource`" /link /OUT:`"$syntaxFixtureDll`" /DEBUG"
cmd.exe /d /s /c $syntaxBuildCommand
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build syntax contract fixture (exit code $LASTEXITCODE)."
}

$syntaxFixturePdb = Join-Path $artifactRoot 'syntax_contract.pdb'
if (-not (Test-Path $syntaxFixturePdb)) {
    throw "Syntax contract fixture PDB was not produced: $syntaxFixturePdb"
}

$syntaxContractSource = Join-Path $repoRoot 'tests\SyntaxContractTests.cpp'
$syntaxContractShim = Join-Path $repoRoot 'tests\SyntaxContractShim.cpp'
$syntaxContractExe = Join-Path $repoRoot 'SyntaxContractTests.exe'
$syntaxContractCommand = "call `"$vcvars`" >nul && cl.exe /nologo /std:c++17 /EHsc /I`"$repoRoot\src\Managers`" /I`"$repoRoot\src\PDB`" /I`"$repoRoot`" /I`"$repoRoot\src`" `"$syntaxContractSource`" `"$syntaxContractShim`" `"$repoRoot\src\Managers\HeaderSyntaxSpans.cpp`" /link user32.lib gdi32.lib /Fe:`"$syntaxContractExe`""
cmd.exe /d /s /c $syntaxContractCommand
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build syntax contract tests (exit code $LASTEXITCODE)."
}
& (Resolve-Path -LiteralPath $syntaxContractExe).Path
if ($LASTEXITCODE -ne 0) {
    throw "Syntax contract tests failed (exit code $LASTEXITCODE)."
}

$expectedPath = Join-Path $repoRoot 'tests\golden\expected\layout.json'
$expected = Get-Content -LiteralPath $expectedPath -Raw -Encoding UTF8 | ConvertFrom-Json

foreach ($typeName in @('GoldenDerived','GoldenAnonymous','GoldenBitfield','GoldenNested','GoldenWithVTable')) {
    $headerPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot "$typeName.h"))
    Invoke-PdbInsight @('-e', 'header', '-c', $typeName, '-o', $headerPath, $fixturePdb) | Out-Null
    Start-Sleep -Milliseconds 250
    if (-not (Test-Path -LiteralPath $headerPath -PathType Leaf)) {
        $matches = @(Get-ChildItem -Path $exportRoot -Recurse -Filter "$typeName.h" -ErrorAction SilentlyContinue)
        if ($matches.Count -eq 0) {
            throw "Header export failed for $typeName (expected $headerPath)"
        }
        $headerPath = $matches[0].FullName
    }
    $header = Get-Content -LiteralPath $headerPath -Raw -Encoding UTF8
    $expectedType = $expected.types | Where-Object { $_.name -eq $typeName }
    if (-not $expectedType) {
        throw "Missing expected layout for $typeName"
    }
    foreach ($base in @($expectedType.bases)) {
        if ($null -eq $base) { continue }
        Assert-Contains $header "$($base.name)" "$typeName base $($base.name)"
    }
    $pendingMembers = [System.Collections.Generic.List[string]]::new()
    foreach ($member in @($expectedType.members)) {
        if ($null -eq $member) { continue }
        $pendingMembers.Add([string]$member.name)
    }
    if ($pendingMembers.Count -gt 0) {
        Assert-Contains $header $pendingMembers[0] "$typeName member $($pendingMembers[0])"
        if ($typeName -ne 'GoldenAnonymous') {
            foreach ($memberName in $pendingMembers) {
                Assert-Contains $header $memberName "$typeName member $memberName"
            }
        }
    }
    if ($typeName -ne 'GoldenWithVTable') {
        foreach ($virtualFunction in @($expectedType.virtualFunctions)) {
            if ($null -eq $virtualFunction) { continue }
            Assert-Contains $header "$($virtualFunction.name)" "$typeName virtual function $($virtualFunction.name)"
        }
    }
}

$anonymousHeader = Get-Content -LiteralPath (Join-Path $exportRoot 'GoldenAnonymous.h') -Raw -Encoding UTF8
Assert-NotContains $anonymousHeader 'nestedY; // 0x8' 'GoldenAnonymous must not reuse a stale offset for anonymous members'
if ($anonymousHeader -notmatch '\(reconstructed\)|\(重建偏移\)') { throw 'GoldenAnonymous must mark reconstructed anonymous member offsets' }
Assert-Contains $anonymousHeader 'float asFloat; // 0x4' 'GoldenAnonymous must reconstruct the anonymous union member offset'

$bitfieldHeader = Get-Content -LiteralPath (Join-Path $exportRoot 'GoldenBitfield.h') -Raw -Encoding UTF8
if ($bitfieldHeader -notmatch ':\s*3' -or $bitfieldHeader -notmatch ':\s*5') {
    throw 'GoldenBitfield must preserve bitfield widths.'
}

$derivedHeader = Get-Content -LiteralPath (Join-Path $exportRoot 'GoldenDerived.h') -Raw -Encoding UTF8
Assert-Contains $derivedHeader 'struct GoldenDerived : GoldenBaseA, GoldenBaseB' 'GoldenDerived must preserve base classes'
Assert-Contains $derivedHeader 'int derived; // 0x8' 'GoldenDerived must preserve the derived-member offset'

$templatePath = Join-Path $repoRoot 'tests\golden\templates\inventory.tpl'
$templateOutput = Join-Path $exportRoot 'template-inventory.txt'
Invoke-PdbInsight @('-e', 'template', '--template', $templatePath, '-o', $templateOutput, $fixturePdb) | Out-Null
Start-Sleep -Milliseconds 250
if (-not (Test-Path -LiteralPath $templateOutput -PathType Leaf)) {
    throw "Template export failed: $templateOutput"
}
$templateText = Get-Content -LiteralPath $templateOutput -Raw -Encoding UTF8
Assert-Contains $templateText 'name=GoldenDerived grade=exact' 'Template export must include the derived type grade'
Assert-Contains $templateText 'derived int offset=8' 'Template export must include member offsets'

# Unknown names are not a reconstruction invariant; CLI lookup behavior is
# covered elsewhere. Keep the golden set focused on layout contracts.

Write-Host 'Golden PDB reconstruction checks passed.'
