@echo off
rem Parser and command-builder tests for the multimon model.
setlocal
call "%~dp0common.cmd" || exit /b 1
cl %CLFLAGS% tests\multimon_test.cpp src\multimon.cpp src\i18n.cpp src\lang_tables.cpp shell32.lib ole32.lib advapi32.lib /Fe:%OUT%\multimon_test.exe /Fo:%OUT%\ >nul || exit /b 1
%OUT%\multimon_test.exe
