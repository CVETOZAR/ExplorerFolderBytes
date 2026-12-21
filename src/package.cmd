@echo off
setlocal
cd /d "%~dp0"
set "VS=%VS_INSTALL_DIR%"
if not defined VS for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.Component.MSBuild -property installationPath`) do set "VS=%%i"
if not defined VS (
    echo Visual Studio with C++ x64 and Roslyn is required. 1>&2
    exit /b 1
)
set "compiler=%VS%\MSBuild\Current\Bin\Roslyn\csc.exe"
if not exist "%compiler%" exit /b 1
call build.cmd || exit /b 1
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; function Digest($path) { $sha=[Security.Cryptography.SHA256]::Create(); try { [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $path).Path))).Replace('-','') } finally { $sha.Dispose() } }; $hash=(Digest ExplorerFolderBytes.exe); ('internal static class BuildInfo { internal const string Sha256 = '+[char]34+$hash+[char]34+'; }') | Set-Content -Encoding ASCII BuildInfo.cs" || exit /b 1
set "flags=/nologo /warnaserror+ /deterministic /optimize+ /codepage:65001 /target:winexe /platform:x64 /win32manifest:asInvoker.manifest"
"%compiler%" %flags% /out:..\Install.exe Setup.cs Modes.cs BuildInfo.cs || exit /b 1
"%compiler%" %flags% /define:REMOVE /out:..\Uninstall.exe Setup.cs Modes.cs BuildInfo.cs || exit /b 1
