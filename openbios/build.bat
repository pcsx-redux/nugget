@echo off
setlocal
cd /d "%~dp0"
call ..\dockermake.bat all -j4
