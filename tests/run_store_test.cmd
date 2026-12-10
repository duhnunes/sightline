@echo off
rem Layout, backup and settings files (in a temporary folder).
setlocal
call "%~dp0common.cmd" || exit /b 1
cl %CLFLAGS% tests\store_test.cpp src\store.cpp src\i18n.cpp src\lang_tables.cpp shell32.lib advapi32.lib /Fe:%OUT%\store_test.exe /Fo:%OUT%\ >nul || exit /b 1
%OUT%\store_test.exe
