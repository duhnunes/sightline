@echo off
rem Builds a release zip: packaging\package.cmd <version>   (e.g. 1.0.0)
rem Output: build\release\Sightline.zip
rem The name never changes: the site's /download link points at
rem github.com/duhnunes/sightline/releases/latest/download/Sightline.zip,
rem so upload it to the release under that exact name. The version goes in the release title.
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
powershell -NoProfile -Command "Compress-Archive -Path '%STAGE%\*' -DestinationPath 'build\release\Sightline.zip' -Force" || exit /b 1
echo [package] OK: build\release\Sightline.zip (version %~1)