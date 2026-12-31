@echo off
setlocal
set "rime_dir=%APPDATA%\RimeFlow"
for /f "tokens=2*" %%a in ('reg query "HKCU\Software\Rime\RimeFlow" /v RimeUserDir 2^>nul') do set "rime_dir=%%b"
"%~dp0WeaselSetup.exe" /validate-userdir:"%rime_dir%"
if errorlevel 1 exit /b 1
call "%~dp0rimeflow-recipe-installer.bat" %*
exit /b %errorlevel%
