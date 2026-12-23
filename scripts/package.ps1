[CmdletBinding()]
param()
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $outputDir = Join-Path (Get-Location).Path 'release'
    $version = (Get-Item -LiteralPath 'dist/x64/Journal.exe').VersionInfo.ProductVersion
    if ($version -cne '2.1.0') { throw "Unexpected application version: $version" }
    if ($env:GITHUB_REF_TYPE -eq 'tag' -and $env:GITHUB_REF_NAME -cne "v$version") {
        throw "Tag $env:GITHUB_REF_NAME does not match the executable version v$version."
    }
    $license = (Get-Item -LiteralPath 'third_party/sodium/libsodium-LICENSE.txt').FullName
    $project = (Get-Item -LiteralPath 'LICENSE').FullName
    $machines = @{ x64 = 0x8664; arm64 = 0xaa64 }
    $inputs = foreach ($arch in @('x64', 'arm64')) {
        $exe = Get-Item -LiteralPath "dist/$arch/Journal.exe"
        $reader = [IO.BinaryReader]::new($exe.OpenRead())
        try {
            $reader.BaseStream.Position = 0x3c
            $reader.BaseStream.Position = $reader.ReadUInt32()
            if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne $machines[$arch]) {
                throw "Incorrect executable architecture: $arch"
            }
        } finally { $reader.Dispose() }
        $info = $exe.VersionInfo
        $fixedFile = "$($info.FileMajorPart).$($info.FileMinorPart).$($info.FileBuildPart).$($info.FilePrivatePart)"
        $fixedProduct = "$($info.ProductMajorPart).$($info.ProductMinorPart).$($info.ProductBuildPart).$($info.ProductPrivatePart)"
        if ($info.ProductVersion -cne $version -or $info.FileVersion -cne $version -or
            $fixedFile -ne "$version.0" -or $fixedProduct -ne "$version.0") {
            throw "Inconsistent PE versions in $($exe.FullName)."
        }
        [pscustomobject]@{ Exe = $exe.FullName; Name = "Journal-v$version-windows-$arch.zip" }
    }
    New-Item -ItemType Directory -Force -Path $outputDir | Out-Null
    $checksums = foreach ($item in $inputs) {
        $zip = Join-Path $outputDir $item.Name
        Compress-Archive -LiteralPath @($item.Exe, $license, $project) -DestinationPath $zip -Force
        $digest = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
        "$digest  $($item.Name)"
    }
    $sums = Join-Path $outputDir 'SHA256SUMS.txt'
    [IO.File]::WriteAllLines($sums, [string[]]($checksums | Sort-Object))
} finally { Pop-Location }
