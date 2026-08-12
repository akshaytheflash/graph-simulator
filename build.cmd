@echo off
setlocal
rem Build script for the DSA Network Failure & Routing Engine.
rem Produces build\engine.exe (server/cli) and build\tests.exe (test suite).
rem Uses MinGW g++: builds with whatever g++ is on PATH.

set SRC=engine\main.cpp engine\engine.cpp engine\algorithms.cpp
set TESTSRC=tests\tests.cpp engine\engine.cpp engine\algorithms.cpp
set LDFLAGS=-lws2_32 -static -static-libgcc -static-libstdc++
set CXXFLAGS=-std=c++17 -O2 -Iengine

if not exist build mkdir build

where g++ >nul 2>&1
if errorlevel 1 goto NOGXX

echo [1/3] compiling engine + HTTP server...
g++ %CXXFLAGS% %SRC% -o build\engine.exe %LDFLAGS%
if errorlevel 1 goto ENGFAIL

echo [2/3] compiling test suite...
g++ %CXXFLAGS% %TESTSRC% -o build\tests.exe %LDFLAGS%
if errorlevel 1 goto TESTSFAIL

echo [3/3] running tests...
build\tests.exe
if errorlevel 1 goto TESTSRUNFAIL

echo.
echo Build OK. Start the web UI with:  run.cmd
exit /b 0

:NOGXX
echo [error] g++ not found. Install MinGW-w64 and add it to PATH.
exit /b 1

:ENGFAIL
echo [error] engine build failed.
exit /b 1

:TESTSFAIL
echo [error] tests build failed.
exit /b 1

:TESTSRUNFAIL
echo [error] test suite returned failures.
exit /b 1