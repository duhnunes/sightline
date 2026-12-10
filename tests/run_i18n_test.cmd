@echo off
rem Translations: every marked text translated, same placeholders; game language detection.
rem Usage: tests\run_i18n_test.cmd [--keys]   (--keys lists the marked texts)
setlocal
call "%~dp0common.cmd" || exit /b 1
cl %CLFLAGS% tests\i18n_test.cpp src\i18n.cpp src\lang_tables.cpp advapi32.lib /Fe:%OUT%\i18n_test.exe /Fo:%OUT%\ >%OUT%\i18n_build.txt || (type %OUT%\i18n_build.txt & exit /b 1)
%OUT%\i18n_test.exe %1
