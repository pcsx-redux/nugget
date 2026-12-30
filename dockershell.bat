@echo off
setlocal EnableDelayedExpansion

rem The directory mounted as /project is the closest one that holds both this
rem script and the current directory, so that a project can have this repository
rem as a subdirectory. A whole drive is not mounted.
set "CWD=%cd%\"
for %%I in ("%~dp0.") do set "ROOT=%%~fI"
set "REL="
set "FOUND="
for /l %%i in (1,1,64) do if not defined FOUND (
    call set "REL=%%CWD:*!ROOT!\=%%"
    if /i "!ROOT!\!REL!"=="!CWD!" (set "FOUND=1") else for %%P in ("!ROOT!\..") do set "ROOT=%%~fP"
)
if not defined FOUND (
    set "ROOT=%cd%"
    set "REL="
)
if defined REL set "REL=!REL:\=/!"

docker pull ghcr.io/grumpycoders/pcsx-redux-build:latest
docker run --rm -t -i -w"/project/%REL%" -v "%ROOT%:/project" ghcr.io/grumpycoders/pcsx-redux-build:latest bash -l
