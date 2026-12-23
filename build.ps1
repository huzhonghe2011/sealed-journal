[CmdletBinding()]
param(
    [Parameter(Position=0)]
    [ValidateSet('arm64','x64','all','clean')]
    [string]$Target = 'arm64',
    [string]$Toolchain = $env:LLVM_MINGW_ROOT,
    [string]$SodiumRoot = $env:JOURNAL_SODIUM_ROOT,
    [string]$Compiler = $env:JOURNAL_CXX,
    [string]$Windres = $env:JOURNAL_WINDRES,
    [switch]$Test,
    [switch]$CompileTests
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$buildRoot = Join-Path $root 'build'
$distRoot = Join-Path $root 'dist'
if ($Target -eq 'clean') {
    foreach ($dir in @($buildRoot, $distRoot)) {
        if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
    }
    return
}
if (-not $SodiumRoot) { $SodiumRoot = Join-Path $root 'third_party/sodium' }
$SodiumRoot = [IO.Path]::GetFullPath($SodiumRoot)

function Find-Tool([string]$Override, [string]$Default, [string]$Triple) {
    $name = $Default
    if ($Override) { $name = $Override.Replace('{triple}', $Triple) }
    if ([IO.Path]::IsPathRooted($name) -or $name.Contains('\') -or $name.Contains('/')) {
        return (Get-Item -LiteralPath $name).FullName
    }
    if ($Toolchain) {
        $bin = Join-Path $Toolchain 'bin'
        foreach ($candidate in @($name, ($name + '.exe'))) {
            $path = Join-Path $bin $candidate
            if (Test-Path -LiteralPath $path -PathType Leaf) { return (Get-Item -LiteralPath $path).FullName }
        }
        throw "Missing tool $name in $bin"
    }
    return (Get-Command $name -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
}
function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE." }
}
function Compile-Units([string[]]$Names, [string]$OutDir, [string]$Cxx, [string[]]$Flags) {
    foreach ($unit in $Names) {
        $obj = Join-Path $OutDir ($unit.Replace('/','_').Replace('.cpp','.o'))
        Invoke-Checked $Cxx ($Flags + @('-c', (Join-Path $root $unit), '-o', $obj)) | Out-Host
        $obj
    }
}
$core = @('src/util/file.cpp', 'src/util/utf.cpp', 'src/util/config.cpp', 'src/crypto/crypto.cpp', 'src/crypto/key_store.cpp',
          'src/journal/block.cpp', 'src/journal/journal.cpp', 'src/journal/checkpoint.cpp', 'src/journal/v2.cpp',
          'src/journal/locations.cpp', 'src/journal/recycle.cpp', 'src/journal/staging.cpp', 'src/journal/migration.cpp')
$uiSupport = @('src/gui/strings.cpp', 'src/gui/dialogs.cpp', 'src/gui/tools.cpp', 'src/gui/reading.cpp')
$gui = @('src/main.cpp', 'src/gui/main_window.cpp')
$tests = @('tests/main.cpp', 'tests/crypto_tests.cpp', 'tests/serialization_tests.cpp', 'tests/journal_tests.cpp', 'tests/v11_tests.cpp',
           'tests/v2_codec_tests.cpp', 'tests/v2_tests.cpp', 'tests/v21_tests.cpp')
$architectures = if ($Target -eq 'all') { @('arm64','x64') } else { @($Target) }
foreach ($arch in $architectures) {
    $cpu = if ($arch -eq 'arm64') { 'aarch64' } else { 'x86_64' }
    $triple = "$cpu-w64-mingw32"
    $cxx = Find-Tool $Compiler "$triple-clang++" $triple
    $rc = Find-Tool $Windres "$triple-windres" $triple
    $version = (& $cxx --version | Out-String)
    if ($LASTEXITCODE -ne 0 -or $version -notmatch 'clang version') { throw 'Expected llvm-mingw clang++.' }
    $machine = (& $cxx -dumpmachine | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $machine -notmatch "^$cpu-.*(mingw32|windows-gnu)") {
        throw "Compiler target '$machine' does not match $triple."
    }
    $prefix = Join-Path $SodiumRoot $arch
    $include = Join-Path $prefix 'include'
    $lib = Join-Path $prefix 'lib/libsodium.a'
    foreach ($item in @((Join-Path $include 'sodium.h'), $lib)) {
        if (-not (Test-Path -LiteralPath $item -PathType Leaf)) { throw "Missing $item. See docs/BUILD.md." }
    }
    $build = Join-Path $buildRoot $arch
    $dist = Join-Path $distRoot $arch
    New-Item -ItemType Directory -Force -Path $build,$dist | Out-Null
    $flags = @('-std=c++20','-O2','-Wall','-Wextra','-Wpedantic','-DUNICODE','-D_UNICODE',
               '-DWIN32_LEAN_AND_MEAN','-DNOMINMAX','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00',
               '-DSODIUM_STATIC','-I', $include)
    $resource = Join-Path $build 'app-resource.o'
    Push-Location (Join-Path $root 'resources')
    try { Invoke-Checked $rc @('-I','.','-i','app.rc','-O','coff','-o',$resource) }
    finally { Pop-Location }
    $commonObjects = @(Compile-Units $core $build $cxx $flags)
    $uiObjects = @(Compile-Units $uiSupport $build $cxx $flags)
    $guiObjects = @(Compile-Units $gui $build $cxx $flags)
    $link = @('-fuse-ld=lld','-static','-Wl,--dynamicbase','-Wl,--nxcompat','-Wl,--high-entropy-va')
    $libs = @($lib,'-lbcrypt','-ladvapi32','-lcrypt32','-lole32','-lshell32','-luuid')
    $uiLibs = @('-lcomctl32','-lgdi32','-luser32')
    $exe = Join-Path $build 'Journal.exe'
    Invoke-Checked $cxx ($link + @('-municode','-mwindows') + $commonObjects + $guiObjects + $uiObjects +
        @($resource) + $libs + $uiLibs + @('-lwtsapi32','-o',$exe))
    Copy-Item -LiteralPath $exe -Destination (Join-Path $dist 'Journal.exe') -Force
    Write-Host "Built $dist\Journal.exe"
    if ($Test -or $CompileTests) {
        $testObjects = @(Compile-Units $tests $build $cxx $flags)
        $testExe = Join-Path $build 'JournalTests.exe'
        Invoke-Checked $cxx ($link + @('-municode','-mconsole') + $commonObjects + $testObjects + $uiObjects +
            @($resource) + $libs + $uiLibs + @('-o',$testExe))
        if ($Test) {
            Push-Location $build
            try { Invoke-Checked $testExe @() } finally { Pop-Location }
        }
    }
}

if ($Target -eq 'all' -and $Test) {
    $armTest = Join-Path $buildRoot 'arm64/JournalTests.exe'
    $x64Test = Join-Path $buildRoot 'x64/JournalTests.exe'
    $fixtures = Join-Path $buildRoot ('interop-' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $fixtures | Out-Null
    try {
        $fromArm = Join-Path $fixtures 'from-arm64'
        $fromX64 = Join-Path $fixtures 'from-x64'
        Invoke-Checked $armTest @('produce', $fromArm)
        Invoke-Checked $x64Test @('consume', $fromArm)
        Invoke-Checked $x64Test @('produce', $fromX64)
        Invoke-Checked $armTest @('consume', $fromX64)
        Invoke-Checked $armTest @('produce-v2', (Join-Path $fixtures 'v2-from-arm64'))
        Invoke-Checked $x64Test @('consume-v2', (Join-Path $fixtures 'v2-from-arm64'))
        Invoke-Checked $x64Test @('produce-v2', (Join-Path $fixtures 'v2-from-x64'))
        Invoke-Checked $armTest @('consume-v2', (Join-Path $fixtures 'v2-from-x64'))
        Write-Host '[pass] ARM64 and x64 exchanged v1 and v2 encrypted archives in both directions.'
    } finally {
        Remove-Item -LiteralPath $fixtures -Recurse -Force
    }
}
