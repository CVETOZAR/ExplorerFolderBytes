@echo off
setlocal
cd /d "%~dp0"
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; function Digest($path) { $sha=[Security.Cryptography.SHA256]::Create(); try { [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $path).Path))).Replace('-','') } finally { $sha.Dispose() } }; $hash=(Digest ExplorerFolderBytes.exe); ('internal static class BuildInfo { internal const string Sha256 = '+[char]34+$hash+[char]34+'; }') | Set-Content -Encoding ASCII BuildInfo.cs" || exit /b 1
set "flags=/nologo /deterministic /optimize+ /codepage:65001 /target:winexe /platform:x64 /win32manifest:admin.manifest"
"%compiler%" %flags% /out:..\Install.exe Setup.cs Modes.cs BuildInfo.cs || exit /b 1
"%compiler%" %flags% /define:REMOVE /out:..\Uninstall.exe Setup.cs Modes.cs BuildInfo.cs || exit /b 1
