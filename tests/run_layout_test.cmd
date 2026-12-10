@echo off
rem Geometry tests for the on-screen layout editor (drag, resize, snapping).
setlocal
call "%~dp0common.cmd" || exit /b 1
cl %CLFLAGS% tests\layout_test.cpp src\layout.cpp /Fe:%OUT%\layout_test.exe /Fo:%OUT%\ >nul || exit /b 1
%OUT%\layout_test.exe
