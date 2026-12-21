@echo off
setlocal
cd /d "%~dp0"
set "VS=%VS_INSTALL_DIR%"
if not defined VS for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (
    echo Visual Studio with C++ x64 and Roslyn is required. 1>&2
    exit /b 1
)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
rc /nologo version.rc || exit /b 1
cl /nologo /W4 /WX /utf-8 /EHsc /std:c++17 /O2 /MT /DUNICODE /D_UNICODE ExplorerFolderBytes.cpp version.res ole32.lib oleaut32.lib shell32.lib user32.lib uuid.lib propsys.lib /link /Brepro /PDBALTPATH:%%_PDB%% /MANIFEST:EMBED /MANIFESTUAC:NO /MANIFESTINPUT:asInvoker.manifest || exit /b 1
