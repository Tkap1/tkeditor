@echo off
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER (
	for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not exist build mkdir build
for %%s in (vs ps) do (
	fxc /nologo /T %%s_5_0 /E %%s /Vn %%s_code /Fh build\%%s.h src\text.hlsl || exit /b 1
)
rc /nologo /I src /fo build\tkeditor.res src\tkeditor.rc || exit /b 1
cl /nologo /std:c17 /utf-8 /O2 /W4 /DUNICODE /D_UNICODE /Fo:build\tkeditor.obj /Fe:build\tkeditor.exe src\tkeditor.c build\tkeditor.res user32.lib gdi32.lib comdlg32.lib d3d11.lib dxguid.lib /link /SUBSYSTEM:WINDOWS || exit /b 1
if /i "%1"=="test" (
	cl /nologo /std:c17 /utf-8 /O2 /W4 /DUNICODE /D_UNICODE /Fo:build\tests.obj /Fe:build\tests.exe src\tests.c build\tkeditor.res user32.lib gdi32.lib comdlg32.lib d3d11.lib dxguid.lib /link /SUBSYSTEM:CONSOLE || exit /b 1
	build\tests.exe || exit /b 1
)
rem A running editor can be renamed while Windows blocks overwriting it.
set "previous=build\tkeditor-old-%RANDOM%-%RANDOM%.exe"
copy /y build\tkeditor.exe tkeditor.exe >nul 2>nul || (
	if exist "%previous%" exit /b 1
	copy /y build\tkeditor.exe build\tkeditor-new.exe >nul || exit /b 1
	move tkeditor.exe "%previous%" >nul || exit /b 1
	move build\tkeditor-new.exe tkeditor.exe >nul || (
		move "%previous%" tkeditor.exe
		exit /b 1
	)
)
if not exist .tkeditor (
	copy .tkeditor.example .tkeditor >nul || exit /b 1
)
