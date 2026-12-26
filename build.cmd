@echo off
setlocal EnableExtensions
cd /d "%~dp0"

set "MODE=%~1"
if "%MODE%"=="" set "MODE=all"

if /i "%MODE%"=="clean" (
    if exist build rmdir /s /q build
    echo Cleaned build\
    exit /b 0
)

set "VCVARS=%VCVARS64%"
if not defined VCVARS call :find_vcvars
if not defined VCVARS (
    echo error: Visual Studio C++ build tools not found. Set VCVARS64 to the full path of vcvars64.bat.
    exit /b 1
)
if not exist "%VCVARS%" (
    echo error: vcvars64.bat not found at "%VCVARS%".
    exit /b 1
)
call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

if /i "%MODE%"=="test" goto :run_tests
if /i "%MODE%"=="run" goto :run_app
if /i "%MODE%"=="all" goto :all
if /i "%MODE%"=="build" goto :build_app
echo usage: build.cmd [all ^| build ^| test ^| run ^| clean]
exit /b 2

:all
call :build_app
if errorlevel 1 exit /b 1
call :run_tests
exit /b %errorlevel%

:run_app
call :build_app
if errorlevel 1 exit /b 1
start "" "build\pedalgato.exe"
echo Started build\pedalgato.exe
exit /b 0

:build_app
if not exist build\obj mkdir build\obj
fc /b config.example.ini src\default_config.ini >nul 2>&1
if errorlevel 1 (
    echo error: src\default_config.ini is out of sync with config.example.ini
    echo        Keep the two files identical; the starter config is embedded from src\default_config.ini.
    exit /b 1
)
echo Building build\pedalgato.exe ...
cl /nologo /c /std:c17 /O2 /GL /MT /W4 /WX /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 ^
    /D_CRT_SECURE_NO_WARNINGS /Fo:build\obj\ /Fd:build\obj\pedalgato.pdb ^
    src\main.c src\util.c src\keys.c src\config.c src\engine.c src\report.c ^
    src\inject.c src\frontmost.c src\hid.c src\watch.c src\toast.c
if errorlevel 1 exit /b 1
pushd src
rc /nologo /fo ..\build\pedalgato.res pedalgato.rc
set "RCERR=%errorlevel%"
popd
if not "%RCERR%"=="0" exit /b 1
link /nologo /OUT:build\pedalgato.exe /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF ^
    /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA /MANIFEST:NO ^
    build\obj\*.obj build\pedalgato.res user32.lib gdi32.lib advapi32.lib shell32.lib hid.lib setupapi.lib
if errorlevel 1 exit /b 1
echo Built build\pedalgato.exe
exit /b 0

:find_vcvars
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :eof
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath 2^>nul`) do (
    if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
)
goto :eof

:run_tests
if not exist build\obj\test mkdir build\obj\test
echo Building and running core tests ...
cl /nologo /std:c17 /O2 /MT /W4 /WX /D_CRT_SECURE_NO_WARNINGS /DKEYS_TEST /DCONFIG_TEST ^
    /Fe:build\test_core.exe /Fo:build\obj\test\ ^
    tests\test_main.c src\keys.c src\config.c src\engine.c src\report.c
if errorlevel 1 exit /b 1
build\test_core.exe
exit /b %errorlevel%
