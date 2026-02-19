@echo off
if "%1"=="" goto usage
SET WATCOM=C:\DEVEL\WATCOMC
SET PATH=C:\DEVEL\WATCOMC\BINW;%PATH%
SET INCLUDE=C:\DEVEL\WATCOMC\H
SET MTCPCFG=C:\SYS\MTCP\MTCPCONF.TXT
echo === Downloading %1.C ===
C:\SYS\MTCP\HTGET.EXE -o C:\%1.C http://10.0.2.2:8088/%1.c
echo === Compiling %1.C ===
WCL -fe=C:\%1.EXE C:\%1.C
if errorlevel 1 goto error
echo === BUILD OK ===
goto end
:error
echo === BUILD FAILED ===
goto end
:usage
echo Usage: NBUILD2 filename (without .C extension)
:end
