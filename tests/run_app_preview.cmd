@echo off
rem Builds tests\app_preview.cpp with the real src\app.cpp (fake console and
rem overlay) and renders every page of the window to BMP files.
rem Usage: tests\run_app_preview.cmd [output folder] [language code: en, de, pt_br...]   (default build\test\pages, en)
setlocal
call "%~dp0common.cmd" || exit /b 1
set IMGUI=third_party\imgui
set SRC=src\app.cpp src\i18n.cpp src\lang_tables.cpp src\theme.cpp src\multimon.cpp src\layout.cpp src\store.cpp src\hotkey.cpp
set IMGUI_SRC=%IMGUI%\imgui.cpp %IMGUI%\imgui_draw.cpp %IMGUI%\imgui_tables.cpp %IMGUI%\imgui_widgets.cpp %IMGUI%\backends\imgui_impl_win32.cpp %IMGUI%\backends\imgui_impl_dx11.cpp
cl %CLFLAGS% /I %IMGUI% /I %IMGUI%\backends tests\app_preview.cpp %SRC% %IMGUI_SRC% /Fe:%OUT%\app_preview.exe /Fo:%OUT%\ >%OUT%\app_preview_build.txt || (type %OUT%\app_preview_build.txt & exit /b 1)
%OUT%\app_preview.exe %1 %2
