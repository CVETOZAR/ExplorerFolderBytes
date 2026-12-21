@echo off
setlocal
cd /d "%~dp0.."
set "VS=%VS_INSTALL_DIR%"
if not defined VS for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist artifacts mkdir artifacts || exit /b 1
cl /nologo /W4 /WX /utf-8 /EHsc /std:c++17 /DUNICODE /D_UNICODE /Foartifacts\audit-test.obj /Feartifacts\audit-test.exe tests\native.cpp ole32.lib oleaut32.lib shell32.lib user32.lib uuid.lib propsys.lib /link /SUBSYSTEM:CONSOLE || exit /b 1
artifacts\audit-test.exe || exit /b 1
powershell.exe -NoProfile -File tests\verify-package.ps1 || exit /b 1
python tests\rollback.py || exit /b 1
