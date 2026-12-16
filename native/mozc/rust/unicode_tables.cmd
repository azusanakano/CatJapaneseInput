@echo off
setlocal
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto compile
for /f "tokens=*" %%i in ('"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath') do set "VSROOT=%%i"
if not defined VSROOT goto compile
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
:compile
cl.exe /nologo /std:c11 /utf-8 /O2 /MD /c unicode_tables.c /Fo"%OUT_DIR%\unicode_tables.obj"
if errorlevel 1 exit /b 1
lib.exe /nologo /out:"%OUT_DIR%\catj_unicode.lib" "%OUT_DIR%\unicode_tables.obj"
exit /b %errorlevel%
