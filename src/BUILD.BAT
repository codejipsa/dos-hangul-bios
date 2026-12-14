@echo off
if "%WATCOM%"=="" set WATCOM=C:\WATCOM
set PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h
cd /d %~dp0
wcl -q -ms -0 -os -s -w3 -bt=dos HANBIOS.C -fe=HANBIOS.EXE
if exist *.obj del *.obj
