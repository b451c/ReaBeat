@echo off
rem Build the test extension in a Visual Studio x64 prompt. usage: build.bat <output .dll>
rem Then: python run_windows.py ... <work dir> <test letters> <output .dll> <another onnxruntime.dll>
if "%~1"=="" (echo usage: build.bat ^<output .dll^> & exit /b 2)
cl /nologo /O2 /W3 /LD /MT /D_CRT_SECURE_NO_WARNINGS "%~dp0ortclash.c" "/Fo%~dpn1.obj" "/Fe%~1" /link /NOLOGO "/IMPLIB:%~dpn1.lib"
