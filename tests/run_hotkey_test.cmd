@echo off
rem Hotkey text in settings.ini.
setlocal
call "%~dp0common.cmd" || exit /b 1
cl %CLFLAGS% tests\hotkey_test.cpp src\hotkey.cpp user32.lib /Fe:%OUT%\hotkey_test.exe /Fo:%OUT%\ >nul || exit /b 1
%OUT%\hotkey_test.exe
