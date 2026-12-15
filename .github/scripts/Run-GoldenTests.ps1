<#
.SYNOPSIS
    Generate the golden PDB fixture and validate the emitted header/layout
    contract against tests/golden/expected.

.PARAMETER ExePath
    Path to the built "PDB Insight.exe".

.PARAMETER Configuration
    Configuration directory name (Release or Debug), used to locate the
    fixture's generated PDB.

.PARAMETER LargePdbPath
    Optional path to a real, large PDB. When supplied, the suite checks that a
    targeted --type query completes quickly and produces only matching records,
    which guards the large-PDB filtering contract without checking a big binary
    into the repository.

.PARAMETER LargeFilter
    Optional --type filter used by the large-PDB gate. Defaults to 'std::'.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$ExePath,

    [Parameter(Mandatory = $true)]
    [string]$Configuration,

    [string]$LargePdbPath = '',

    [string]$LargeFilter = ''
)

$ErrorActionPreference = 'Stop'

function Invoke-PdbInsight {
    param([string[]]$Arguments)
    $info = [Diagnostics.ProcessStartInfo]::new($ExePath)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = $info.StandardErrorEncoding = [Text.Encoding]::UTF8
    foreach ($arg in $Arguments) { $info.ArgumentList.Add($arg) }
    $process = [Diagnostics.Process]::Start($info)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        $process.WaitForExit()
        $output = ($stdout.Result + $stderr.Result) -split '\r?\n'
        $exitCode = $process.ExitCode
    } finally {
        $process.Dispose()
    }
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
function Read-TextWhenAvailable {
    param(
        [string]$Path,
        [int]$TimeoutSeconds = 10
    )
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        if (Test-Path -LiteralPath $Path -PathType Leaf) {
            try {
                return Get-Content -LiteralPath $Path -Raw -Encoding UTF8 -ErrorAction Stop
            } catch {
                # Exporters publish through a temp file and rename it into place;
                # Windows can briefly hold the destination open during that
                # transition. Wait for readability instead of failing the gate.
            }
        }
        Start-Sleep -Milliseconds 100
    }
    throw "Timed out waiting for readable export: $Path"
}


$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$fixtureSource = Join-Path $repoRoot 'tests\golden\fixtures\golden_types.cpp'
$fixtureV2Source = Join-Path $repoRoot 'tests\golden\fixtures\golden_types_v2.cpp'
$syntaxFixtureSource = Join-Path $repoRoot 'tests\golden\fixtures\syntax_contract.cpp'
$artifactRoot = Join-Path $repoRoot ".tmp-build\golden\$Configuration"
$exportRoot = Join-Path $artifactRoot 'exports'
New-Item -ItemType Directory -Path $artifactRoot -Force | Out-Null
New-Item -ItemType Directory -Path $exportRoot -Force | Out-Null

$fixtureDll = Join-Path $artifactRoot 'golden_types.dll'
$fixtureV2Dll = Join-Path $artifactRoot 'golden_types_v2.dll'
$syntaxFixtureDll = Join-Path $artifactRoot 'syntax_contract.dll'
$fixtureCache = Join-Path $artifactRoot 'golden_types.pdb.pdbcache'
$fixtureV2Cache = Join-Path $artifactRoot 'golden_types_v2.pdb.pdbcache'
$syntaxFixtureCache = Join-Path $artifactRoot 'syntax_contract.pdb.pdbcache'

# Use a hermetic configuration so the suite does not depend on whatever
# config.ini the developer's x64\Release directory happens to contain.
$sourceDirectory = Split-Path -Parent ([System.IO.Path]::GetFullPath($ExePath))
$exeDirectory = Join-Path $artifactRoot 'bin'
New-Item -ItemType Directory -Path $exeDirectory -Force | Out-Null
Copy-Item -LiteralPath $ExePath, (Join-Path $sourceDirectory 'msdia140.dll') -Destination $exeDirectory -Force
$ExePath = Join-Path $exeDirectory (Split-Path -Leaf $ExePath)
$configPath = Join-Path $exeDirectory 'config.ini'
if (Test-Path -LiteralPath $configPath) {
    Remove-Item -LiteralPath $configPath -Force
}
$configLines = @(
    'language=en-US'
    'numberMode=0'
    'expandBaseClasses=1'
    'exportFlattenNamespaces=0'
    'exportExpandAnonymousAggregates=1'
    'exportRemoveVoidParams=1'
    'exportIDACompatible=0'
    'exportIncludeEnumsInEnumsH=1'
    'exportReconstructNestedTypes=1'
)
Set-Content -LiteralPath $configPath -Value $configLines -Encoding UTF8

# Both language catalogs must stay valid, free of duplicate keys, and in parity
# on key set. The header generator renders localized comments, so a missing
# translation would silently fall back to the English default at runtime.
$languageFiles = @(
    (Join-Path $repoRoot 'i18n\en-US.json'),
    (Join-Path $repoRoot 'i18n\zh-CN.json')
)
$languageKeys = @{}
foreach ($languageFile in $languageFiles) {
    if (-not (Test-Path -LiteralPath $languageFile -PathType Leaf)) {
        throw "Language catalog is missing: $languageFile"
    }
    $languageRaw = Get-Content -LiteralPath $languageFile -Raw -Encoding UTF8
    $parsed = $languageRaw | ConvertFrom-Json
    $keys = @($parsed.PSObject.Properties.Name)
    if ($keys.Count -eq 0) {
        throw "Language catalog has no entries: $languageFile"
    }
    $allMatches = [regex]::Matches($languageRaw, '"([a-zA-Z0-9_]+)"\s*:')
    $declaredKeys = @($allMatches | ForEach-Object { $_.Groups[1].Value })
    $duplicates = @($declaredKeys | Group-Object | Where-Object { $_.Count -gt 1 })
    if ($duplicates.Count -gt 0) {
        $names = ($duplicates | ForEach-Object { $_.Name }) -join ', '
        throw "Language catalog has duplicate keys ($languageFile): $names"
    }
    $languageKeys[$languageFile] = $keys
}
$keySets = @($languageKeys.Values)
for ($i = 1; $i -lt $keySets.Count; ++$i) {
    $missing = @($keySets[0] | Where-Object { $keySets[$i] -notcontains $_ })
    if ($missing.Count -gt 0) {
        throw ("Language catalogs are out of parity; keys missing in {0}: {1}" -f
            $languageFiles[$i], ($missing -join ', '))
    }
}

$staleArtifacts = @(
    (Join-Path $artifactRoot 'golden_types.dll'),
    (Join-Path $artifactRoot 'golden_types.exp'),
    (Join-Path $artifactRoot 'golden_types.lib'),
    (Join-Path $artifactRoot 'golden_types.obj'),
    (Join-Path $artifactRoot 'golden_types.pdb'),
    $fixtureCache,
    (Join-Path $artifactRoot 'golden_types_v2.dll'),
    (Join-Path $artifactRoot 'golden_types_v2.exp'),
    (Join-Path $artifactRoot 'golden_types_v2.lib'),
    (Join-Path $artifactRoot 'golden_types_v2.obj'),
    (Join-Path $artifactRoot 'golden_types_v2.pdb'),
    $fixtureV2Cache,
    (Join-Path $artifactRoot 'syntax_contract.dll'),
    (Join-Path $artifactRoot 'syntax_contract.exp'),
    (Join-Path $artifactRoot 'syntax_contract.lib'),
    (Join-Path $artifactRoot 'syntax_contract.obj'),
    (Join-Path $artifactRoot 'syntax_contract.pdb'),
    $syntaxFixtureCache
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

$v2BuildCommand = "call `"$vcvars`" >nul && cl.exe /nologo /std:c++17 /EHsc /LD /Zi /FS /Fd`"$artifactRoot\golden_types_v2.pdb`" /Fo`"$artifactRoot\\`" `"$fixtureV2Source`" /link /OUT:`"$fixtureV2Dll`" /DEBUG"
cmd.exe /d /s /c $v2BuildCommand
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build golden v2 fixture (exit code $LASTEXITCODE)."
}
$fixtureV2Pdb = Join-Path $artifactRoot 'golden_types_v2.pdb'
if (-not (Test-Path $fixtureV2Pdb)) {
    throw "Golden v2 fixture PDB was not produced: $fixtureV2Pdb"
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
$syntaxContractCommand = "call `"$vcvars`" >nul && cl.exe /nologo /std:c++17 /EHsc /I`"$repoRoot\src\Managers`" /I`"$repoRoot\src\PDB`" /I`"$repoRoot`" /I`"$repoRoot\src`" `"$syntaxContractSource`" `"$syntaxContractShim`" `"$repoRoot\src\Managers\HeaderSyntaxSpans.cpp`" `"$repoRoot\src\Managers\HeaderRenderPlan.cpp`" `"$repoRoot\src\Managers\LayoutDetailRows.cpp`" `"$repoRoot\src\PDB\AbiDiffer.cpp`" `"$repoRoot\src\PDB\PDBExporter.cpp`" `"$repoRoot\src\PDB\PDBHeaderGenerator.cpp`" `"$repoRoot\src\PDB\TypeLayoutModel.cpp`" `"$repoRoot\src\PDB\PDBCache.cpp`" `"$repoRoot\src\PDB\TypeOverrideStore.cpp`" /link user32.lib gdi32.lib shlwapi.lib /Fe:`"$syntaxContractExe`""
cmd.exe /d /s /c $syntaxContractCommand
if ($LASTEXITCODE -ne 0) {
    throw "Failed to build syntax contract tests (exit code $LASTEXITCODE)."
}
& (Resolve-Path -LiteralPath $syntaxContractExe).Path
if ($LASTEXITCODE -ne 0) {
    throw "Syntax contract tests failed (exit code $LASTEXITCODE)."
}
foreach ($syntaxTempArtifact in @(
    $syntaxContractExe,
    (Join-Path $repoRoot 'SyntaxContractTests.obj'),
    (Join-Path $repoRoot 'SyntaxContractShim.obj'),
    (Join-Path $repoRoot 'PDBCache.obj'),
    (Join-Path $repoRoot 'syntax_contract.exp')
)) {
    if (Test-Path -LiteralPath $syntaxTempArtifact) {
        Remove-Item -LiteralPath $syntaxTempArtifact -Force
    }
}

$expectedPath = Join-Path $repoRoot 'tests\golden\expected\layout.json'
$expected = Get-Content -LiteralPath $expectedPath -Raw -Encoding UTF8 | ConvertFrom-Json
$formatRunStamp = [DateTime]::UtcNow.Ticks

$layoutHeader = Join-Path $exportRoot 'Layouts.h'
$layoutCheck = Join-Path $repoRoot 'tests\golden\fixtures\layout_check.cpp'
$layoutExe = Join-Path $artifactRoot 'layout_check.exe'
$layoutCache = Join-Path $artifactRoot "layout-$formatRunStamp.pdbcache"
$layoutProcess = Start-Process -FilePath $ExePath -WindowStyle Hidden -Wait -PassThru `
    -ArgumentList @('-q', '--cache', "`"$layoutCache`"", '-e', 'fullheader', '--header-mode',
                    'compilable', '-o', "`"$layoutHeader`"", "`"$fixturePdb`"")
if ($layoutProcess.ExitCode -ne 0) { throw 'C++ layout header export failed.' }
$checkCommand = "call `"$vcvars`" >nul && cl.exe /nologo /std:c++17 /utf-8 /EHsc /I`"$exportRoot`" /Fo`"$artifactRoot\layout_check.obj`" /Fe:`"$layoutExe`" `"$layoutCheck`" /link /IMPLIB:`"$artifactRoot\layout_check.lib`""
& cmd.exe /d /c $checkCommand
if ($LASTEXITCODE -ne 0) { throw 'Generated C++ layout size/offset checks failed.' }
& $layoutExe
if ($LASTEXITCODE -ne 0) { throw 'Generated bitfield storage does not match the fixture.' }

# A torn frame is not a complete cache. Replay only the validated prefix.
$part = "$layoutCache.part"
$interrupted = Join-Path $artifactRoot 'interrupted.pdbcache'
Copy-Item -LiteralPath $layoutCache -Destination $part
$stream = [IO.File]::OpenWrite($part)
try { $stream.SetLength([long]($stream.Length * 0.7)) } finally { $stream.Dispose() }
Move-Item -LiteralPath $layoutCache -Destination $interrupted -Force
$resumed = Join-Path $exportRoot 'resumed.h'
$resumeLog = Join-Path $artifactRoot 'resume.log'
$resumeProcess = Start-Process -FilePath $ExePath -WindowStyle Hidden -Wait -PassThru `
    -RedirectStandardOutput $resumeLog -ArgumentList @('-q', '--cache', "`"$layoutCache`"",
    '--cache-status', '-e', 'fullheader', '--header-mode', 'compilable', '-o', "`"$resumed`"", "`"$fixturePdb`"")
if ($resumeProcess.ExitCode -ne 0 -or
    (Get-Content -Raw -LiteralPath $resumeLog) -notmatch 'Cache resumed: [1-9]' -or
    (Get-FileHash $layoutCache).Hash -ne (Get-FileHash $interrupted).Hash -or
    (Get-FileHash $layoutHeader).Hash -ne (Get-FileHash $resumed).Hash) {
    throw 'Resumed analysis differs from a clean parse.'
}
$cached = Join-Path $exportRoot 'cached.h'
$cachedProcess = Start-Process -FilePath $ExePath -WindowStyle Hidden -Wait -PassThru `
    -ArgumentList @('-q', '-e', 'fullheader', '--header-mode', 'compilable',
                    '-o', "`"$cached`"", "`"$layoutCache`"")
if ($cachedProcess.ExitCode -ne 0 -or (Get-FileHash $cached).Hash -ne (Get-FileHash $layoutHeader).Hash) {
    throw 'Reopening a completed cache changed the layout.'
}
$probe = Join-Path $artifactRoot 'probe.pdb'
Copy-Item -LiteralPath $fixturePdb -Destination $probe -Force
foreach ($argsToReject in @(
    @('-q', '--cache', "`"$probe`"", "`"$probe`""),
    @('-q', '-e', 'fullheader', '--header-mode', 'compilable', '-o', "`"$probe`"", "`"$probe`""),
    @('-q', '-e', 'header', '--header-mode', 'compilable', '-c', 'GoldenDerived', "`"$probe`""),
    @('-q', '-e', 'fullheader', '--header-mode', 'compilable', '--type', 'GoldenDerived', "`"$probe`"")
)) {
    $bad = Start-Process -FilePath $ExePath -WindowStyle Hidden -Wait -PassThru -ArgumentList $argsToReject
    if ($bad.ExitCode -eq 0 -or (Get-FileHash $probe).Hash -ne (Get-FileHash $fixturePdb).Hash) {
        throw "Invalid export was accepted or changed the input: $argsToReject"
    }
}
$stream = [IO.File]::Open($layoutCache, 'Open', 'ReadWrite')
try {
    $stream.Position = [long]($stream.Length / 2)
    $byte = $stream.ReadByte()
    $stream.Position--
    $stream.WriteByte($byte -bxor 1)
} finally { $stream.Dispose() }
$bad = Start-Process -FilePath $ExePath -WindowStyle Hidden -Wait -PassThru `
    -ArgumentList @('-q', '--cache-status', "`"$layoutCache`"")
if ($bad.ExitCode -eq 0) { throw 'A corrupt journal was accepted.' }
Remove-Item -LiteralPath $layoutCache, $interrupted, $probe
Write-Host 'Compiled C++ size, offset, bitfield and cache recovery checks passed.'

foreach ($typeName in @('GoldenDerived','GoldenAnonymous','GoldenFlattenedUnionTail','GoldenLeadingThenFlattenedUnion','GoldenSharedTail','GoldenNestedAnonymous','GoldenAnonymousStructWithUnion','GoldenBitfield','GoldenNested','GoldenWithVTable')) {
    $headerPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot "$typeName-$formatRunStamp.h"))
    Invoke-PdbInsight @('--no-cache', '-e', 'header', '-c', $typeName, '-o', $headerPath, $fixturePdb) | Out-Null
    $headerDeadline = (Get-Date).AddSeconds(10)
    while ((Get-Date) -lt $headerDeadline -and
           -not (Test-Path -LiteralPath $headerPath -PathType Leaf)) {
        Start-Sleep -Milliseconds 100
    }
    if (-not (Test-Path -LiteralPath $headerPath -PathType Leaf)) {
        $matches = @(Get-ChildItem -Path $exportRoot -Recurse -Filter "$typeName.h" -ErrorAction SilentlyContinue)
        $matches = @($matches | Where-Object { $_.Name -notlike '*.tmp*' })
        if ($matches.Count -eq 0) {
            throw "Header export failed for $typeName (expected $headerPath)"
        }
        $headerPath = $matches[0].FullName
    }
    $header = Read-TextWhenAvailable -Path $headerPath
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

$anonymousHeader = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenAnonymous-$formatRunStamp.h") -Raw -Encoding UTF8
Assert-Contains $anonymousHeader 'float asFloat; // 0x0' 'GoldenAnonymous must keep the union member at its true shared offset'
Assert-Contains $anonymousHeader 'int nestedX; // 0x4' 'GoldenAnonymous nested struct must follow the union'
Assert-Contains $anonymousHeader 'int nestedY; // 0x8' 'GoldenAnonymous nested struct must advance normally'
Assert-NotContains $anonymousHeader '(reconstructed)' 'GoldenAnonymous offsets come from the PDB and must not be reconstructed'
Assert-Contains $anonymousHeader 'union' 'GoldenAnonymous flattened union group must be rendered as a union'

$flattenedTailHeader = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenFlattenedUnionTail-$formatRunStamp.h") -Raw -Encoding UTF8
Assert-Contains $flattenedTailHeader 'int leading; // 0x0' 'GoldenFlattenedUnionTail leading member must stay at 0x0'
Assert-Contains $flattenedTailHeader 'int second; // 0x4' 'GoldenFlattenedUnionTail second member must stay at 0x4'
Assert-Contains $flattenedTailHeader 'void *asGameObject; // 0x8' 'GoldenFlattenedUnionTail overlapping tail must stay at 0x8'
Assert-Contains $flattenedTailHeader 'int asGridY; // 0x8' 'GoldenFlattenedUnionTail overlapping tail must keep the shared offset'
Assert-NotContains $flattenedTailHeader '(reconstructed)' 'GoldenFlattenedUnionTail offsets must not be reconstructed'
Assert-Contains $flattenedTailHeader 'union' 'GoldenFlattenedUnionTail must render its overlapping tail as a union'

$leadingUnionHeader = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenLeadingThenFlattenedUnion-$formatRunStamp.h") -Raw -Encoding UTF8
Assert-Contains $leadingUnionHeader 'int leading; // 0x0' 'GoldenLeadingThenFlattenedUnion leading member must stay at 0x0'
Assert-Contains $leadingUnionHeader 'int second; // 0x4' 'GoldenLeadingThenFlattenedUnion second member must stay at 0x4'
Assert-Contains $leadingUnionHeader 'float asFloat; // 0x8' 'GoldenLeadingThenFlattenedUnion union member must stay at 0x8'
Assert-NotContains $leadingUnionHeader '(reconstructed)' 'GoldenLeadingThenFlattenedUnion offsets must not be reconstructed'
Assert-NotContains $leadingUnionHeader 'asFloat; // 0x0' 'GoldenLeadingThenFlattenedUnion leading pair must not be collapsed into an all-zero record'
Assert-Contains $leadingUnionHeader 'union' 'GoldenLeadingThenFlattenedUnion must render its overlapping tail as a union'

$renderItemLikeHeader = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenSharedTail-$formatRunStamp.h") -Raw -Encoding UTF8
Assert-Contains $renderItemLikeHeader 'int mKind; // 0x0' 'GoldenSharedTail first member must stay at 0x0'
Assert-Contains $renderItemLikeHeader 'int mDepth; // 0x4' 'GoldenSharedTail second member must stay at 0x4'
Assert-Contains $renderItemLikeHeader 'void *mSource; // 0x8' 'GoldenSharedTail union member must stay at 0x8'
Assert-NotContains $renderItemLikeHeader 'mKind; // 0x4' 'GoldenSharedTail first member must not be rebuilt sequentially'

$nestedAnonymousHeader = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenNestedAnonymous-$formatRunStamp.h") -Raw -Encoding UTF8
Assert-Contains $nestedAnonymousHeader 'union' 'GoldenNestedAnonymous must preserve the nested anonymous union'
Assert-Contains $nestedAnonymousHeader 'int nestedTail; // 0x4' 'GoldenNestedAnonymous must advance after the nested union'
Assert-Contains $nestedAnonymousHeader 'int trailing; // 0x8' 'GoldenNestedAnonymous trailing member must stay at 0x8'
Assert-NotContains $nestedAnonymousHeader '(reconstructed)' 'GoldenNestedAnonymous offsets come from the PDB and must not be reconstructed'

# Indentation is part of the readability contract. Substring checks alone
# cannot catch a body drifting one extra level to the right, so assert the
# exact prefixes for a nested UDT and for members following an aggregate.
$nestedHeaderForIndent = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenNested-$formatRunStamp.h") -Raw -Encoding UTF8
if ($nestedHeaderForIndent -notmatch '(?m)^    struct Inner\r?$' -or
    $nestedHeaderForIndent -notmatch '(?m)^    \{\r?$' -or
    $nestedHeaderForIndent -notmatch '(?m)^        int value; // 0x0\r?$') {
    throw 'GoldenNested nested UDT body must be indented exactly two levels.'
}
if ($nestedHeaderForIndent -notmatch '(?m)^    GoldenNested::Inner inner; // 0x0\r?$' -or
    $nestedHeaderForIndent -notmatch '(?m)^    GoldenNested::Inner \*pointer; // 0x8\r?$') {
    throw 'Members following a nested UDT must return to the enclosing indentation.'
}

$anonymousHeaderForIndent = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenAnonymous-$formatRunStamp.h") -Raw -Encoding UTF8
if ($anonymousHeaderForIndent -notmatch '(?m)^    int nestedX; // 0x4\r?$' -or
    $anonymousHeaderForIndent -notmatch '(?m)^    int nestedY; // 0x8\r?$') {
    throw 'Members following an anonymous union must return to the enclosing indentation.'
}

$nestedAnonymousStructHeader = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenAnonymousStructWithUnion-$formatRunStamp.h") -Raw -Encoding UTF8
if ($nestedAnonymousStructHeader -notmatch '(?m)^    union\r?$') {
    throw 'GoldenAnonymousStructWithUnion must restore its flattened anonymous union.'
}
Assert-Contains $nestedAnonymousStructHeader 'int asInt; // 0x0' 'Nested anonymous union member must keep the inner aggregate offset'
Assert-Contains $nestedAnonymousStructHeader 'float asFloat; // 0x0' 'Nested anonymous union member must keep the inner aggregate offset'
Assert-Contains $nestedAnonymousStructHeader 'int tail; // 0x4' 'Nested anonymous struct tail must advance past the union'
Assert-Contains $nestedAnonymousStructHeader 'int trailing; // 0x8' 'Member after the anonymous struct must stay at the enclosing offset'

$bitfieldHeader = Get-Content -LiteralPath (Join-Path $exportRoot "GoldenBitfield-$formatRunStamp.h") -Raw -Encoding UTF8
if ($bitfieldHeader -notmatch ':\s*3' -or $bitfieldHeader -notmatch ':\s*5') {
    throw 'GoldenBitfield must preserve bitfield widths.'
}

# The CLI enums export must carry the graded enum declaration. The fixture
# forces the enum into the PDB by using it as a pointer parameter; otherwise the
# linker can omit an otherwise unreferenced enum type.
$enumsHeaderPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'enums.h'))
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'enums', '-o', $enumsHeaderPath, $fixturePdb) | Out-Null
$enumsDeadline = (Get-Date).AddSeconds(30)
while ((Get-Date) -lt $enumsDeadline) {
    if (Test-Path -LiteralPath $enumsHeaderPath -PathType Leaf) {
        $enumsHeader = Get-Content -LiteralPath $enumsHeaderPath -Raw -Encoding UTF8
        if ($enumsHeader -match 'GoldenEnum') { break }
    }
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $enumsHeaderPath -PathType Leaf)) {
    throw "Enum export failed: $enumsHeaderPath"
}
$enumsHeader = Get-Content -LiteralPath $enumsHeaderPath -Raw -Encoding UTF8
if ($enumsHeader -notmatch 'grade[:\s]+exact' -and $enumsHeader -notmatch '等级[:\s]+exact') {
    throw 'Enum export must report the exact reconstruction grade.'
}
Assert-Contains $enumsHeader 'enum GoldenEnum : unsigned short' 'Enum export must preserve the underlying type'
Assert-Contains $enumsHeader 'GoldenEnum_Zero = 0x0' 'Enum export must preserve enum values'

# CSV and XML are consumed by external tools; they must carry the same grade
# information as the header and JSON surfaces.
$classesCsvPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'classes.csv'))
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'classes-csv', '-o', $classesCsvPath, $fixturePdb) | Out-Null
$csvDeadline = (Get-Date).AddSeconds(30)
while ((Get-Date) -lt $csvDeadline) {
    if (Test-Path -LiteralPath $classesCsvPath -PathType Leaf) {
        $classesCsv = Get-Content -LiteralPath $classesCsvPath -Raw -Encoding UTF8
        if ($classesCsv -match 'GoldenDerived') { break }
    }
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $classesCsvPath -PathType Leaf)) {
    throw "CSV export failed: $classesCsvPath"
}
$classesCsv = Get-Content -LiteralPath $classesCsvPath -Raw -Encoding UTF8
Assert-Contains $classesCsv 'Class Name,Grade,Issues,Member Name' 'CSV export must include grade and issue columns'
Assert-Contains $classesCsv 'GoldenDerived' 'CSV export must include GoldenDerived in the class list'
Assert-Contains $classesCsv 'GoldenNested' 'Classes CSV export must include structs in the same inventory file'

$xmlPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'export.xml'))
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'xml', '-o', $xmlPath, $fixturePdb) | Out-Null
$xmlDeadline = (Get-Date).AddSeconds(30)
$lastXmlLength = -1
while ((Get-Date) -lt $xmlDeadline) {
    if (Test-Path -LiteralPath $xmlPath -PathType Leaf) {
        $xmlText = Get-Content -LiteralPath $xmlPath -Raw -Encoding UTF8
        if ($xmlText -match 'GoldenDerived' -and $xmlText.Length -eq $lastXmlLength) { break }
        $lastXmlLength = $xmlText.Length
    }
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $xmlPath -PathType Leaf)) {
    throw "XML export failed: $xmlPath"
}
$xmlText = Get-Content -LiteralPath $xmlPath -Raw -Encoding UTF8
if ($xmlText -notmatch 'grade="(exact|partial|layout-only|unresolved)"') {
    throw 'XML export must attach a reconstruction grade to each type record.'
}
$xmlDerivedOffset = $xmlText.IndexOf('name="GoldenDerived"')
if ($xmlDerivedOffset -lt 0) {
    throw 'XML export must include GoldenDerived for structured issue checks.'
}
$xmlDerivedLength = [Math]::Min(1800, $xmlText.Length - $xmlDerivedOffset)
$xmlDerived = $xmlText.Substring($xmlDerivedOffset, $xmlDerivedLength)
if ($xmlDerived -notmatch '<Issues') {
    throw 'XML export must carry reconstruction issues for GoldenDerived.'
}
if ($xmlDerived -notmatch 'code="alignment_inferred"') {
    throw 'XML export must expose structured issue codes, not only a grade attribute.'
}
$xmlEnumStart = $xmlText.IndexOf('<Enum name="GoldenEnum"')
if ($xmlEnumStart -lt 0) {
    throw 'XML export must include GoldenEnum.'
}
$xmlEnumLength = [Math]::Min(1200, $xmlText.Length - $xmlEnumStart)
$xmlEnum = $xmlText.Substring($xmlEnumStart, $xmlEnumLength)
if ($xmlEnum -notmatch 'grade="exact"') {
    throw 'XML enum export must carry the exact reconstruction grade.'
}

$derivedHeaderPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenDerived.h'))
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'header', '-c', 'GoldenDerived', '-o', $derivedHeaderPath, $fixturePdb) | Out-Null
$derivedHeaderDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $derivedHeaderDeadline -and
       -not (Test-Path -LiteralPath $derivedHeaderPath -PathType Leaf)) {
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path -LiteralPath $derivedHeaderPath -PathType Leaf)) {
    throw "GoldenDerived header export failed: $derivedHeaderPath"
}
$derivedHeader = Get-Content -LiteralPath $derivedHeaderPath -Raw -Encoding UTF8
Assert-Contains $derivedHeader 'int derived; // 0x8' 'GoldenDerived must preserve the derived-member offset'
Assert-Contains $derivedHeader 'struct GoldenDerived : GoldenBaseA, GoldenBaseB' 'GoldenDerived must preserve base classes'
# Type-recovery override: --rename must flow through the shared header pipeline
# so a corrected base-class spelling appears in emitted headers.
$overrideHeaderPath = Join-Path $exportRoot 'GoldenDerived_overridden.h'
Invoke-PdbInsight @('-q', '--no-cache', '--rename', 'GoldenBaseA=RenamedBaseA',
    '-e', 'header', '-c', 'GoldenDerived', '-o', $overrideHeaderPath, $fixturePdb) | Out-Null
$overrideDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $overrideDeadline) {
    if (Test-Path -LiteralPath $overrideHeaderPath -PathType Leaf) { break }
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path -LiteralPath $overrideHeaderPath -PathType Leaf)) {
    throw '--rename header export produced no file.'
}
Assert-Contains (Get-Content -LiteralPath $overrideHeaderPath -Raw -Encoding UTF8) 'RenamedBaseA' '--rename must apply the corrected base-class spelling'

# Full replacement declarations are the other half of the type-recovery
# workbench contract. The replacement must be consumed by the shared header
# path, not merely persisted in the override profile.
$replacementHeaderPath = Join-Path $exportRoot 'GoldenDerived_replaced.h'
$replacementDeclaration = 'struct GoldenDerived { int recovered; };'
Invoke-PdbInsight @('-q', '--no-cache', '--declaration',
    "GoldenDerived=$replacementDeclaration", '-e', 'header', '-c',
    'GoldenDerived', '-o', $replacementHeaderPath, $fixturePdb) | Out-Null
$replacementDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $replacementDeadline) {
    if (Test-Path -LiteralPath $replacementHeaderPath -PathType Leaf) { break }
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path -LiteralPath $replacementHeaderPath -PathType Leaf)) {
    throw '--declaration header export produced no file.'
}
$replacementHeader = Get-Content -LiteralPath $replacementHeaderPath -Raw -Encoding UTF8
if ($replacementHeader -notmatch [regex]::Escape($replacementDeclaration)) {
    throw '--declaration must replace the reconstructed type declaration.'
}

# Structured layout contract. The JSON export is the canonical machine-readable
# representation; assert offsets, sizes, bases, grades and vtable slots against
# the expected model instead of relying on header text only.
if ($derivedHeader -notmatch 'grade:\s*exact' -and $derivedHeader -notmatch '等级[::]\s*exact') {
    throw 'GoldenDerived header must report reconstruction grade exact.'
}

$layoutJsonPath = Join-Path $exportRoot 'layout.json'
$layout = $null
for ($exportAttempt = 0; $exportAttempt -lt 3 -and -not $layout; ++$exportAttempt) {
    if (Test-Path -LiteralPath $layoutJsonPath) { Remove-Item -LiteralPath $layoutJsonPath -Force }
    Invoke-PdbInsight @('-q', '--no-cache', '-e', 'json', '-o', $layoutJsonPath, $fixturePdb) | Out-Null
    $deadline = (Get-Date).AddSeconds(20)
    while ((Get-Date) -lt $deadline) {
        try {
            $candidate = Get-Content -LiteralPath $layoutJsonPath -Raw -Encoding UTF8 | ConvertFrom-Json
            if ($candidate.types.Count -gt 0) { $layout = $candidate; break }
        } catch { }
        Start-Sleep -Milliseconds 150
    }
}
if (-not $layout) {
    throw "JSON layout export failed or produced no types: $layoutJsonPath"
}
if ($layout.schema -ne 'pdb-insight.layout/4' -or $layout.schemaVersion -ne 4) {
    throw "Unexpected layout schema: $($layout.schema)"
}
$typesByName = @{}
foreach ($type in @($layout.types)) {
    if (-not $typesByName.ContainsKey($type.name)) {
        $typesByName[$type.name] = $type
    }
}

$derivedLayout = $typesByName['GoldenDerived']
if (-not $derivedLayout) { throw 'JSON layout is missing GoldenDerived.' }
if ($derivedLayout.grade -ne 'exact') { throw "GoldenDerived grade was '$($derivedLayout.grade)', expected 'exact'." }
if ($derivedLayout.size -ne 12) { throw "GoldenDerived size was $($derivedLayout.size), expected 12." }
$derivedMembers = @{}
foreach ($member in @($derivedLayout.members)) { $derivedMembers[$member.name] = $member }
if (-not $derivedMembers.ContainsKey('derived') -or $derivedMembers['derived'].offset -ne 8) {
    throw 'GoldenDerived JSON member offset for derived must be 8.'
}
if (@($derivedLayout.bases).Count -ne 2) { throw 'GoldenDerived must report two bases.' }
if ($derivedLayout.bases[0].name -ne 'GoldenBaseA' -or $derivedLayout.bases[0].offset -ne 0) {
    throw 'GoldenDerived first base must be GoldenBaseA at offset 0.'
}
if ($derivedLayout.bases[1].name -ne 'GoldenBaseB' -or $derivedLayout.bases[1].offset -ne 4) {
    throw 'GoldenDerived second base must be GoldenBaseB at offset 4.'
}

# Padded multiple inheritance: the second base is 8-byte aligned, so it must
# land at 8 rather than immediately after the 4-byte first base. A "sum of
# base sizes" reconstruction would place it at 4 and get every later offset
# wrong, which is the exact class of bug this fixture guards.
$paddedLayout = $typesByName['GoldenPaddedDerived']
if (-not $paddedLayout) { throw 'JSON layout is missing GoldenPaddedDerived.' }
if ($paddedLayout.grade -ne 'exact') {
    throw "GoldenPaddedDerived grade was '$($paddedLayout.grade)', expected 'exact'."
}
if ($paddedLayout.size -ne 24) {
    throw "GoldenPaddedDerived size was $($paddedLayout.size), expected 24."
}
if (@($paddedLayout.bases).Count -ne 2) {
    throw 'GoldenPaddedDerived must report two bases.'
}
if ($paddedLayout.bases[0].name -ne 'GoldenBaseA' -or $paddedLayout.bases[0].offset -ne 0) {
    throw 'GoldenPaddedDerived first base must be GoldenBaseA at offset 0.'
}
if ($paddedLayout.bases[1].name -ne 'GoldenPaddedBase' -or $paddedLayout.bases[1].offset -ne 8) {
    throw "GoldenPaddedDerived second base must be GoldenPaddedBase at padded offset 8, got '$($paddedLayout.bases[1].offset)'."
}
$paddedMembers = @{}
foreach ($member in @($paddedLayout.members)) { $paddedMembers[$member.name] = $member }
foreach ($pair in @{ baseA = 0; wide = 8; tail = 16 }.GetEnumerator()) {
    if (-not $paddedMembers.ContainsKey($pair.Key) -or $paddedMembers[$pair.Key].offset -ne $pair.Value) {
        throw "GoldenPaddedDerived member '$($pair.Key)' must sit at offset $($pair.Value)."
    }
}

$anonymousLayout = $typesByName['GoldenAnonymous']
if (-not $anonymousLayout) { throw 'JSON layout is missing GoldenAnonymous.' }
if ($anonymousLayout.grade -ne 'exact') {
    throw "GoldenAnonymous grade was '$($anonymousLayout.grade)', expected 'exact'."
}
$anonymousOffsets = @{}
$anonymousUnionFlags = @{}
$anonymousUnionGroups = @{}
foreach ($member in @($anonymousLayout.members)) {
    $anonymousOffsets[[string]$member.name] = $member.offset
    $anonymousUnionFlags[[string]$member.name] = [bool]$member.isUnionMember
    $anonymousUnionGroups[[string]$member.name] = [int]$member.unionGroup
}
foreach ($pair in @{ asInt = 0; asFloat = 0; nestedX = 4; nestedY = 8 }.GetEnumerator()) {
    if (-not $anonymousOffsets.ContainsKey($pair.Key) -or $anonymousOffsets[$pair.Key] -ne $pair.Value) {
        throw "GoldenAnonymous member '$($pair.Key)' must sit at offset $($pair.Value)."
    }
}
foreach ($memberName in @('asInt', 'asFloat')) {
    if (-not $anonymousUnionFlags[$memberName]) {
        throw "GoldenAnonymous member '$memberName' must be marked as a flattened union member."
    }
    if ($anonymousUnionGroups[$memberName] -ne 1) {
        throw "GoldenAnonymous member '$memberName' must report unionGroup 1."
    }
}
foreach ($memberName in @('nestedX', 'nestedY')) {
    if ($anonymousUnionFlags[$memberName]) {
        throw "GoldenAnonymous member '$memberName' must not be marked as a union member."
    }
}


$flattenedTailLayout = $typesByName['GoldenFlattenedUnionTail']
if (-not $flattenedTailLayout) { throw 'JSON layout is missing GoldenFlattenedUnionTail.' }
if ($flattenedTailLayout.grade -ne 'exact') {
    throw "GoldenFlattenedUnionTail grade was '$($flattenedTailLayout.grade)', expected 'exact'."
}
$flattenedTailOffsets = @{}
$flattenedTailFlags = @{}
$flattenedTailGroups = @{}
foreach ($member in @($flattenedTailLayout.members)) {
    $flattenedTailOffsets[[string]$member.name] = $member.offset
    $flattenedTailFlags[[string]$member.name] = [bool]$member.isUnionMember
    $flattenedTailGroups[[string]$member.name] = [int]$member.unionGroup
}
foreach ($pair in @{ leading = 0; second = 4; asGameObject = 8; asSource = 8; asTarget = 8; asValue = 8; asGridY = 8 }.GetEnumerator()) {
    if (-not $flattenedTailOffsets.ContainsKey($pair.Key) -or $flattenedTailOffsets[$pair.Key] -ne $pair.Value) {
        throw "GoldenFlattenedUnionTail member '$($pair.Key)' must sit at offset $($pair.Value)."
    }
}
foreach ($memberName in @('asGameObject', 'asSource', 'asTarget', 'asValue', 'asGridY')) {
    if (-not $flattenedTailFlags[$memberName]) {
        throw "GoldenFlattenedUnionTail member '$memberName' must be marked as a flattened union member."
    }
    if ($flattenedTailGroups[$memberName] -ne 1) {
        throw "GoldenFlattenedUnionTail member '$memberName' must report unionGroup 1."
    }
}
foreach ($memberName in @('leading', 'second')) {
    if ($flattenedTailFlags[$memberName]) {
        throw "GoldenFlattenedUnionTail member '$memberName' must not be marked as a union member."
    }
}

$bitfieldLayout = $typesByName['GoldenBitfield']
if (-not $bitfieldLayout) { throw 'JSON layout is missing GoldenBitfield.' }
$bitfieldMembers = @{}
foreach ($member in @($bitfieldLayout.members)) { $bitfieldMembers[$member.name] = $member }
if ($bitfieldMembers['low'].bitSize -ne 3 -or $bitfieldMembers['low'].bitPosition -ne 0) {
    throw 'GoldenBitfield low must be bit 0 width 3.'
}
if ($bitfieldMembers['high'].bitSize -ne 5 -or $bitfieldMembers['high'].bitPosition -ne 3) {
    throw 'GoldenBitfield high must be bit 3 width 5.'
}
if ($bitfieldMembers['rest'].bitSize -ne 24 -or $bitfieldMembers['rest'].bitPosition -ne 8) {
    throw 'GoldenBitfield rest must be bit 8 width 24.'
}

$nestedLayout = $typesByName['GoldenNested']
if (-not $nestedLayout) { throw 'JSON layout is missing GoldenNested.' }
$nestedMembers = @{}
foreach ($member in @($nestedLayout.members)) { $nestedMembers[$member.name] = $member }
if ($nestedMembers['inner'].type -ne 'GoldenNested::Inner' -or $nestedMembers['inner'].offset -ne 0) {
    throw 'GoldenNested inner must preserve its nested type spelling and offset 0.'
}
if ($nestedMembers['pointer'].type -ne 'GoldenNested::Inner *' -or $nestedMembers['pointer'].offset -ne 8) {
    throw 'GoldenNested pointer must preserve its nested type spelling and offset 8.'
}
$nestedTypeEntries = @($nestedLayout.nestedTypes)
if ($nestedTypeEntries.Count -lt 1) {
    throw 'GoldenNested must expose its nested UDT in the structured layout model.'
}
if ($nestedTypeEntries[0].name -ne 'Inner' -or $nestedTypeEntries[0].kind -ne 'struct') {
    throw "GoldenNested nested type must be reported as struct Inner, got '$($nestedTypeEntries[0].name)'."
}

$deepNestedLayout = $typesByName['GoldenNestedWithAnonymous']
if (-not $deepNestedLayout) { throw 'JSON layout is missing GoldenNestedWithAnonymous.' }
$deepNestedInner = @($deepNestedLayout.nestedTypes | Where-Object { $_.name -eq 'Inner' })
if ($deepNestedInner.Count -ne 1) {
    throw "GoldenNestedWithAnonymous must report exactly one nested Inner record, got $($deepNestedInner.Count)."
}
$deepNestedPayload = @($deepNestedInner[0].nestedTypes | Where-Object { $_.name -eq 'Payload' })
if ($deepNestedPayload.Count -ne 1) {
    throw "GoldenNestedWithAnonymous::Inner must report exactly one nested Payload record, got $($deepNestedPayload.Count)."
}
$deepNestedHeaderPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenNestedWithAnonymous.h'))
$nestedStructWithUnionLayout = $typesByName['GoldenAnonymousStructWithUnion']
if (-not $nestedStructWithUnionLayout) {
    throw 'JSON layout is missing GoldenAnonymousStructWithUnion.'
}
$nestedStructWithUnionMembers = @{}
foreach ($member in @($nestedStructWithUnionLayout.members)) {
    $nestedStructWithUnionMembers[[string]$member.name] = $member
}
if ($nestedStructWithUnionMembers['asInt'].offset -ne 0 -or
    $nestedStructWithUnionMembers['asFloat'].offset -ne 0 -or
    -not $nestedStructWithUnionMembers['asInt'].isUnionMember -or
    -not $nestedStructWithUnionMembers['asFloat'].isUnionMember) {
    throw 'GoldenAnonymousStructWithUnion must keep the nested union aliases at the shared inner offset.'
}
if ($nestedStructWithUnionMembers['asInt'].memberKind -ne 'union-group-member' -or
    $nestedStructWithUnionMembers['tail'].memberKind -ne 'field' -or
    $nestedStructWithUnionMembers['tail'].offset -ne 4 -or
    $nestedStructWithUnionMembers['trailing'].offset -ne 8) {
    throw 'GoldenAnonymousStructWithUnion must preserve the outer struct boundary and tail offsets.'
}

if (Test-Path -LiteralPath $deepNestedHeaderPath) {
    Remove-Item -LiteralPath $deepNestedHeaderPath -Force
}
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'header', '-c', 'GoldenNestedWithAnonymous', '-o', $deepNestedHeaderPath, $fixturePdb) | Out-Null
$deepNestedDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $deepNestedDeadline) {
    if (Test-Path -LiteralPath $deepNestedHeaderPath -PathType Leaf) { break }
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $deepNestedHeaderPath -PathType Leaf)) {
    throw "Deep nested header export failed: $deepNestedHeaderPath"
}
$deepNestedHeaderText = Get-Content -LiteralPath $deepNestedHeaderPath -Raw -Encoding UTF8
# Normalise line endings before an anchored match so the assertion is not
# sensitive to CRLF vs LF handling across PowerShell hosted on Windows/Linux.
$deepNestedHeaderText = $deepNestedHeaderText -replace "`r`n", "`n"
$payloadDeclarations = [regex]::Matches($deepNestedHeaderText, "(?m)^[ \t]*struct[ \t]+Payload[ \t]*\n").Count
if ($payloadDeclarations -ne 1) {
    throw "GoldenNestedWithAnonymous header must emit exactly one Payload declaration, got $payloadDeclarations."
}

# The nested-type reconstruction can be disabled through configuration. When it
# is off, the model must not claim nested types and the header must still parse.
$nestedConfigLines = Get-Content -LiteralPath $configPath -Encoding UTF8
$nestedConfigLines = $nestedConfigLines -replace '^exportReconstructNestedTypes=.*$', 'exportReconstructNestedTypes=0'
if (-not ($nestedConfigLines -match '^exportReconstructNestedTypes=')) {
    $nestedConfigLines += 'exportReconstructNestedTypes=0'
}
Set-Content -LiteralPath $configPath -Value $nestedConfigLines -Encoding UTF8
$nestedOffPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenNested_nested_off.json'))
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'json', '-o', $nestedOffPath, $fixturePdb) | Out-Null
$nestedOffDeadline = (Get-Date).AddSeconds(20)
$nestedOffLayout = $null
while ((Get-Date) -lt $nestedOffDeadline) {
    try {
        $nestedOffLayout = Get-Content -LiteralPath $nestedOffPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($nestedOffLayout.types.Count -gt 0) { break }
    } catch { }
    Start-Sleep -Milliseconds 150
}
if (-not $nestedOffLayout) { throw 'Nested-disabled JSON export failed.' }
if (@($nestedOffLayout.typesByName.GoldenNested.nestedTypes).Count -ne 0) {
    throw 'Disabling nested-type reconstruction must clear GoldenNested nestedTypes.'
}
$nestedConfigLines = $nestedConfigLines -replace '^exportReconstructNestedTypes=0$', 'exportReconstructNestedTypes=1'
Set-Content -LiteralPath $configPath -Value $nestedConfigLines -Encoding UTF8

$virtualBaseLayout = $typesByName['GoldenVirtualBase']
if (-not $virtualBaseLayout) { throw 'JSON layout is missing GoldenVirtualBase.' }
if ($virtualBaseLayout.size -ne 8) {
    throw "GoldenVirtualBase size was $($virtualBaseLayout.size), expected 8."
}
$expectedVirtualSlots = @{ '~GoldenVirtualBase' = 0; value = 1; __vecDelDtor = 2 }
$virtualSlotMap = @{}
foreach ($function in @($virtualBaseLayout.virtualFunctions)) {
    $virtualSlotMap[[string]$function.name] = $function.vtableIndex
}
foreach ($entry in $expectedVirtualSlots.GetEnumerator()) {
    if (-not $virtualSlotMap.ContainsKey($entry.Key) -or
        $virtualSlotMap[$entry.Key] -ne $entry.Value) {
        throw "GoldenVirtualBase virtual function '$($entry.Key)' must be at vtable slot $($entry.Value)."
    }
}

$withVTableLayout = $typesByName['GoldenWithVTable']
if (-not $withVTableLayout) { throw 'JSON layout is missing GoldenWithVTable.' }
if ($withVTableLayout.grade -ne 'layout-only') {
    throw "GoldenWithVTable grade was '$($withVTableLayout.grade)', expected 'layout-only'."
}
if ($withVTableLayout.bases[0].name -ne 'GoldenVirtualBase' -or $withVTableLayout.bases[0].offset -ne 0) {
    throw 'GoldenWithVTable must preserve GoldenVirtualBase at offset 0.'
}

$vtableLayout = $typesByName['GoldenWithVTable']
if (-not $vtableLayout) { throw 'JSON layout is missing GoldenWithVTable.' }
$slots = @($vtableLayout.virtualFunctions | Where-Object { $_.vtableIndex -ge 0 } | Sort-Object vtableIndex)
if ($slots.Count -lt 2) { throw 'GoldenWithVTable must report at least two vtable slots.' }
for ($i = 0; $i -lt $slots.Count; ++$i) {
    if ($slots[$i].vtableIndex -ne $i) {
        throw "GoldenWithVTable vtable indexes must be contiguous from 0; got $($slots[$i].vtableIndex) at position $i."
    }
}
Assert-Contains $derivedHeader 'int derived; // 0x8' 'GoldenDerived must preserve the derived-member offset'

# Virtual inheritance must not fabricate a second copy of a virtual base at
# offset 0. DIA reports offset 0 for the shared virtual base even though its
# subobject lives behind a vbptr, so expanded output has to skip it and record
# the limitation instead of printing misleading offsets.
$virtualDiamondLayout = $typesByName['GoldenVirtualDiamond']
if (-not $virtualDiamondLayout) { throw 'JSON layout is missing GoldenVirtualDiamond.' }
if ($virtualDiamondLayout.grade -ne 'layout-only') {
    throw "GoldenVirtualDiamond grade was '$($virtualDiamondLayout.grade)', expected 'layout-only'."
}
$virtualDiamondBaseNames = @($virtualDiamondLayout.bases | ForEach-Object { $_.name })
if ($virtualDiamondBaseNames -notcontains 'GoldenBaseA') {
    throw 'GoldenVirtualDiamond must record its virtual GoldenBaseA base.'
}
$virtualDiamondVirtualMembers = @($virtualDiamondLayout.members | Where-Object {
    $_.isBase -and $_.type -eq 'int' -and $_.offset -eq 0 })
if ($virtualDiamondVirtualMembers.Count -gt 0) {
    throw 'GoldenVirtualDiamond must not expand the shared virtual base at offset 0.'
}
$virtualDiamondIssues = @($virtualDiamondLayout.issues | ForEach-Object { $_.code })
if ($virtualDiamondIssues -notcontains 'virtual_base') {
    throw 'GoldenVirtualDiamond must record a virtual_base issue when the virtual base cannot be flattened.'
}
$virtualDiamondHeaderPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenVirtualDiamond.h'))
if (Test-Path -LiteralPath $virtualDiamondHeaderPath) {
    Remove-Item -LiteralPath $virtualDiamondHeaderPath -Force
}
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'header', '-c', 'GoldenVirtualDiamond', '-o', $virtualDiamondHeaderPath, $fixturePdb) | Out-Null
$virtualDiamondDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $virtualDiamondDeadline -and
       -not (Test-Path -LiteralPath $virtualDiamondHeaderPath -PathType Leaf)) {
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $virtualDiamondHeaderPath -PathType Leaf)) {
    throw "Virtual diamond header export failed: $virtualDiamondHeaderPath"
}
$virtualDiamondHeader = Get-Content -LiteralPath $virtualDiamondHeaderPath -Raw -Encoding UTF8
if ($virtualDiamondHeader -notmatch 'virtual GoldenBaseA') {
    throw 'GoldenVirtualDiamond header must keep the virtual base spelling in the declaration.'
}
if ($virtualDiamondHeader -match 'int baseA; // 0x0') {
    throw 'GoldenVirtualDiamond header must not emit the virtual base member at offset 0.'
}

# Instantiated templates must survive with a readable specialization name and a
# partial grade instead of a flattened synthetic identifier.
$templateHeaderPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenTemplate.h'))
Invoke-PdbInsight @('--no-cache', '-e', 'header', '-c', 'GoldenTemplate<int>', '-o', $templateHeaderPath, $fixturePdb) | Out-Null
$templateHeaderDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $templateHeaderDeadline -and
       -not (Test-Path -LiteralPath $templateHeaderPath -PathType Leaf)) {
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path -LiteralPath $templateHeaderPath -PathType Leaf)) {
    throw "Template header export failed: $templateHeaderPath"
}
$templateHeader = Get-Content -LiteralPath $templateHeaderPath -Raw -Encoding UTF8
Assert-Contains $templateHeader 'struct GoldenTemplate<int>' 'Instantiated template must keep its readable specialization name'
if ($templateHeader -notmatch 'partial') {
    throw 'Instantiated template header must be graded partial.'
}
if ($templateHeader -match 'GoldenTemplate_int_') {
    throw 'Instantiated template header must not flatten to a synthetic identifier.'
}
if ($templateHeader -notmatch 'source-level template parameters' -and
    $templateHeader -notmatch '源码级模板参数') {
    throw 'Partial template headers must explain how template information is represented.'
}

$usesTemplateLayout = $typesByName['GoldenUsesTemplate']
if (-not $usesTemplateLayout) { throw 'JSON layout is missing GoldenUsesTemplate.' }
if ($usesTemplateLayout.grade -ne 'partial') {
    throw "GoldenUsesTemplate grade was '$($usesTemplateLayout.grade)', expected 'partial'."
}
$templateInstanceLayout = $typesByName['GoldenTemplate<int>']
if (-not $templateInstanceLayout) { throw 'JSON layout is missing GoldenTemplate<int>.' }
if (-not $templateInstanceLayout.templateInstance.isInstance -or
    $templateInstanceLayout.templateInstance.baseName -ne 'GoldenTemplate' -or
    @($templateInstanceLayout.templateInstance.arguments).Count -ne 1 -or
    $templateInstanceLayout.templateInstance.arguments[0] -ne 'int') {
    throw 'GoldenTemplate<int> JSON must expose structured template identity baseName=GoldenTemplate arguments=[int].'
}

# A type that combines a template instantiation with an external pointer target
# must stay partial: the instantiation is readable, but the target UDT is not
# defined here. This guards against either over-claiming exact or collapsing to
# layout-only.
$mixedLayout = $typesByName['GoldenTemplateWithExternal']
if (-not $mixedLayout) { throw 'JSON layout is missing GoldenTemplateWithExternal.' }
if ($mixedLayout.grade -ne 'partial') {
    throw "GoldenTemplateWithExternal grade was '$($mixedLayout.grade)', expected 'partial'."
}
if ($mixedLayout.compileability.blocksCompile -ne $false -or
    $mixedLayout.compileability.requiresExternalDeclarations -ne $false) {
    throw 'GoldenTemplateWithExternal must stay partial without treating a forward-declared pointer target as a compile block in this fixture.'
}

$templateLayout = $typesByName['GoldenTemplate<int>']
if (-not $templateLayout) { throw 'JSON layout is missing GoldenTemplate<int>.' }
if ($templateLayout.compileability.blocksCompile -ne $false -or
    $templateLayout.compileability.requiresExternalDeclarations -ne $false) {
    throw 'GoldenTemplate<int> must report that template readability alone does not block compilation or require external declarations.'
}

$externalBaseJsonPath = Join-Path $exportRoot 'external-base-json'
New-Item -ItemType Directory -Path $externalBaseJsonPath -Force | Out-Null
$externalBaseLayoutPath = Join-Path $externalBaseJsonPath 'layout.json'
if (Test-Path -LiteralPath $externalBaseLayoutPath) {
    Remove-Item -LiteralPath $externalBaseLayoutPath -Force
}
Invoke-PdbInsight @('-q', '--no-cache', '--type', 'GoldenInheritsExternal',
    '--no-base-types', '-e', 'json', '-o', $externalBaseLayoutPath, $fixturePdb) | Out-Null
$externalBaseDeadline = (Get-Date).AddSeconds(20)
$externalBaseLayout = $null
while ((Get-Date) -lt $externalBaseDeadline) {
    try {
        $candidate = Get-Content -LiteralPath $externalBaseLayoutPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($candidate.types.Count -gt 0) { $externalBaseLayout = $candidate; break }
    } catch { }
    Start-Sleep -Milliseconds 100
}
if (-not $externalBaseLayout) {
    throw 'External-base JSON export produced no layout.'
}
$externalBaseType = @($externalBaseLayout.types | Where-Object { $_.name -eq 'GoldenInheritsExternal' })[0]
if (-not $externalBaseType) {
    throw 'External-base JSON export is missing GoldenInheritsExternal.'
}
if ($externalBaseType.grade -ne 'layout-only') {
    throw "GoldenInheritsExternal grade was '$($externalBaseType.grade)', expected 'layout-only'."
}
$externalBaseIssueCodes = @($externalBaseType.issues | ForEach-Object { $_.code })
if ($externalBaseIssueCodes -notcontains 'external_base') {
    throw 'GoldenInheritsExternal must report external_base as the reason it is layout-only.'
}
if ($externalBaseType.compileability.requiresExternalDeclarations -ne $true) {
    throw 'GoldenInheritsExternal must report that a supplied base declaration unblocks compilation.'
}

$mixedHeaderPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenTemplateWithExternal.h'))
Invoke-PdbInsight @('--no-cache', '-e', 'header', '-c', 'GoldenTemplateWithExternal', '-o', $mixedHeaderPath, $fixturePdb) | Out-Null
$mixedDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $mixedDeadline) {
    if (Test-Path -LiteralPath $mixedHeaderPath -PathType Leaf) { break }
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $mixedHeaderPath -PathType Leaf)) {
    throw "Mixed template/external header export failed: $mixedHeaderPath"
}
$mixedHeader = Get-Content -LiteralPath $mixedHeaderPath -Raw -Encoding UTF8
Assert-Contains $mixedHeader 'struct GoldenTemplateWithExternal' 'Mixed type must keep its readable name'
Assert-Contains $mixedHeader 'GoldenTemplate<int>' 'Mixed type must keep the readable template instantiation'
if ($mixedHeader -notmatch 'partial') {
    throw 'A type with a readable template instantiation and an external pointer target must be graded partial.'
}

# Grade precedence. The four grades encode *why* a declaration is weak, and the
# distinction is load-bearing:
#   - unresolved_type / anonymous_type / cyclic_base => `unresolved`, because
#     the caller cannot repair a missing identity.
#   - external_type / external_base / virtual_base => `layout-only`, because the
#     offsets are real and supplying a declaration unblocks the compile.
#   - nothing above but template spelling gaps => `partial`.
# This loop pins that contract so a future issue-type change cannot silently
# collapse the taxonomy back into "everything unknown is unresolved".
foreach ($type in @($layout.types)) {
    $codes = @($type.issues | ForEach-Object { $_.code })
    $hasUnresolvedIdentity = $codes -contains 'unresolved_type' -or
        $codes -contains 'anonymous_type'
    $hasResolvableDependency = $codes -contains 'external_type' -or
        $codes -contains 'external_base' -or
        $codes -contains 'virtual_base'
    if ($hasUnresolvedIdentity -and $type.grade -ne 'unresolved') {
        throw "Type '$($type.name)' has unresolved identity issues but was graded '$($type.grade)'."
    }
    if ($hasResolvableDependency -and -not $hasUnresolvedIdentity -and
        $type.grade -ne 'layout-only') {
        throw "Type '$($type.name)' has only a resolvable dependency but was graded '$($type.grade)', expected 'layout-only'."
    }
}

$templatePath = Join-Path $repoRoot 'tests\golden\templates\inventory.tpl'
$templateOutput = Join-Path $exportRoot 'template-inventory.txt'
Invoke-PdbInsight @('--no-cache', '-e', 'template', '--template', $templatePath, '-o', $templateOutput, $fixturePdb) | Out-Null
$templateOutputDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $templateOutputDeadline -and
       -not (Test-Path -LiteralPath $templateOutput -PathType Leaf)) {
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path -LiteralPath $templateOutput -PathType Leaf)) {
    throw "Template export failed: $templateOutput"
}
$templateText = Get-Content -LiteralPath $templateOutput -Raw -Encoding UTF8
if ($templateText -notmatch 'GoldenTemplate<int>') {
    throw 'Template export must include the readable specialization GoldenTemplate<int>.'
}
if ($templateText -match 'GoldenTemplate_int_') {
    throw 'Template export must not flatten template specializations to synthetic identifiers.'
}
Assert-Contains $templateText 'name=GoldenDerived grade=exact' 'Template export must include the derived type grade'
Assert-Contains $templateText 'derived int offset=8' 'Template export must include member offsets'
Assert-Contains $templateText 'GoldenBaseA offset=0 access=public' 'Template export must include base class offsets'
Assert-Contains $templateText 'GoldenTemplate<int>' 'Template export must include template specializations'
Assert-Contains $templateText '0 ~GoldenWithVTable' 'Template export must include vtable slots'
Assert-Contains $templateText 'GoldenUsesTemplate' 'Template export must include template users'
if ($templateText -notmatch 'template_instance: GoldenTemplate<int>') {
    throw 'Template export must include reconstruction issue details.'
}

# Scripted templates are the plugin surface: a template can filter, rename, and
# access the same structured fields as the JSON layout, including nested types
# and canonical display sections.
$customTemplatePath = Join-Path $repoRoot 'tests\golden\templates\custom_rules.tpl'
$customTemplateOutput = Join-Path $exportRoot 'template-custom-rules.txt'
if (Test-Path -LiteralPath $customTemplateOutput) { Remove-Item -LiteralPath $customTemplateOutput -Force }
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'template', '--template', $customTemplatePath, '-o', $customTemplateOutput, $fixturePdb) | Out-Null
$customDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $customDeadline) {
    if (Test-Path -LiteralPath $customTemplateOutput -PathType Leaf) {
        $candidateText = Get-Content -LiteralPath $customTemplateOutput -Raw -Encoding UTF8
        if ($candidateText -match 'nested=1') { break }
    }
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $customTemplateOutput -PathType Leaf)) {
    throw "Custom template export failed: $customTemplateOutput"
}
$customTemplateText = Get-Content -LiteralPath $customTemplateOutput -Raw -Encoding UTF8
Assert-Contains $customTemplateText 'nested=1' 'Templates must expose the structured nested-type count'
Assert-Contains $customTemplateText 'sections=nested-types' 'Templates must expose canonical display sections'
Assert-Contains $customTemplateText 'Inner kind=struct size=4' 'Templates must expand structured nested types'
if ($customTemplateText -match 'GoldenAnonymous|GoldenBitfield') {
    throw 'Template typeFilter must restrict output to the selected types.'
}
$typesByNamePropertyCount = $layout.typesByName.PSObject.Properties.Count
if ($typesByNamePropertyCount -le 0) {
    throw 'JSON layout must expose a typesByName dictionary.'
}
if ($layout.typesByName.GoldenDerived.grade -ne 'exact') {
    throw 'typesByName must preserve the GoldenDerived grade.'
}

# ABI diff must be part of the reconstruction contract, not a manual-only
# feature. The v2 fixture adds one type, grows GoldenDerived, and moves its
# second base from 0x4 to 0x8.
$abiDiffPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'abi-diff.json'))
if (Test-Path -LiteralPath $abiDiffPath) { Remove-Item -LiteralPath $abiDiffPath -Force }
Invoke-PdbInsight @('-q', '--no-cache', '--diff', $fixturePdb, '--diff-output', $abiDiffPath, $fixtureV2Pdb) | Out-Null
$abiDeadline = (Get-Date).AddSeconds(30)
while ((Get-Date) -lt $abiDeadline) {
    if (Test-Path -LiteralPath $abiDiffPath -PathType Leaf) {
        $abiText = Get-Content -LiteralPath $abiDiffPath -Raw -Encoding UTF8
        if ($abiText -match 'GoldenAdded') { break }
    }
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $abiDiffPath -PathType Leaf)) {
    throw "ABI diff export failed: $abiDiffPath"
}
$abiDiff = Get-Content -LiteralPath $abiDiffPath -Raw -Encoding UTF8 | ConvertFrom-Json
if ($abiDiff.schema -ne 'pdb-insight.abi-diff/1') {
    throw "Unexpected ABI diff schema: $($abiDiff.schema)"
}
$added = @($abiDiff.changes | Where-Object { $_.kind -eq 'type-added' -and $_.type -eq 'GoldenAdded' })
if ($added.Count -ne 1) {
    throw 'ABI diff must report GoldenAdded as a type addition.'
}
if ($added[0].breaking -ne $false) {
    throw 'Adding a type must not be marked as an ABI-breaking change.'
}
# Member- and vtable-level changes must always name the affected symbol; only
# whole-type additions/removals legitimately have no member detail.
$memberChangeKinds = @('member-overlap-changed','member-added','member-removed','member-offset-changed','member-size-changed','member-type-changed','virtual-function-added','virtual-function-removed','virtual-function-index-changed')
$emptyDetail = @($abiDiff.changes | Where-Object {
    $memberChangeKinds -contains $_.kind -and [string]::IsNullOrWhiteSpace([string]$_.detail)
})
if ($emptyDetail.Count -ne 0) {
    throw "ABI diff must not report member changes with an empty detail; found $($emptyDetail.Count)."
}
$derivedSize = @($abiDiff.changes | Where-Object { $_.kind -eq 'type-size-changed' -and $_.type -eq 'GoldenDerived' })
if ($derivedSize.Count -ne 1 -or $derivedSize[0].before -ne '0xc' -or $derivedSize[0].after -ne '0x18') {
    throw 'ABI diff must report the GoldenDerived size change from 0xc to 0x18.'
}
$derivedMemberType = @($abiDiff.changes | Where-Object { $_.kind -eq 'member-type-changed' -and $_.type -eq 'GoldenDerived' -and $_.detail -eq 'derived' })
if ($derivedMemberType.Count -ne 1 -or $derivedMemberType[0].after -ne 'long long') {
    throw 'ABI diff must report the GoldenDerived member type change to long long.'
}

# ABI diff must compare the structured member type and size, not only offsets.
# GoldenComplexDeclarations changes both the array extent and a function-pointer
# signature; neither change can be inferred from an offset move alone.
$complexArraySize = @($abiDiff.changes | Where-Object {
    $_.kind -eq 'member-size-changed' -and
    $_.type -eq 'GoldenComplexDeclarations' -and
    $_.detail -eq 'values' })
if ($complexArraySize.Count -ne 1 -or
    $complexArraySize[0].before -ne '0x10' -or
    $complexArraySize[0].after -ne '0x20') {
    throw 'ABI diff must report the GoldenComplexDeclarations array size change from 0x10 to 0x20.'
}
$complexCallbackType = @($abiDiff.changes | Where-Object {
    $_.kind -eq 'member-type-changed' -and
    $_.type -eq 'GoldenComplexDeclarations' -and
    $_.detail -eq 'callback' })
if ($complexCallbackType.Count -ne 1 -or
    $complexCallbackType[0].before -notmatch 'float' -or
    $complexCallbackType[0].after -notmatch 'double') {
    throw 'ABI diff must report the function-pointer signature change from float* to double*.'
}

$flattenedOverlap = @($abiDiff.changes | Where-Object { $_.kind -eq 'member-overlap-changed' -and $_.type -eq 'GoldenFlattenedUnionTail' })
if ($flattenedOverlap.Count -lt 1) {
    throw 'ABI diff must report the added anonymous-union alias as a member-overlap change.'
}
if ($flattenedOverlap[0].breaking -ne $true -or $flattenedOverlap[0].after -ne '6') {
    throw 'ABI diff must treat the new union alias as a breaking overlap change with 6 aliases.'
}
# The union alias participates as a real member as well, not only as an overlap
# count, so tooling can name the added field.
$scoreAlias = @($abiDiff.changes | Where-Object { $_.kind -eq 'member-added' -and $_.type -eq 'GoldenFlattenedUnionTail' -and $_.detail -eq 'asScore' })
if ($scoreAlias.Count -ne 1) {
    throw 'ABI diff must surface the added anonymous-union alias as a member addition.'
}
$derivedBaseMove = @($abiDiff.changes | Where-Object {
    $_.kind -eq 'base-changed' -and
    $_.type -eq 'GoldenDerived' -and
    $_.detail -eq 'base[1]' -and
    $_.before -eq 'GoldenBaseB@0x4' -and
    $_.after -eq 'GoldenBaseB@0x8' })
if ($derivedBaseMove.Count -ne 1) {
    throw 'ABI diff must report the GoldenBaseB base offset move from 0x4 to 0x8.'
}
if ($derivedBaseMove[0].breaking -ne $true) {
    throw 'A moved base-class offset must be marked as an ABI-breaking change.'
}
$vtableAdded = @($abiDiff.changes | Where-Object { $_.kind -eq 'virtual-function-added' -and $_.type -eq 'GoldenWithVTable' -and $_.detail -eq 'extraSlot' })
if ($vtableAdded.Count -ne 1) {
    throw 'ABI diff must report the added GoldenWithVTable virtual function.'
}
$bitfieldAdded = @($abiDiff.changes | Where-Object { $_.kind -eq 'member-added' -and $_.type -eq 'GoldenBitfield' -and $_.detail -eq 'extra' })
if ($bitfieldAdded.Count -ne 1) {
    throw 'ABI diff must report the added GoldenBitfield member.'
}
$vtableSlotChanged = @($abiDiff.changes | Where-Object { $_.kind -eq 'virtual-function-index-changed' -and $_.type -eq 'GoldenWithVTable' })
if ($vtableSlotChanged.Count -lt 1) {
    throw 'ABI diff must report moved sibling vtable slot indices as virtual-function-index-changed.'
}
if ($vtableSlotChanged[0].breaking -ne $true) {
    throw 'A changed vtable slot index must be marked as an ABI-breaking change.'
}
$vtablePayloadRemoved = @($abiDiff.changes | Where-Object { $_.kind -eq 'member-removed' -and $_.type -eq 'GoldenWithVTable' -and $_.detail -eq 'payload' })
if ($vtablePayloadRemoved.Count -lt 1) {
    throw 'ABI diff must report a removed GoldenWithVTable payload member.'
}
if ($vtablePayloadRemoved[0].breaking -ne $true) {
    throw 'A removed member must be marked as an ABI-breaking change.'
}

# Cross-surface consistency: the exported header text and the JSON layout model
# must describe the same type. This guards against the layout model and the
# RichEdit/header rendering path drifting apart.
function Assert-HeaderMatchesLayout {
    param([string]$TypeName, [string]$HeaderPath, $Layout)
    $headerText = Get-Content -LiteralPath $HeaderPath -Raw -Encoding UTF8
    # The reconstruction banner must agree with the model grade.
    if ($headerText -notmatch [regex]::Escape($Layout.grade)) {
        throw "$TypeName header must report grade '$($Layout.grade)' from the layout model."
    }
    foreach ($member in @($Layout.members)) {
        if ([string]::IsNullOrWhiteSpace($member.name)) { continue }
        if ($headerText -notmatch [regex]::Escape([string]$member.name)) {
            throw "$TypeName header is missing member '$($member.name)' from the layout model."
        }
        if ($member.offset -ne $null -and $Layout.grade -eq 'exact') {
            $expectedOffset = '0x{0:X}' -f [int]$member.offset
            if ($headerText -notmatch [regex]::Escape($expectedOffset)) {
                throw "$TypeName header must show member '$($member.name)' at $expectedOffset."
            }
        }
    }
}

# Pure-C (IDA-compatible) flattening is selected by configuration, so flip
# the hermetic config for this one export and restore it afterwards.
$idaConfigLines = Get-Content -LiteralPath $configPath -Encoding UTF8
$idaConfigLines = $idaConfigLines -replace '^exportIDACompatible=0$', 'exportIDACompatible=1'
Set-Content -LiteralPath $configPath -Value $idaConfigLines -Encoding UTF8
$pureCHeaderPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenDerived_ida.h'))
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'header', '-c', 'GoldenDerived', '-o', $pureCHeaderPath, $fixturePdb) | Out-Null
$pureCHeaderDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $pureCHeaderDeadline -and
       -not (Test-Path -LiteralPath $pureCHeaderPath -PathType Leaf)) {
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path -LiteralPath $pureCHeaderPath -PathType Leaf)) {
    throw "Pure-C header export failed: $pureCHeaderPath"
}
$pureCText = Get-Content -LiteralPath $pureCHeaderPath -Raw -Encoding UTF8
Assert-Contains $pureCText 'struct GoldenDerived' 'Pure-C header must declare the struct'
Assert-Contains $pureCText 'baseA' 'Pure-C header must flatten base-class members'
Assert-Contains $pureCText 'baseB' 'Pure-C header must flatten all non-virtual bases'
Assert-Contains $pureCText 'derived' 'Pure-C header must keep derived members'
if ($pureCText -notmatch 'int baseA; // 0x0') {
    throw 'Pure-C header must preserve flattened base member offsets.'
}
if ($pureCText -notmatch 'int derived; // 0x8') {
    throw 'Pure-C header must preserve derived member offsets.'
}
$pureCAnonymousPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenAnonymous_ida.h'))
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'header', '-c', 'GoldenAnonymous', '-o', $pureCAnonymousPath, $fixturePdb) | Out-Null
$pureCAnonymousDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $pureCAnonymousDeadline -and
       -not (Test-Path -LiteralPath $pureCAnonymousPath -PathType Leaf)) {
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path -LiteralPath $pureCAnonymousPath -PathType Leaf)) {
    throw "Pure-C anonymous header export failed: $pureCAnonymousPath"
}
$pureCAnonymousText = Get-Content -LiteralPath $pureCAnonymousPath -Raw -Encoding UTF8
Assert-Contains $pureCAnonymousText 'union' 'Pure-C header must restore the flattened anonymous union'
Assert-Contains $pureCAnonymousText 'float asFloat; // 0x0' 'Pure-C header must preserve shared anonymous-union offsets'
Assert-NotContains $pureCAnonymousText 'float asFloat; // 0x4' 'Pure-C header must not rebuild sequential anonymous-union offsets'

$idaConfigLines = $idaConfigLines -replace '^exportIDACompatible=1$', 'exportIDACompatible=0'
Set-Content -LiteralPath $configPath -Value $idaConfigLines -Encoding UTF8

$consistencyTypes = @('GoldenDerived', 'GoldenNested')
foreach ($consistencyType in $consistencyTypes) {
    $consistencyHeader = Join-Path $exportRoot "$consistencyType.h"
    Invoke-PdbInsight @('-q', '--no-cache', '-e', 'header', '-c', $consistencyType, '-o', $consistencyHeader, $fixturePdb) | Out-Null
    $consistencyDeadline = (Get-Date).AddSeconds(20)
    while ((Get-Date) -lt $consistencyDeadline -and
           -not (Test-Path -LiteralPath $consistencyHeader -PathType Leaf)) {
        Start-Sleep -Milliseconds 100
    }
    $consistencyLayout = $typesByName[$consistencyType]
    if (-not $consistencyLayout) { throw "JSON layout is missing $consistencyType for consistency checks." }
    $consistencyHeader = Join-Path $exportRoot "$consistencyType.h"
    if (-not (Test-Path -LiteralPath $consistencyHeader -PathType Leaf)) {
        throw "Header for $consistencyType is missing; cross-surface consistency cannot be checked."
    }
    Assert-HeaderMatchesLayout -TypeName $consistencyType -HeaderPath $consistencyHeader -Layout $consistencyLayout
}

# Generate the batch headers before the compileability checks consume them.
# The exporter writes each file asynchronously through a temporary sibling and
# renames it into place, so wait for the expected base records to appear.
$allHeadersRoot = Join-Path $exportRoot 'allheaders'
if (Test-Path -LiteralPath $allHeadersRoot) { Remove-Item -LiteralPath $allHeadersRoot -Recurse -Force }
Invoke-PdbInsight @('--no-cache', '-e', 'header', '-a', '-o', $allHeadersRoot, $fixturePdb) | Out-Null
$allHeadersCompileDeadline = (Get-Date).AddSeconds(30)
while ((Get-Date) -lt $allHeadersCompileDeadline) {
    $baseHeader = Test-Path -LiteralPath (Join-Path $allHeadersRoot 'GoldenBaseA.h') -PathType Leaf
    $derivedHeaderReady = Test-Path -LiteralPath (Join-Path $allHeadersRoot 'GoldenDerived.h') -PathType Leaf
    if ($baseHeader -and $derivedHeaderReady) { break }
    Start-Sleep -Milliseconds 250
}

# A grade is a contract: exact and partial fixture headers that do not require
# external declarations must compile when their local dependencies are present.
$compileRoot = Join-Path $artifactRoot 'header-compile'
New-Item -ItemType Directory -Path $compileRoot -Force | Out-Null
foreach ($compileTypeName in @('GoldenBaseA','GoldenBaseB','GoldenDerived','GoldenNested')) {
    $compileLayout = $typesByName[$compileTypeName]
    if (-not $compileLayout) { continue }
    if ($compileLayout.grade -notin @('exact', 'partial')) { continue }
    if ($compileLayout.compileability.blocksCompile -ne $false) { continue }
    $compileHeader = Join-Path (Join-Path $exportRoot 'allheaders') "$compileTypeName.h"
    if (-not (Test-Path -LiteralPath $compileHeader -PathType Leaf)) {
        throw "Header for $compileTypeName is missing; compileability cannot be checked."
    }
    $compileSource = Join-Path $compileRoot "$compileTypeName.cpp"
    $compileLog = Join-Path $compileRoot "$compileTypeName.log"
    $includeLines = @()
    foreach ($dependency in @('GoldenBaseA.h','GoldenBaseB.h')) {
        $dependencyPath = Join-Path (Join-Path $exportRoot 'allheaders') $dependency
        if ($compileTypeName -eq 'GoldenDerived' -and (Test-Path -LiteralPath $dependencyPath -PathType Leaf)) {
            $includeLines += "#include `"$($dependencyPath.Replace('\', '\\'))`""
        }
    }
    $includeLines += "#include `"$($compileHeader.Replace('\', '\\'))`""
    $compileText = ($includeLines -join "`r`n") + "`r`nint main() { return 0; }`r`n"
    Set-Content -LiteralPath $compileSource -Value $compileText -Encoding UTF8
    $compileCommand = "call `"$vcvars`" >nul && cl.exe /nologo /std:c++17 /EHsc /c `"$compileSource`" /Fo`"$compileRoot\\`""
    cmd.exe /d /s /c $compileCommand *> $compileLog
    if ($LASTEXITCODE -ne 0) {
        $compileOutput = Get-Content -LiteralPath $compileLog -Raw -Encoding UTF8 -ErrorAction SilentlyContinue
        throw "$compileTypeName header was graded $($compileLayout.grade) but did not compile. Output:`n$compileOutput"
    }
}

$cacheRoundTripPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenAnonymous_cache.h'))
Invoke-PdbInsight @('-q', '--no-cache', '-e', 'header', '-c', 'GoldenAnonymous', '-o', (Join-Path $exportRoot 'GoldenAnonymous_cache_warm.h'), $fixturePdb) | Out-Null
$cacheStatusPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenAnonymous_cache_status.h'))
# Redirect to a file and read it back: the executable writes UTF-16 to the
# console, while PowerShell pipeline capture can consume it before encoding.
$cacheStatusLog = Join-Path $exportRoot 'GoldenAnonymous_cache_status.log'
if (Test-Path -LiteralPath $cacheStatusLog) { Remove-Item -LiteralPath $cacheStatusLog -Force }
$cacheStatusProcess = Start-Process -FilePath $ExePath -ArgumentList @(
    '-q', '--cache-status', '-e', 'header', '-c', 'GoldenAnonymous',
    '-o', $cacheStatusPath, $fixturePdb
) -NoNewWindow -Wait -PassThru -RedirectStandardOutput $cacheStatusLog
if ($cacheStatusProcess.ExitCode -ne 0) {
    throw "PDB Insight cache-status probe failed with exit code $($cacheStatusProcess.ExitCode)"
}
$cacheStatusText = Get-Content -LiteralPath $cacheStatusLog -Raw -Encoding UTF8 -ErrorAction SilentlyContinue
if ([string]::IsNullOrWhiteSpace($cacheStatusText)) {
    throw 'CLI --cache-status produced no console output.'
}
if ($cacheStatusText -notmatch 'Cache: (hit|miss)') {
    throw "CLI --cache-status must report whether the module came from the parser cache. Got: $cacheStatusText"
}
# The cache key is the PDB70 GUID+Age identity. Operators and CI need it to
# confirm which binary a cache belongs to; a stat-only key would hide stale
# caches after a PDB is regenerated without changing its mtime.
if ($cacheStatusText -notmatch 'Cache key: [0-9A-F]{8}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{12}:') {
    throw "CLI --cache-status must print the PDB70 GUID+Age cache key. Got: $cacheStatusText"
}
# Custom template placeholder: the CLI override must reach the shared header
# renderer, and the banner must document the same spelling that the body uses.
$customPlaceholderHeaderPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenTemplateWithExternal_custom_placeholder.h'))
if (Test-Path -LiteralPath $customPlaceholderHeaderPath) {
    Remove-Item -LiteralPath $customPlaceholderHeaderPath -Force
}
Invoke-PdbInsight @('-q', '--no-cache', '--template-placeholder', 'TUnknown',
    '-e', 'header', '-c', 'GoldenTemplateWithExternal',
    '-o', $customPlaceholderHeaderPath, $fixturePdb) | Out-Null
$customPlaceholderDeadline = (Get-Date).AddSeconds(20)
$customPlaceholderHeader = ''
while ((Get-Date) -lt $customPlaceholderDeadline) {
    if (Test-Path -LiteralPath $customPlaceholderHeaderPath -PathType Leaf) {
        $customPlaceholderHeader = Get-Content -LiteralPath $customPlaceholderHeaderPath -Raw -Encoding UTF8 -ErrorAction SilentlyContinue
        if ($customPlaceholderHeader -match 'TUnknown') { break }
    }
    Start-Sleep -Milliseconds 100
}
if ([string]::IsNullOrWhiteSpace($customPlaceholderHeader)) {
    throw 'Custom placeholder header export produced no file.'
}
Assert-Contains $customPlaceholderHeader 'TUnknown' 'Custom template placeholder must appear in the rendered header.'
$placeholderBannerLines = @($customPlaceholderHeader -split "`r?`n" | Where-Object { $_ -match '^// ' -and $_ -match 'TUnknown' })
if ($placeholderBannerLines.Count -lt 1) {
    throw 'The header banner must document the configured placeholder.'
}
Invoke-PdbInsight @('-q', '-e', 'header', '-c', 'GoldenAnonymous', '-o', $cacheRoundTripPath, $fixturePdb) | Out-Null
$cacheDeadline = (Get-Date).AddSeconds(30)
while ((Get-Date) -lt $cacheDeadline) {
    if (Test-Path -LiteralPath $cacheRoundTripPath -PathType Leaf) { break }
    Start-Sleep -Milliseconds 150
}
if (-not (Test-Path -LiteralPath $cacheRoundTripPath -PathType Leaf)) {
    throw "Cached header export failed: $cacheRoundTripPath"
}
$cacheRoundTripText = Get-Content -LiteralPath $cacheRoundTripPath -Raw -Encoding UTF8
Assert-Contains $cacheRoundTripText 'union' 'Cached layout must preserve flattened anonymous-union grouping'
Assert-Contains $cacheRoundTripText 'float asFloat; // 0x0' 'Cached layout must preserve shared anonymous-union offsets'
# The parser cache must preserve the structured TypeRef, not just the rendered
# text. GoldenTemplateWithExternal carries a readable template instantiation and
# an external pointer target; after a cache round-trip the record must still
# report the same partial grade and issue set instead of silently becoming
# exact.
$cacheRoundTripJsonPath = [System.IO.Path]::GetFullPath((Join-Path $exportRoot 'GoldenTemplateWithExternal_cache.json'))
if (Test-Path -LiteralPath $cacheRoundTripJsonPath) {
    Remove-Item -LiteralPath $cacheRoundTripJsonPath -Force
}
Invoke-PdbInsight @('-q', '-e', 'json', '-o', $cacheRoundTripJsonPath, $fixturePdb) | Out-Null
$cacheJsonDeadline = (Get-Date).AddSeconds(30)
$cacheRoundTripJson = $null
while ((Get-Date) -lt $cacheJsonDeadline) {
    try {
        $candidate = Get-Content -LiteralPath $cacheRoundTripJsonPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($candidate.types.Count -gt 0) { $cacheRoundTripJson = $candidate; break }
    } catch { }
    Start-Sleep -Milliseconds 150
}
if (-not $cacheRoundTripJson) {
    throw "Cached JSON export failed: $cacheRoundTripJsonPath"
}
$cachedMixedType = @($cacheRoundTripJson.types | Where-Object { $_.name -eq 'GoldenTemplateWithExternal' })[0]
if (-not $cachedMixedType) {
    throw 'Cached JSON export is missing GoldenTemplateWithExternal.'
}
if ($cachedMixedType.grade -ne 'partial') {
    throw "Cached GoldenTemplateWithExternal grade was '$($cachedMixedType.grade)', expected 'partial'."
}
if (@($cachedMixedType.issues | Where-Object { $_.code -eq 'template_instance' }).Count -lt 1) {
    throw 'Cached GoldenTemplateWithExternal must preserve its template_instance issue.'
}

# CLI and GUI share the same exporters, but the CLI has its own format
# routing. Exercise every non-scripted export surface here so format
# regressions fail in CI even when the graphical paths are not touched.
$formatOutputs = [ordered]@{
    csv = Join-Path $exportRoot "formats\export-$formatRunStamp.csv"
    'classes-csv' = Join-Path $exportRoot "formats\classes-$formatRunStamp.csv"
    xml = Join-Path $exportRoot "formats\export-$formatRunStamp.xml"
    json = Join-Path $exportRoot "formats\layout-$formatRunStamp.json"
    enums = Join-Path $exportRoot "formats\enums-$formatRunStamp.h"
    idl = Join-Path $exportRoot "formats\export-$formatRunStamp.idl"
    rust = Join-Path $exportRoot "formats\layout-$formatRunStamp.rs"
    csharp = Join-Path $exportRoot "formats\layout-$formatRunStamp.cs"
    schema = Join-Path $exportRoot "formats\layout-$formatRunStamp.schema.json"
}
foreach ($format in $formatOutputs.Keys) {
    $formatPath = $formatOutputs[$format]
    $formatDir = Split-Path -Parent $formatPath
    New-Item -ItemType Directory -Path $formatDir -Force | Out-Null
    if (Test-Path -LiteralPath $formatPath) { Remove-Item -LiteralPath $formatPath -Force }
    Invoke-PdbInsight @('-q', '--no-cache', '-e', $format, '-o', $formatPath, $fixturePdb) | Out-Null
    $formatDeadline = (Get-Date).AddSeconds(30)
    while ((Get-Date) -lt $formatDeadline) {
        if (Test-Path -LiteralPath $formatPath -PathType Leaf) { break }
        Start-Sleep -Milliseconds 100
    }
    if (-not (Test-Path -LiteralPath $formatPath -PathType Leaf)) {
        throw "CLI export format '$format' did not produce $formatPath."
    }
}
Assert-Contains (Get-Content -LiteralPath $formatOutputs['csv'] -Raw -Encoding UTF8) '=== Functions ===' 'CLI csv export must produce the full inventory'
$summaryCsvText = Get-Content -LiteralPath $formatOutputs['csv'] -Raw -Encoding UTF8
if ($summaryCsvText -notmatch '(?m)^Kind,Name,Grade,Issues,Size,Alignment,Base Classes,Member Count,Virtual Function Count') {
    throw 'Full CSV class summary must expose kind and the shared layout-model counts.'
}
if ($summaryCsvText -notmatch '(?m)^struct,GoldenNested,') {
    throw 'Full CSV class summary must include structs, not only classes.'
}
if ($summaryCsvText -notmatch '(?m)^union,') {
    throw 'Full CSV class summary must include unions.'
}
if ($summaryCsvText -notmatch '(?m)^struct,GoldenAnonymous,.*,0x4,0\r?$') {
    throw 'Full CSV class summary must count the shared layout-model members for GoldenAnonymous.'
}
Assert-Contains (Get-Content -LiteralPath $formatOutputs['classes-csv'] -Raw -Encoding UTF8) 'GoldenNested' 'CLI classes-csv export must include structs'
$classesCsvText = Get-Content -LiteralPath $formatOutputs['classes-csv'] -Raw -Encoding UTF8
if ($classesCsvText -notmatch 'Member Type,Member Kind,Size,Offset') {
    throw 'CLI classes-csv export must expose member size in the member inventory.'
}
if ($classesCsvText -notmatch 'Union Group' -or $classesCsvText -notmatch 'Is Union Member') {
    throw 'CLI classes-csv export must expose the union-group and union-member flags.'
}
$anonymousCsvLine = @($classesCsvText -split "`r?`n" | Where-Object { $_ -match '^GoldenAnonymous,' -and $_ -match 'asFloat' })
if ($anonymousCsvLine.Count -eq 0) {
    throw 'CLI classes-csv export is missing the GoldenAnonymous union member row.'
}
if ($anonymousCsvLine[0] -notmatch ',true\s*$' -and $anonymousCsvLine[0] -notmatch ',true,') {
    throw 'CLI classes-csv export must mark flattened anonymous-union members as union members.'
}
$flattenedCsvLine = @($classesCsvText -split "`r?`n" | Where-Object { $_ -match '^GoldenFlattenedUnionTail,' -and $_ -match 'asGridY' })
if ($flattenedCsvLine.Count -eq 0 -or $flattenedCsvLine[0] -notmatch ',1,true,') {
    throw 'CLI classes-csv export must preserve flattened anonymous-union group identity.'
}

# Expanded base-class rows must stay in offset order and retain their origin
# base, because SDK regeneration consumes this file directly.
$expandedCsv = Join-Path $exportRoot 'formats\expanded-derived.csv'
if (Test-Path -LiteralPath $expandedCsv) { Remove-Item -LiteralPath $expandedCsv -Force }
Invoke-PdbInsight @('-q', '--no-cache', '--type', 'GoldenDerived',
    '--expand-base-classes', '-e', 'classes-csv', '-o', $expandedCsv, $fixturePdb) | Out-Null
$expandedDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $expandedDeadline) {
    if (Test-Path -LiteralPath $expandedCsv -PathType Leaf) { break }
    Start-Sleep -Milliseconds 100
}
if (-not (Test-Path -LiteralPath $expandedCsv -PathType Leaf)) {
    throw 'Expanded base-class CSV export produced no file.'
}
$expandedRows = @(Get-Content -LiteralPath $expandedCsv -Encoding UTF8 |
    Where-Object { $_ -match '^GoldenDerived,' })
if ($expandedRows.Count -lt 3) {
    throw "Expanded GoldenDerived CSV must expose base and derived members, saw $($expandedRows.Count) rows."
}
if ($expandedRows[0] -notmatch '^GoldenDerived,.*,GoldenBaseA::baseA,int,base,4,0,') {
    throw 'Expanded CSV must start with GoldenBaseA::baseA at offset 0.'
}
if ($expandedRows[1] -notmatch '^GoldenDerived,.*,GoldenBaseB::baseB,int,base,4,4,') {
    throw 'Expanded CSV must keep GoldenBaseB::baseB at offset 4.'
}
if ($expandedRows[2] -notmatch '^GoldenDerived,.*,derived,int,field,4,8,') {
    throw 'Expanded CSV must keep the derived member at offset 8.'
}
if ($expandedRows[0] -notmatch ',GoldenBaseA$') {
    throw 'Expanded CSV must record GoldenBaseA as the origin of inherited baseA.'
}
if ($expandedRows[1] -notmatch ',GoldenBaseB$') {
    throw 'Expanded CSV must record GoldenBaseB as the origin of inherited baseB.'
}
if ($expandedRows[2] -match ',[^,]+$') {
    throw 'Expanded CSV must leave the base-origin column empty for a direct member.'
}
Assert-Contains (Get-Content -LiteralPath $formatOutputs['xml'] -Raw -Encoding UTF8) 'grade="' 'CLI xml export must include reconstruction grades'
Assert-Contains (Get-Content -LiteralPath $formatOutputs['xml'] -Raw -Encoding UTF8) 'isUnionMember="true"' 'CLI xml export must expose flattened anonymous-union member flags'
Assert-Contains (Get-Content -LiteralPath $formatOutputs['xml'] -Raw -Encoding UTF8) 'unionGroup="1"' 'CLI xml export must expose flattened anonymous-union group identity'
Assert-Contains (Get-Content -LiteralPath $formatOutputs['xml'] -Raw -Encoding UTF8) 'isAnonymous="' 'CLI xml export must expose anonymity flags'

# The XML export must also carry expanded base-class members with their origin
# base and resolved offsets, so structured consumers see the same layout the
# classes-csv export does.
$xmlFullText = Get-Content -LiteralPath $formatOutputs['xml'] -Raw -Encoding UTF8
$xmlDerivedStruct = $xmlFullText.IndexOf('<Struct name="GoldenDerived"')
if ($xmlDerivedStruct -lt 0) {
    throw 'XML export must include the GoldenDerived struct.'
}
$xmlDerivedStructText = $xmlFullText.Substring($xmlDerivedStruct,
    [Math]::Min(1200, $xmlFullText.Length - $xmlDerivedStruct))
if ($xmlDerivedStructText -notmatch '<Member name="GoldenBaseA::baseA" type="int" offset="0"') {
    throw 'XML export must emit GoldenBaseA::baseA at offset 0 when base expansion is on.'
}
if ($xmlDerivedStructText -notmatch '<Member name="GoldenBaseB::baseB" type="int" offset="4"') {
    throw 'XML export must emit GoldenBaseB::baseB at offset 4 when base expansion is on.'
}
if ($xmlDerivedStructText -notmatch 'isBaseClass="true"') {
    throw 'XML export must mark expanded base-class members with isBaseClass.'
}
if ($xmlDerivedStructText -notmatch 'name="GoldenBaseA::baseA"[^>]*baseName="GoldenBaseA"') {
    throw 'XML export must record baseName=GoldenBaseA for an expanded base member.'
}
if ($xmlDerivedStructText -notmatch 'name="GoldenBaseB::baseB"[^>]*baseName="GoldenBaseB"') {
    throw 'XML export must record baseName=GoldenBaseB for an expanded base member.'
}
$formatJsonText = Get-Content -LiteralPath $formatOutputs['json'] -Raw -Encoding UTF8
Assert-Contains $formatJsonText '"schema": "pdb-insight.layout/4"' 'CLI json export must use the layout schema'
Assert-Contains $formatJsonText '"schemaVersion": 4' 'CLI json export must expose the numeric layout schema version'
Assert-Contains $formatJsonText '"unionGroup"' 'CLI json export schema must document union-group member metadata'
Assert-Contains $formatJsonText '"bitPosition", "bitSize"' 'CLI json export schema must document bitfield member metadata'

# Cross-format consistency gate: JSON, CSV, and XML must describe the same
# canonical member layout. This is the durable check for the RenderItem class
# of bug, where one surface rebuilt offsets while another consumed the model.
$formatLayout = Get-Content -LiteralPath $formatOutputs['json'] -Raw -Encoding UTF8 | ConvertFrom-Json
$classesCsvRows = @(ConvertFrom-Csv -InputObject $classesCsvText)
foreach ($typeName in @('GoldenAnonymous','GoldenComplexDeclarations')) {
    $layoutType = $formatLayout.types | Where-Object { $_.name -eq $typeName }
    if (-not $layoutType) {
        throw "Cross-format layout check is missing $typeName in JSON."
    }
    foreach ($member in @($layoutType.members)) {
        $csvRow = @($classesCsvRows | Where-Object {
            $_.'Class Name' -eq $typeName -and
            $_.'Member Name' -eq [string]$member.name })
        if ($csvRow.Count -ne 1) {
            throw "Cross-format layout check found $($csvRow.Count) CSV rows for $typeName::$($member.name)."
        }
        $csvKind = $csvRow[0].'Member Kind'
        $csvOffset = $csvRow[0].Offset
        if ($csvKind -ne $member.memberKind -or
            $csvOffset -ne [string]$member.offset) {
            throw "CSV and JSON disagree for $typeName::$($member.name): csv kind/offset=$csvKind/$csvOffset json=$($member.memberKind)/$($member.offset)."
        }
        $xmlMemberPattern = '<Member name="' + [regex]::Escape([string]$member.name) +
            '"[^>]*offset="' + [regex]::Escape([string]$member.offset) +
            '"[^>]*memberKind="' + [regex]::Escape([string]$member.memberKind) + '"'
        if ($xmlFullText -notmatch $xmlMemberPattern) {
            throw "XML and JSON disagree for $typeName::$($member.name)."
        }
    }
}
Assert-Contains $formatJsonText '"templateInstance": ["isInstance", "baseName", "arguments"]' 'CLI json export schema must document template instance metadata'
Assert-Contains $formatJsonText '"compileability": ["blocksCompile", "requiresExternalDeclarations"]' 'CLI json export schema must document compileability metadata'
Assert-Contains $formatJsonText '"nestedType": ["name", "kind", "size", "grade", "nestedTypes"]' 'CLI json export schema must document nested-type metadata'
Assert-Contains $formatJsonText '"displaySection": [' 'CLI json export schema must document display sections'
Assert-Contains $formatJsonText '"member": ["name", "type", "memberKind", "offset", "size", "access", "isBase", "baseName",' 'CLI json export schema must document canonical member kind and base-member origin'
# Expanded members must retain origin metadata in JSON just like CSV and XML,
# so scripted consumers can attribute inherited members without name parsing.
$formatJson = $formatJsonText | ConvertFrom-Json
$formatDerived = @($formatJson.types | Where-Object { $_.name -eq 'GoldenDerived' })[0]
if (-not $formatDerived) { throw 'CLI json export must include GoldenDerived.' }
$formatDerivedMembers = @{}
foreach ($member in @($formatDerived.members)) { $formatDerivedMembers[[string]$member.name] = $member }
if ($formatDerivedMembers['baseA'].memberKind -ne 'base') {
    throw 'JSON export must classify an expanded base member with memberKind=base.'
}
if ($formatDerivedMembers['derived'].memberKind -ne 'field') {
    throw 'JSON export must classify a direct data member with memberKind=field.'
}

# types and typesByName are two views of the same type. They must carry
# literally the same structured payload; a future edit to one emitter should not
# be able to silently leave the other behind.
function Convert-LayoutRowsToCanonical {
    param($Rows)
    @($Rows | ForEach-Object {
        ($_.PSObject.Properties | Sort-Object Name | ForEach-Object {
            "{0}={1}" -f $_.Name, $_.Value
        }) -join '|'
    }) -join ';'
}
$dictionaryComparableFields = @('kind','size','alignment','grade','bases','members',
    'displaySections','templateInstance','compileability','virtualFunctions')
foreach ($surfaceType in @($layout.types)) {
    $dictionaryType = $layout.typesByName.PSObject.Properties[$surfaceType.name]
    if ($null -eq $dictionaryType) {
        throw "typesByName is missing '$($surfaceType.name)'."
    }
    # A name can map to more than one ordered record (template/vendor duplicate
    # spellings). The dictionary entry documents the first surface, so compare
    # fields after the first occurrence.
    if (@($layout.types | Where-Object { $_.name -eq $surfaceType.name }).Count -gt 1 -and
        -not $script:seenDictionaryDuplicateNames) {
        $script:seenDictionaryDuplicateNames = @{}
    }
    if ($null -eq $script:seenDictionaryDuplicateNames) {
        $script:seenDictionaryDuplicateNames = @{}
    }
    if ($script:seenDictionaryDuplicateNames.ContainsKey($surfaceType.name)) {
        continue
    }
    $script:seenDictionaryDuplicateNames[$surfaceType.name] = $true
    foreach ($field in $dictionaryComparableFields) {
        $orderedValue = Convert-LayoutRowsToCanonical $surfaceType.$field
        $dictionaryValue = Convert-LayoutRowsToCanonical $dictionaryType.Value.$field
        if ($orderedValue -ne $dictionaryValue) {
            throw "types and typesByName disagree for '$($surfaceType.name)' field '$field'."
        }
    }
}
if ($formatDerivedMembers['baseA'].baseName -ne 'GoldenBaseA') {
    throw 'JSON export must record baseName=GoldenBaseA for an expanded base member.'
}
if ($formatDerivedMembers['baseB'].baseName -ne 'GoldenBaseB') {
    throw 'JSON export must record baseName=GoldenBaseB for an expanded base member.'
}
if ($formatDerivedMembers['derived'].baseName) {
    throw 'JSON export must leave baseName empty for a direct member.'
}

# Targeted export: --type must restrict bulk output to the requested records so
# very large PDBs can be processed without materializing every layout.
$filteredJsonPath = Join-Path $exportRoot 'GoldenDerived_filtered.json'
if (Test-Path -LiteralPath $filteredJsonPath) { Remove-Item -LiteralPath $filteredJsonPath -Force }
Invoke-PdbInsight @('-q', '--no-cache', '--type', 'GoldenDerived', '-e', 'json', '-o', $filteredJsonPath, $fixturePdb) | Out-Null
$filteredDeadline = (Get-Date).AddSeconds(20)
$filteredJson = $null
while ((Get-Date) -lt $filteredDeadline) {
    try {
        $filteredJson = Get-Content -LiteralPath $filteredJsonPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($filteredJson.types.Count -gt 0) { break }
    } catch { }
    Start-Sleep -Milliseconds 150
}
if (-not $filteredJson) { throw 'Targeted --type export produced no JSON.' }
$filteredTypeNames = @($filteredJson.types | ForEach-Object { $_.name })
# Default behavior keeps the selected type and its base classes so the emitted
# header can compile; unrelated fixture types must be dropped.
foreach ($required in @('GoldenDerived', 'GoldenBaseA', 'GoldenBaseB')) {
    if ($filteredTypeNames -notcontains $required) {
        throw "--type GoldenDerived must retain $required for compilability."
    }
}
foreach ($unrelated in @('GoldenAnonymous', 'GoldenFlattenedUnionTail', 'GoldenLeadingThenFlattenedUnion', 'GoldenSharedTail', 'GoldenBitfield')) {
    if ($filteredTypeNames -contains $unrelated) {
        throw "--type GoldenDerived must drop unrelated type $unrelated, but it was emitted."
    }
}
$filteredDerived = @($filteredJson.types | Where-Object { $_.name -eq 'GoldenDerived' })[0]
$filteredMemberNames = @($filteredDerived.members | ForEach-Object { $_.name })
if ($filteredMemberNames -notcontains 'derived') {
    throw 'Targeted export must preserve the selected type members.'
}

# A filter is also accepted as a plain substring so users do not have to type a
# full namespace or template spelling. Pin that behavior: 'GoldenAnon' must
# select GoldenAnonymous, and unrelated fixture records must be dropped.
$substringFilterJsonPath = Join-Path $exportRoot 'substring-filter.json'
if (Test-Path -LiteralPath $substringFilterJsonPath) {
    Remove-Item -LiteralPath $substringFilterJsonPath -Force
}
Invoke-PdbInsight @('-q', '--no-cache', '--type', 'GoldenAnon', '-e', 'json', '-o', $substringFilterJsonPath, $fixturePdb) | Out-Null
$substringDeadline = (Get-Date).AddSeconds(20)
$substringJson = $null
while ((Get-Date) -lt $substringDeadline) {
    try {
        $substringJson = Get-Content -LiteralPath $substringFilterJsonPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($substringJson.types.Count -gt 0) { break }
    } catch { }
    Start-Sleep -Milliseconds 150
}
if (-not $substringJson) { throw 'Substring --type filter produced no JSON.' }
$substringNames = @($substringJson.types | ForEach-Object { $_.name })
if ($substringNames -notcontains 'GoldenAnonymous') {
    throw "--type GoldenAnon must match GoldenAnonymous through the substring rule."
}
foreach ($unrelated in @('GoldenDerived', 'GoldenFlattenedUnionTail', 'GoldenLeadingThenFlattenedUnion', 'GoldenSharedTail', 'GoldenBitfield')) {
    if ($substringNames -contains $unrelated) {
        throw "--type GoldenAnon must not emit unrelated type $unrelated."
    }
}
Assert-Contains (Get-Content -LiteralPath $formatOutputs['json'] -Raw -Encoding UTF8) '"enums"' 'CLI json export must include enum entries'
Assert-Contains (Get-Content -LiteralPath $formatOutputs['enums'] -Raw -Encoding UTF8) 'enum GoldenEnum' 'CLI enums export must include explicit enum declarations'
$enumsFormatText = Get-Content -LiteralPath $formatOutputs['enums'] -Raw -Encoding UTF8
if ($enumsFormatText -notmatch 'Reconstruction grade:') {
    throw 'Combined enums export must keep per-type reconstruction banners.'
}
Assert-Contains (Get-Content -LiteralPath $formatOutputs['idl'] -Raw -Encoding UTF8) 'struct GoldenDerived' 'CLI idl export must include struct declarations'
Assert-Contains (Get-Content -LiteralPath $formatOutputs['rust'] -Raw -Encoding UTF8) '#[repr(C)]' 'CLI rust export must include repr(C) structs'
Assert-Contains (Get-Content -LiteralPath $formatOutputs['csharp'] -Raw -Encoding UTF8) '[StructLayout' 'CLI csharp export must include StructLayout attributes'
foreach ($localizedFormat in @('idl','rust','csharp')) {
    $localizedText = Get-Content -LiteralPath $formatOutputs[$localizedFormat] -Raw -Encoding UTF8
    if ($localizedText -notmatch 'Generated by PDB Insight|由 PDB Insight 生成') {
        throw "CLI $localizedFormat export header comment must be localized through the resource layer."
    }
    if ($localizedText -notmatch 'grade: |等级: ') {
        throw "CLI $localizedFormat export grade comment must be localized through the resource layer."
    }
}
foreach ($gradedFormat in @('idl','rust','csharp')) {
    $gradedText = Get-Content -LiteralPath $formatOutputs[$gradedFormat] -Raw -Encoding UTF8
    if ($gradedText -notmatch '// grade: (exact|partial|layout-only|unresolved)') {
        throw "CLI $gradedFormat export must carry a reconstruction grade comment."
    }
}
$schemaText = Get-Content -LiteralPath $formatOutputs['schema'] -Raw -Encoding UTF8
$schemaJson = $schemaText | ConvertFrom-Json
if ($schemaJson.'$id' -ne 'https://pdb-insight.local/schema/layout/4') {
    throw 'CLI schema export must publish the layout schema identity.'
}
if ($schemaJson.'$defs'.type.required -notcontains 'members' -or
    $schemaJson.'$defs'.type.required -notcontains 'nestedTypes' -or
    $schemaJson.'$defs'.type.required -notcontains 'compileability') {
    throw 'CLI schema export must require the canonical layout fields.'
}
if ($schemaJson.'$defs'.member.properties.memberKind.enum -notcontains 'union-group-member' -or
    $schemaJson.'$defs'.member.properties.memberKind.enum -notcontains 'anonymous-aggregate') {
    throw 'CLI schema export must enumerate every canonical member kind.'
}

# Object exports must preserve a padded multiple-inheritance layout, not just a
# sum of base sizes. GoldenPaddedDerived places its second base at offset 8 and
# its tail at 16; an exporter that ignores padding would emit 4 and 12.
$paddedExportDir = Join-Path $exportRoot 'padded-mi'
New-Item -ItemType Directory -Path $paddedExportDir -Force | Out-Null
foreach ($paddedFormat in @('idl','rust','csharp')) {
    $paddedPath = Join-Path $paddedExportDir "GoldenPaddedDerived.$paddedFormat"
    if (Test-Path -LiteralPath $paddedPath) { Remove-Item -LiteralPath $paddedPath -Force }
    Invoke-PdbInsight @('-q', '--no-cache', '--type', 'GoldenPaddedDerived',
        '-e', $paddedFormat, '-o', $paddedPath, $fixturePdb) | Out-Null
    $paddedDeadline = (Get-Date).AddSeconds(20)
    while ((Get-Date) -lt $paddedDeadline) {
        if (Test-Path -LiteralPath $paddedPath -PathType Leaf) { break }
        Start-Sleep -Milliseconds 100
    }
    if (-not (Test-Path -LiteralPath $paddedPath -PathType Leaf)) {
        throw "Padded MI export '$paddedFormat' produced no file."
    }
}
$paddedIdl = Get-Content -LiteralPath (Join-Path $paddedExportDir 'GoldenPaddedDerived.idl') -Raw -Encoding UTF8
if ($paddedIdl -notmatch 'double wide; // offset 8') {
    throw 'IDL export must place the padded second base member at offset 8.'
}
if ($paddedIdl -notmatch 'int tail; // offset 16') {
    throw 'IDL export must place the padded tail member at offset 16.'
}
$paddedCsharp = Get-Content -LiteralPath (Join-Path $paddedExportDir 'GoldenPaddedDerived.csharp') -Raw -Encoding UTF8
if ($paddedCsharp -notmatch '\[FieldOffset\(8\)\] public double wide;') {
    throw 'C# export must place the padded second base member at FieldOffset(8).'
}
if ($paddedCsharp -notmatch '\[FieldOffset\(16\)\] public int tail;') {
    throw 'C# export must place the padded tail member at FieldOffset(16).'
}

# Complex declarators must be rendered from TypeRef, not through a C++ text
# suffix mapper. Arrays are the first regression: `int values[4]` cannot become
# an invalid Rust/C# field type by string replacement.
Invoke-PdbInsight @('-q', '--no-cache', '--type', 'GoldenComplexDeclarations',
    '-e', 'rust', '-o', (Join-Path $paddedExportDir 'GoldenComplexDeclarations.rs'),
    $fixturePdb) | Out-Null
Invoke-PdbInsight @('-q', '--no-cache', '--type', 'GoldenComplexDeclarations',
    '-e', 'csharp', '-o', (Join-Path $paddedExportDir 'GoldenComplexDeclarations.cs'),
    $fixturePdb) | Out-Null
$complexRustDeadline = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt $complexRustDeadline) {
    if ((Test-Path -LiteralPath (Join-Path $paddedExportDir 'GoldenComplexDeclarations.rs') -PathType Leaf) -and
        (Test-Path -LiteralPath (Join-Path $paddedExportDir 'GoldenComplexDeclarations.cs') -PathType Leaf)) { break }
    Start-Sleep -Milliseconds 100
}
$complexRust = Get-Content -LiteralPath (Join-Path $paddedExportDir 'GoldenComplexDeclarations.rs') -Raw -Encoding UTF8
$complexCSharp = Get-Content -LiteralPath (Join-Path $paddedExportDir 'GoldenComplexDeclarations.cs') -Raw -Encoding UTF8
Assert-Contains $complexRust 'pub values: [i32; 4],' 'Rust export must map array members structurally.'
Assert-Contains $complexRust 'pub bytes: *const u8,' 'Rust export must map const pointer members structurally.'
Assert-Contains $complexRust 'pub callback: *mut Option<unsafe extern "C" fn(i32, *mut f32) -> ()>,' 'Rust export must map function pointer members structurally.'
Assert-Contains $complexCSharp '[FieldOffset(0)] public fixed byte values[16];' 'C# export must preserve the native array storage and offset structurally.'
Assert-Contains $complexCSharp '[FieldOffset(16)] public IntPtr bytes;' 'C# export must preserve const pointer members as ABI-safe addresses.'
Assert-Contains $complexCSharp '[FieldOffset(24)] public IntPtr callback;' 'C# export must map function pointer members to IntPtr at the native offset.'

# Object exports must preserve the flattened anonymous-union semantics rather
# than emitting overlapping members as if they were sequential fields.
$idlText = Get-Content -LiteralPath $formatOutputs['idl'] -Raw -Encoding UTF8
Assert-Contains $idlText 'float asFloat; // offset 0' 'IDL export must keep shared anonymous-union offsets'
Assert-Contains $idlText '// layout: size=12 members=4' 'IDL export must carry the shared layout model summary'
$rustText = Get-Content -LiteralPath $formatOutputs['rust'] -Raw -Encoding UTF8
Assert-Contains $rustText 'Flattened anonymous union' 'Rust export must flag overlapping anonymous-union fields'
Assert-Contains $rustText '// layout: size=12 members=4' 'Rust export must carry the shared layout model summary'
$csharpText = Get-Content -LiteralPath $formatOutputs['csharp'] -Raw -Encoding UTF8
Assert-Contains $csharpText '[FieldOffset(0)] public float asFloat;' 'C# export must preserve overlapping FieldOffset for the anonymous union'
Assert-Contains $csharpText '// layout: size=12 members=4' 'C# export must carry the shared layout model summary'

# All-headers export must keep instantiated templates readable inside the
# generated files. The on-disk file name is sanitized, but the declaration text
# must not regress to GoldenTemplate_int_.
$allHeadersRoot = Join-Path $exportRoot 'allheaders'
if (Test-Path -LiteralPath $allHeadersRoot) { Remove-Item -LiteralPath $allHeadersRoot -Recurse -Force }
Invoke-PdbInsight @('--no-cache', '-e', 'header', '-a', '-o', $allHeadersRoot, $fixturePdb) | Out-Null
$templateHeaders = @()
$allHeadersDeadline = (Get-Date).AddSeconds(30)
while ((Get-Date) -lt $allHeadersDeadline) {
    $templateHeaders = @(Get-ChildItem -LiteralPath $allHeadersRoot -Filter '*GoldenTemplate*' -ErrorAction SilentlyContinue)
    # The exporter writes through a sibling temp file and renames it into place,
    # so a scan can catch a *.tmp* file that disappears mid-read. Ignore those.
    $templateHeaders = @($templateHeaders | Where-Object { $_.Name -notlike '*.tmp*' })
    if ($templateHeaders.Count -ge 2) { break }
    Start-Sleep -Milliseconds 250
}
if ($templateHeaders.Count -eq 0) {
    throw 'All-headers export did not emit any template specialization headers.'
}
$templateDeclarations = ($templateHeaders | ForEach-Object { Get-Content -LiteralPath $_.FullName -Raw -Encoding UTF8 }) -join "`n"
Assert-Contains $templateDeclarations 'struct GoldenTemplate<int>' 'All-headers export must keep the readable template declaration'
if ($templateDeclarations -match 'struct GoldenTemplate_int_') {
    throw 'All-headers export must not flatten the template declaration name.'
}
# Unknown names are not a reconstruction invariant; CLI lookup behavior is
# covered elsewhere. Keep the golden set focused on layout contracts.

Write-Host 'Golden PDB reconstruction checks passed.'

# Optional large-PDB gate. Binary PDBs are not checked into the repository, so
# this only runs when the caller supplies a real file. It guards the contract
# that made large PDBs usable: a targeted --type export must finish quickly and
# must contain only records that match the filter (plus their retained bases).
if (-not [string]::IsNullOrWhiteSpace($LargePdbPath)) {
    $largePdb = [System.IO.Path]::GetFullPath($LargePdbPath)
    if (-not (Test-Path -LiteralPath $largePdb -PathType Leaf)) {
        throw "LargePdbPath does not exist: $largePdb"
    }
    $largePdbSize = (Get-Item -LiteralPath $largePdb).Length
    if ($largePdbSize -lt 20MB) {
        throw "LargePdbPath is only $([math]::Round($largePdbSize / 1MB, 1)) MB; the gate expects a real large PDB."
    }

    $largeExport = Join-Path $exportRoot 'large-type-filter.csv'
    if (Test-Path -LiteralPath $largeExport) { Remove-Item -LiteralPath $largeExport -Force }

    # Use an explicit filter supplied by the caller, defaulting to the
    # std:: namespace because it is present in essentially every C++ PDB.
    $largeFilter = if ([string]::IsNullOrWhiteSpace($LargeFilter)) {
        'std::'
    } else {
        $LargeFilter
    }
    if ($largeFilter -eq 'std::') {
        # A std:: query is broad; keep the timing bound proportional so the
        # gate still fails if filtering is skipped entirely (which would need
        # to materialize every layout in a multi-hundred-megabyte PDB).
        $largeTimeoutSeconds = 240
    } else {
        $largeTimeoutSeconds = 60
    }

    $largeStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    # Redirect stderr to null: this CLI reports progress on stderr, and merging
    # it into the success stream makes the native invocation's exit code and
    # captured output unreliable under PowerShell.
    & $ExePath '-q' '--no-cache' '--type' $largeFilter '-e' 'classes-csv' '-o' $largeExport $largePdb 2>$null | Out-Null
    $largeExit = $LASTEXITCODE
    $largeStopwatch.Stop()
    $largeSeconds = $largeStopwatch.Elapsed.TotalSeconds
    if ($largeExit -ne 0) {
        $largeOutput | ForEach-Object { Write-Host $_ }
        throw "Large-PDB --type '$largeFilter' failed with exit code $largeExit."
    }
    if (-not (Test-Path -LiteralPath $largeExport -PathType Leaf)) {
        throw "Large-PDB --type '$largeFilter' produced no file."
    }

    # The head of the CSV is the header row. The selected record must be
    # present, and the export must stay far smaller than the full inventory:
    # the point of --type is to avoid materializing every layout.
    $largeRows = @(Get-Content -LiteralPath $largeExport -Encoding UTF8 | Select-Object -Skip 1)
    if ($largeRows.Count -eq 0) {
        throw "Large-PDB --type '$largeFilter' produced only a header row."
    }
    $largeTypeNames = @($largeRows | ForEach-Object { ($_ -split ',')[0] } | Select-Object -Unique)
    $matchesFilter = @($largeTypeNames | Where-Object { $_ -like "*$largeFilter*" })
    if ($matchesFilter.Count -eq 0) {
        throw "Large-PDB --type '$largeFilter' emitted no record matching the filter."
    }

    # A full unfiltered inventory of this PDB is tens of thousands of records;
    # a targeted export that leaked everything would not stay small. Keep the
    # bound loose enough for broad filters while still catching a no-op filter.
    if ($largeFilter -ne 'std::') {
        $largeNameSet = New-Object System.Collections.Generic.HashSet[string]
        foreach ($n in $largeTypeNames) { [void]$largeNameSet.Add($n) }
        if ($largeNameSet.Count -gt 2000) {
            throw "Large-PDB --type '$largeFilter' emitted $($largeNameSet.Count) distinct types; filtering appears to have been skipped."
        }
    }

    # A handful of seconds is normal; a full inventory pass would be far
    # slower. Keep the bound generous so slow CI machines do not flake.
    if ($largeSeconds -gt $largeTimeoutSeconds) {
        throw "Large-PDB --type '$largeFilter' took $([math]::Round($largeSeconds, 1))s, which suggests filtering was not applied before layout generation."
    }

    Write-Host ("Large PDB filter gate passed ({0}, filter '{1}', {2} rows, {3:N1}s)." -f `
        (Split-Path -Leaf $largePdb), $largeFilter, $largeRows.Count, $largeSeconds)

    # A warm parse cache must not accidentally force the targeted export back
    # through the full-module path. Re-run the same query with the cache enabled
    # and require it to stay in the same performance class.
    $largeWarmExport = Join-Path $exportRoot 'large-type-filter-warm.csv'
    if (Test-Path -LiteralPath $largeWarmExport) { Remove-Item -LiteralPath $largeWarmExport -Force }
    $largeWarmStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    & $ExePath '-q' '--type' $largeFilter '-e' 'classes-csv' '-o' $largeWarmExport $largePdb 2>$null | Out-Null
    $largeWarmExit = $LASTEXITCODE
    $largeWarmStopwatch.Stop()
    $largeWarmSeconds = $largeWarmStopwatch.Elapsed.TotalSeconds
    if ($largeWarmExit -ne 0) {
        throw "Warm-cache --type '$largeFilter' failed with exit code $largeWarmExit."
    }
    if (-not (Test-Path -LiteralPath $largeWarmExport -PathType Leaf)) {
        throw "Warm-cache --type '$largeFilter' produced no file."
    }
    if ($largeWarmSeconds -gt $largeTimeoutSeconds) {
        throw "Warm-cache --type '$largeFilter' took $([math]::Round($largeWarmSeconds, 1))s, which suggests the cache path still materializes the full module."
    }

    Write-Host ("Large PDB warm-cache filter gate passed ({0:N1}s)." -f $largeWarmSeconds)

    # The lazy inventory path exists to get names into the UI before full
    # layout reconstruction finishes. Pin that it is a real path and that its
    # output inventory is non-empty.
    $lazyInventoryLog = Join-Path $exportRoot 'large-lazy-inventory.log'
    if (Test-Path -LiteralPath $lazyInventoryLog) { Remove-Item -LiteralPath $lazyInventoryLog -Force }
    $lazyInventoryStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    $lazyInventoryProcess = Start-Process -FilePath $ExePath -ArgumentList @(
        '-q', '--no-cache', '--lazy-types', '-l', $largePdb
    ) -NoNewWindow -Wait -PassThru -RedirectStandardOutput $lazyInventoryLog
    $lazyInventoryStopwatch.Stop()
    if ($lazyInventoryProcess.ExitCode -ne 0) {
        throw "Large-PDB --lazy-types inventory failed with exit code $($lazyInventoryProcess.ExitCode)."
    }
    $lazyInventoryText = Get-Content -LiteralPath $lazyInventoryLog -Raw -Encoding UTF8 -ErrorAction SilentlyContinue
    if ([string]::IsNullOrWhiteSpace($lazyInventoryText) -or
        $lazyInventoryText -notmatch '(?m)^Classes:' -or
        $lazyInventoryText -notmatch '(?m)^Structs:' -or
        $lazyInventoryText -notmatch '(?m)^Unions:') {
        throw 'Large-PDB --lazy-types inventory produced no type list.'
    }

    Write-Host ("Large PDB lazy inventory gate passed ({0:N1}s)." -f $lazyInventoryStopwatch.Elapsed.TotalSeconds)
}
