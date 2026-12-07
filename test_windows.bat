@echo off
REM ============================================================================
REM wsnOS Windows automated test harness
REM
REM Runs each demo for a fixed duration, captures stdout/stderr to test_logs\,
REM then summarizes which demos produced output. Send the test_logs\ folder
REM back for verification.
REM
REM Usage:
REM   test_windows.bat                  : run all demos, 6s each
REM   test_windows.bat <seconds>        : run all demos, N seconds each
REM   test_windows.bat <seconds> <demo> : run a single demo only
REM
REM Requirements:
REM   - output\wsnOS.exe must exist (run `make -f Makefile.mingw` on Linux,
REM     or `mingw32-make -f Makefile.mingw` on MSYS2 then copy here)
REM   - Windows 7 / 8 / 10 / 11, 64-bit
REM   - No admin rights needed
REM ============================================================================

setlocal enabledelayedexpansion

REM Anchor to the script's own folder so it works no matter what the
REM current directory is when invoked (including double-click from Explorer).
cd /d "%~dp0"

REM Find wsnOS.exe relative to the script. Supports two layouts:
REM   1) zip-flat: wsnOS.exe sits next to test_windows.bat
REM   2) repo:     wsnOS.exe is at output\wsnOS.exe
set EXE=
if exist "wsnOS.exe"        set EXE=wsnOS.exe
if "%EXE%"=="" if exist "output\wsnOS.exe" set EXE=output\wsnOS.exe

set LOG_DIR=test_logs
set DURATION=%1
set SINGLE=%2

if "%DURATION%"=="" set DURATION=6

if "%EXE%"=="" (
    echo [ERROR] wsnOS.exe not found.
    echo Searched in %CD%:
    echo   .\wsnOS.exe
    echo   .\output\wsnOS.exe
    echo Place wsnOS.exe next to this .bat, then re-run.
    pause
    exit /b 1
)
echo Using EXE: %CD%\%EXE%

if not exist "%LOG_DIR%" mkdir "%LOG_DIR%"

REM Wipe previous logs so user always sends a fresh set
del /q "%LOG_DIR%\*.log" 2>nul
del /q "%LOG_DIR%\*.err" 2>nul

REM Capture environment info so we can correlate results with OS version
set ENV_LOG=%LOG_DIR%\_env.txt
echo === wsnOS Windows test run === > "%ENV_LOG%"
echo Date: %DATE% %TIME% >> "%ENV_LOG%"
echo CWD : %CD% >> "%ENV_LOG%"
echo Duration per demo: %DURATION% sec >> "%ENV_LOG%"
echo. >> "%ENV_LOG%"
echo --- ver --- >> "%ENV_LOG%"
ver >> "%ENV_LOG%" 2>&1
echo. >> "%ENV_LOG%"
echo --- systeminfo (truncated) --- >> "%ENV_LOG%"
systeminfo | findstr /B /C:"OS Name" /C:"OS Version" /C:"System Type" /C:"Total Physical Memory" >> "%ENV_LOG%" 2>&1
echo. >> "%ENV_LOG%"
echo --- file %EXE% --- >> "%ENV_LOG%"
dir "%EXE%" | findstr wsnOS >> "%ENV_LOG%" 2>&1
echo. >> "%ENV_LOG%"
echo --- system baseline (before tests) --- >> "%ENV_LOG%"
where powershell >nul 2>&1
if not errorlevel 1 (
    powershell -nologo -noprofile -command "$os=Get-CimInstance Win32_OperatingSystem; $cs=Get-CimInstance Win32_ComputerSystem; 'CPU_cores={0}' -f [Environment]::ProcessorCount; 'OS_Caption={0}' -f $os.Caption; 'OS_Version={0}' -f $os.Version; 'OS_Architecture={0}' -f $os.OSArchitecture; 'TotalRAM_MB={0:N0}' -f ($cs.TotalPhysicalMemory/1MB); 'FreeRAM_MB={0:N0}' -f ($os.FreePhysicalMemory/1024)" >> "%ENV_LOG%" 2>&1
)

REM Demo list. Names must match those in app/main.c `demos[]` table.
set DEMO_LIST=sleep slice sem eflags signal mqueue mutex timer cqueue mem fs

if not "%SINGLE%"=="" set DEMO_LIST=%SINGLE%

echo.
echo ============================================================
echo  Running wsnOS demos (%DURATION% sec each)
echo ============================================================
echo.

REM Check whether PowerShell is available - used for CPU% sampling. Falls
REM back to "N/A" if PowerShell is blocked / missing (rare on Win 7+).
where powershell >nul 2>&1
if errorlevel 1 (
    set HAS_PWSH=0
    echo Note: powershell not found, CPU%% sampling will be skipped.
) else (
    set HAS_PWSH=1
)

set PASS_COUNT=0
set FAIL_COUNT=0
set DEMO_RESULTS=
set DEMO_CPUS=

REM Sample window in the middle of the run. Need DURATION >= 4 to leave room
REM for 2s warm-up + 1s sample + 1s cooldown. Smaller durations skip CPU%.
set /a SAMPLE_AT=%DURATION% / 2
if %SAMPLE_AT% LSS 2 set SAMPLE_AT=0

for %%D in (%DEMO_LIST%) do (
    echo === [ %%D ] ===
    set LOG=%LOG_DIR%\%%D.log
    set METRICS=%LOG_DIR%\%%D.metrics.txt
    set CPU_VAL=N/A
    set WS_VAL=N/A
    set TH_VAL=N/A
    set HD_VAL=N/A

    REM Start the demo in the background and capture stdout+stderr to log
    start /b "" cmd /c "%EXE% %%D > !LOG! 2>&1"

    if %SAMPLE_AT% GTR 0 if !HAS_PWSH!==1 (
        REM Wait until the demo is well into its run, then sample metrics.
        timeout /t %SAMPLE_AT% /nobreak > nul

        REM One PowerShell call samples all metrics at once:
        REM   - CPU%% normalized (100 == 1 core saturated)
        REM   - Working Set / Private / Virtual memory (MB)
        REM   - Peak Working Set
        REM   - Thread / Handle count
        REM Output is written to a per-demo metrics.txt so summary.txt and
        REM later analysis can pick up any field without re-parsing.
        REM Localized counter paths are NOT used here - Get-Process works
        REM the same way on any Windows locale.
        powershell -nologo -noprofile -command "$p=Get-Process wsnOS -ErrorAction SilentlyContinue; if($p){ $t1=$p.TotalProcessorTime.TotalSeconds; Start-Sleep -Milliseconds 1000; $p.Refresh(); $t2=$p.TotalProcessorTime.TotalSeconds; $cpu=($t2-$t1)*100/[Environment]::ProcessorCount; $lines = @(('CPU_pct={0:N1}' -f $cpu), ('WorkingSet_MB={0:N2}' -f ($p.WorkingSet64/1MB)), ('PrivateMem_MB={0:N2}' -f ($p.PrivateMemorySize64/1MB)), ('VirtualMem_MB={0:N2}' -f ($p.VirtualMemorySize64/1MB)), ('PeakWS_MB={0:N2}' -f ($p.PeakWorkingSet64/1MB)), ('Threads={0}' -f $p.Threads.Count), ('Handles={0}' -f $p.HandleCount), ('Cores={0}' -f [Environment]::ProcessorCount)); $lines | Out-File -FilePath '!METRICS!' -Encoding ASCII } else { 'N/A - process not running at sample time' | Out-File -FilePath '!METRICS!' -Encoding ASCII }"

        REM Extract the four key fields into bat vars for the on-screen summary.
        if exist "!METRICS!" (
            for /f "usebackq tokens=1,2 delims==" %%K in ("!METRICS!") do (
                if "%%K"=="CPU_pct"        set CPU_VAL=%%L
                if "%%K"=="WorkingSet_MB"  set WS_VAL=%%L
                if "%%K"=="Threads"        set TH_VAL=%%L
                if "%%K"=="Handles"        set HD_VAL=%%L
            )
        )

        REM Remaining run time = DURATION - SAMPLE_AT - 1s (the sample took 1s)
        set /a REMAINING=%DURATION% - %SAMPLE_AT% - 1
        if !REMAINING! GTR 0 timeout /t !REMAINING! /nobreak > nul
    ) else (
        timeout /t %DURATION% /nobreak > nul
    )

    REM Kill any wsnOS.exe still running
    taskkill /f /im wsnOS.exe > nul 2>&1

    REM Brief pause so subsequent start /b doesn't race the previous taskkill
    timeout /t 1 /nobreak > nul

    REM Sanity: did we get any output?
    for %%S in ("!LOG!") do set LOG_SIZE=%%~zS
    if !LOG_SIZE! GTR 0 (
        echo   [OK]   !LOG_SIZE! bytes  CPU=!CPU_VAL!%%  RAM=!WS_VAL!MB  Threads=!TH_VAL!  Handles=!HD_VAL!
        set /a PASS_COUNT+=1
        set DEMO_RESULTS=!DEMO_RESULTS! %%D=OK
    ) else (
        echo   [FAIL] !LOG! is empty - demo produced no output
        set /a FAIL_COUNT+=1
        set DEMO_RESULTS=!DEMO_RESULTS! %%D=EMPTY
    )
    set DEMO_METRICS=!DEMO_METRICS! %%D=[CPU=!CPU_VAL!%%,RAM=!WS_VAL!MB,Th=!TH_VAL!,Hd=!HD_VAL!]
    echo.
)

REM Build a standalone summary file - easier to read than scrolling
REM through env.txt. Includes per-demo log sizes for quick "did anything
REM go very wrong" eyeball check.
set SUMMARY=%LOG_DIR%\summary.txt
echo ============================================================ > "%SUMMARY%"
echo  wsnOS Windows Test Summary                                  >> "%SUMMARY%"
echo ============================================================ >> "%SUMMARY%"
echo  Date         : %DATE% %TIME%                                >> "%SUMMARY%"
echo  Duration/run : %DURATION% sec                               >> "%SUMMARY%"
echo  EXE          : %CD%\%EXE%                                   >> "%SUMMARY%"
echo. >> "%SUMMARY%"
echo  Result : PASS=%PASS_COUNT%  FAIL=%FAIL_COUNT%               >> "%SUMMARY%"
echo  Detail :%DEMO_RESULTS%                                      >> "%SUMMARY%"
echo. >> "%SUMMARY%"
echo  Per-demo log sizes (bytes):                                 >> "%SUMMARY%"
for %%F in ("%LOG_DIR%\*.log") do (
    echo    %%~nxF : %%~zF bytes >> "%SUMMARY%"
)
echo. >> "%SUMMARY%"
echo  Per-demo metrics (CPU%% / RAM / Threads / Handles):         >> "%SUMMARY%"
echo  %DEMO_METRICS%                                              >> "%SUMMARY%"
echo. >> "%SUMMARY%"
echo  Detail metrics: see %LOG_DIR%\<demo>.metrics.txt            >> "%SUMMARY%"
echo. >> "%SUMMARY%"
echo  Send these to dev:                                          >> "%SUMMARY%"
echo    1. zip the whole %LOG_DIR%\ folder, OR                    >> "%SUMMARY%"
echo    2. paste this summary.txt + the smaller .log contents     >> "%SUMMARY%"
echo ============================================================ >> "%SUMMARY%"

echo.
echo ============================================================
echo  Summary
echo ============================================================
echo  PASS (got output)  : %PASS_COUNT%
echo  FAIL (empty log)   : %FAIL_COUNT%
echo  Detail             :%DEMO_RESULTS%
echo.
echo  Per-demo metrics:
echo  %DEMO_METRICS%
echo.
echo  Per-demo log sizes:
for %%F in ("%LOG_DIR%\*.log") do (
    echo    %%~nxF : %%~zF bytes
)
echo.
echo  All logs in: %CD%\%LOG_DIR%\
echo  Summary file: %CD%\%SUMMARY%
echo.
echo  Send the whole %LOG_DIR%\ folder back (zip it - some .log
echo  files can be MBs of repeating text).
echo ============================================================

REM Append summary to env log so it's bundled together
echo. >> "%ENV_LOG%"
echo --- Summary --- >> "%ENV_LOG%"
echo PASS=%PASS_COUNT% FAIL=%FAIL_COUNT% >> "%ENV_LOG%"
echo Detail:%DEMO_RESULTS% >> "%ENV_LOG%"

echo.
echo Press any key to close this window...
pause >nul

endlocal
