@echo off
rem Copying Sightline 0.x's files into the TSPE folder (in a temporary folder).
setlocal
call "%~dp0common.cmd" || exit /b 1
cl %CLFLAGS% tests\migrate_test.cpp src\migrate.cpp /Fe:%OUT%\migrate_test.exe /Fo:%OUT%\ >nul || exit /b 1
%OUT%\migrate_test.exe
