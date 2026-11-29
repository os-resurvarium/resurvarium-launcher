@echo off
rem   build.bat [--no-tests]      build into build\, then the tests
rem   build.bat --analyze         MSVC's static analysis, into build-analyze\
rem   build.bat --fuzz [seconds]  the parsers' fuzz targets into build-fuzz\, each run for 60 s (or seconds)
rem   build.bat --replica GAME    the replica test (tests\replica\replica.py): launchers 1.2.1 and this tree over a
rem                               player's folder rebuilt on its drive from the Survarium folder GAME (only read)
setlocal
set HERE=%~dp0
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VS=%%i
if not defined VS ( echo no Visual Studio C++ tools found & exit /b 1 )
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
where cmake >nul 2>&1 || set "PATH=%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
if /i "%~1"=="--fuzz" goto fuzz
if /i "%~1"=="--analyze" goto analyze
if /i "%~1"=="--replica" goto replica
cmake -G Ninja -S "%HERE%." -B "%HERE%build" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build "%HERE%build" || exit /b 1
if /i "%~1"=="--no-tests" exit /b 0
ctest --test-dir "%HERE%build" --output-on-failure || exit /b 1
exit /b 0

:analyze
cmake -G Ninja -S "%HERE%." -B "%HERE%build-analyze" -DCMAKE_BUILD_TYPE=Release -DRESURVARIUM_ANALYZE=ON || exit /b 1
cmake --build "%HERE%build-analyze" || exit /b 1
exit /b 0

:replica
if "%~2"=="" ( echo build.bat --replica GAME: GAME is the Survarium folder & exit /b 1 )
cmake -G Ninja -S "%HERE%." -B "%HERE%build" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build "%HERE%build" --target replica_driver vostok_scaleform || exit /b 1
python "%HERE%tests\replica\replica.py" --game "%~2" --build "%HERE%build" || exit /b 1
exit /b 0

:fuzz
set SECONDS=%~2
if "%SECONDS%"=="" set SECONDS=60
cmake -G Ninja -S "%HERE%." -B "%HERE%build-fuzz" -DCMAKE_BUILD_TYPE=Release -DRESURVARIUM_FUZZ=ON || exit /b 1
cmake --build "%HERE%build-fuzz" || exit /b 1
for %%t in (file_list runtime_settings release sections) do (
    if not exist "%HERE%build-fuzz\corpus_%%t" mkdir "%HERE%build-fuzz\corpus_%%t"
    "%HERE%build-fuzz\%%t_fuzz.exe" -max_total_time=%SECONDS% -max_len=8192 "%HERE%build-fuzz\corpus_%%t" "%HERE%tests\fuzz\seeds\%%t" || exit /b 1
)
exit /b 0
