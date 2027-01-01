@echo off
rem Unit tests of the detection core with MSVC (see run.sh).
rem
rem   tests\unit\run_windows.cmd [ONNX Runtime folder]
rem
rem Default ONNX Runtime: vendor\onnxruntime; model: %USERPROFILE%\.reabeat\models or REABEAT_MODEL.
setlocal
pushd "%~dp0..\.."
set "ORT=%~1"
if "%ORT%"=="" set "ORT=%CD%\vendor\onnxruntime"
if "%REABEAT_MODEL%"=="" set "REABEAT_MODEL=%USERPROFILE%\.reabeat\models\beat_this_final0.onnx"
set "OUT=%TEMP%\reabeat-unit-%RANDOM%%RANDOM%"
mkdir "%OUT%" || exit /b 1
set RESULT=1

where cl >nul 2>nul && goto compile
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || goto done

:compile
set "DIR=%CD:\=/%/tests/unit"
set FLAGS=/nologo /std:c++20 /O2 /W3 /EHsc /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX "/DUNIT_TEST_DIR=\"%DIR%\"" /Isrc /Itests\unit /Ivendor /Ivendor\reaper-sdk\sdk /Ivendor\WDL /Ivendor\WDL\WDL "/Fo%OUT%\\"
set CORE=src\BeatConsistency.cpp src\BeatDetector.cpp src\BeatInterpolator.cpp src\DownbeatCleaner.cpp src\FilenameParser.cpp src\LevelPath.cpp src\MelSpectrogram.cpp src\MeterOverride.cpp src\MetricalLevel.cpp src\Postprocessor.cpp src\PulseBridge.cpp src\Resampler.cpp src\SavedResults.cpp src\TempoEstimator.cpp src\TimeSigDetector.cpp
cl %FLAGS% /DREABEAT_HAS_ONNX=0 tests\unit\main.cpp tests\unit\reaper_api.cpp tests\unit\test_audio.cpp tests\unit\test_beats.cpp tests\unit\test_level.cpp tests\unit\test_metadata.cpp tests\unit\test_meter.cpp tests\unit\test_midi.cpp tests\unit\test_saved.cpp %CORE% "/Fe%OUT%\unit.exe" || goto done
"%OUT%\unit.exe" || goto done

if not exist "%ORT%\lib\onnxruntime.dll" goto skip
rem The real loader: nothing links against ONNX Runtime, it is found next to the test program
set FLAGS=%FLAGS% /DREABEAT_HAS_ONNX=1 /DORT_API_MANUAL_INIT "/I%ORT%\include"
cl %FLAGS% tests\unit\ort_status.cpp src\OrtRuntime.cpp "/Fe%OUT%\ort_status.exe" || goto done
call :expect "no library" "reabeat_onnxruntime-x64.dll is missing" || goto done
echo not a library> "%OUT%\reabeat_onnxruntime-x64.dll"
call :expect "damaged library" "reabeat_onnxruntime-x64.dll is damaged" || goto done
del "%OUT%\reabeat_onnxruntime-x64.dll"
copy "%ORT%\lib\onnxruntime.dll" "%OUT%" >nul
call :expect "release page name" "usable" || goto done
ren "%OUT%\onnxruntime.dll" reabeat_onnxruntime-x64.dll
call :expect "installed name, eight threads at once" "usable" || goto done

if not exist "%REABEAT_MODEL%" goto skip
cl %FLAGS% tests\unit\main.cpp tests\unit\reaper_api.cpp tests\unit\test_model.cpp %CORE% src\InferenceProcessor.cpp src\InferenceThreads.cpp src\OrtRuntime.cpp "/Fe%OUT%\model.exe" || goto done
"%OUT%\model.exe" || goto done
set RESULT=0
goto done

:skip
echo skipped: detector tests (no ONNX Runtime or no model)
set RESULT=0

:done
rmdir /s /q "%OUT%"
popd
exit /b %RESULT%

:expect
"%OUT%\ort_status.exe" > "%OUT%\answer.txt"
findstr /l /c:"%~2" "%OUT%\answer.txt" >nul && (echo ok    Loader: %~1& exit /b 0)
echo FAIL  Loader: %~1
type "%OUT%\answer.txt"
exit /b 1
