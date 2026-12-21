$ErrorActionPreference = 'Stop'
$zip = Get-Item -LiteralPath 'ExplorerFolderBytes-1.2-Win11-x64.zip'
$work = Join-Path ([IO.Path]::GetTempPath()) ([Guid]::NewGuid().ToString('N'))
try {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($zip.FullName, $work)
    $expected = 'ExplorerFolderBytes.exe', 'Install.exe', 'Uninstall.exe', 'README.txt'
    if (Compare-Object ($expected + 'SHA256SUMS.txt') @(Get-ChildItem -LiteralPath $work -Name)) {
        throw 'Unexpected ZIP contents'
    }
    $lines = @(Get-Content -LiteralPath (Join-Path $work SHA256SUMS.txt))
    if ($lines.Count -ne $expected.Count) { throw 'Incorrect checksum count' }
    foreach ($name in $expected) {
        $path = Join-Path $work $name
        $sha = [Security.Cryptography.SHA256]::Create()
        try {
            $digest = [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($path))).Replace('-', '')
        }
        finally { $sha.Dispose() }
        if ($lines -cnotcontains "$digest  $name") { throw "Checksum mismatch in $name" }
        if ($name.EndsWith('.exe')) {
            $manifestPath = Join-Path $work "$name.manifest"
            & mt.exe -nologo "-inputresource:$path;#1" "-out:$manifestPath"
            if ($LASTEXITCODE) { throw "Cannot extract manifest from $name" }
            [xml]$manifest = Get-Content -LiteralPath $manifestPath
            $level = $manifest.SelectSingleNode("//*[local-name()='requestedExecutionLevel']")
            $dpi = $manifest.SelectSingleNode("//*[local-name()='dpiAwareness']")
            if ($level.level -ne 'asInvoker' -or $level.uiAccess -ne 'false' -or
                ($dpi.InnerText -split ',\s*')[0] -ne 'PerMonitorV2') {
                throw "Unexpected manifest settings in $name"
            }
        }
    }
    Write-Output 'ZIP contents, checksums and all three manifests verified'
}
finally {
    if (Test-Path -LiteralPath $work) {
        $resolved = (Resolve-Path -LiteralPath $work).Path
        if ($resolved -eq $work -and [IO.Path]::GetDirectoryName($resolved) -eq [IO.Path]::GetTempPath().TrimEnd('\')) {
            Remove-Item -LiteralPath $resolved -Recurse -Force
        }
    }
}
