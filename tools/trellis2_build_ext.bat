@echo off
rem Builds the native CUDA extensions TRELLIS.2 needs on Windows (MSVC + nvcc 12.8, sm_120).
rem Usage: tools\trellis2_build_ext.bat [nvdiffrast^|flexgemm^|cumesh^|ovoxel^|all]
setlocal EnableExtensions
set ROOT=%~dp0..
if "%1"=="" set TARGET=all
if not "%1"=="" set TARGET=%1

call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1

set CUDA_HOME=D:\tools\trellis\cuda12.8
if defined TRELLIS_CUDA_HOME set CUDA_HOME=%TRELLIS_CUDA_HOME%
set CUDA_PATH=%CUDA_HOME%
set PATH=%CUDA_HOME%\bin;%PATH%
set TORCH_CUDA_ARCH_LIST=12.0
set NVCC_PREPEND_FLAGS=-allow-unsupported-compiler
set DISTUTILS_USE_SDK=1
set MSSdk=1
set MAX_JOBS=12
set USE_NINJA=1
set PY=D:\tools\trellis2\venv\Scripts\python.exe
if defined TRELLIS2_PY set PY=%TRELLIS2_PY%
set SRC=D:\tools\trellis2\src
if defined TRELLIS2_SRC set SRC=%TRELLIS2_SRC%

if "%TARGET%"=="all" goto nvd
if "%TARGET%"=="nvdiffrast" goto nvd
if "%TARGET%"=="flexgemm" goto flexgemm
if "%TARGET%"=="cumesh" goto cumesh
if "%TARGET%"=="ovoxel" goto ovoxel
echo unknown target %TARGET%
exit /b 1

:nvd
echo == nvdiffrast
if not exist "%SRC%\nvdiffrast" git clone -b v0.4.0 https://github.com/NVlabs/nvdiffrast.git "%SRC%\nvdiffrast" || exit /b 1
uv pip install --python "%PY%" --no-build-isolation --no-cache-dir "%SRC%\nvdiffrast" || exit /b 1
if not "%TARGET%"=="all" exit /b 0

:flexgemm
echo == FlexGEMM
uv pip install --python "%PY%" --no-build-isolation --no-cache-dir "%SRC%\FlexGEMM" || exit /b 1
if not "%TARGET%"=="all" exit /b 0

:cumesh
echo == CuMesh
uv pip install --python "%PY%" --no-build-isolation --no-cache-dir "%SRC%\CuMesh" || exit /b 1
if not "%TARGET%"=="all" exit /b 0

:ovoxel
echo == o-voxel
pushd "%ROOT%\external\TRELLIS2\o-voxel"
"%PY%" setup.py install || exit /b 1
popd
exit /b 0
