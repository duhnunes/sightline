@echo off
rem Builds a release zip: packaging\package.cmd <version>   (e.g. 1.0.0)
rem Output: build\release\sightline.<version>.zip (e.g. sightline.1.0.1.zip)
rem The name changes with every version, so the Download link on duhnunes.dev/orbit
rem (duhnunes repo, web/content/plugins.ts) must point at the new release's file:
rem github.com/duhnunes/sightline/releases/download/v<version>/sightline.<version>.zip
setlocal
if "%~1"=="" (
  echo usage: packaging\package.cmd ^<version^>
  exit /b 1
)
cd /d "%~dp0.."
findstr /c:"SIGHTLINE_VERSION \"%~1\"" src\version.h >nul || (echo [package] version %~1 does not match src\version.h & exit /b 1)

call "%~dp0..\build.cmd" || exit /b 1
for %%t in (multimon layout store hotkey i18n migrate) do (
  call "%~dp0..\tests\run_%%t_test.cmd" >nul || (echo [package] test %%t FAILED & exit /b 1)
)
cd /d "%~dp0.."
node packaging\make-notices.mjs || exit /b 1

set STAGE=build\release\Sightline-%~1
if exist build\release rmdir /s /q build\release
rem The zip holds the folder the player copies into <game>\bin\win_x64\:
rem tspe\sightline\sightline.dll, where TSPE looks for its plugins.
mkdir "%STAGE%\tspe\sightline" || exit /b 1
copy /y build\sightline.dll "%STAGE%\tspe\sightline\" >nul || exit /b 1
copy /y packaging\LICENSE.txt "%STAGE%\" >nul || exit /b 1
copy /y packaging\THIRD-PARTY-NOTICES.txt "%STAGE%\" >nul || exit /b 1
copy /y packaging\README.txt "%STAGE%\" >nul || exit /b 1
powershell -NoProfile -Command "Compress-Archive -Path '%STAGE%\*' -DestinationPath 'build\release\sightline.%~1.zip' -Force" || exit /b 1
echo [package] OK: build\release\sightline.%~1.zip