#requires -version 5.1
<#
Rebuilds the Microsoft TRELLIS.2 environment for this repo on Windows.

This is the TRELLIS 1 -> TRELLIS.2 rewrite: 4B flow-matching model on O-Voxel
sparse latents, PBR output (base colour + metallic/roughness), up to 1536^3.
See docs/TRELLIS.md for the full story and the Windows port notes.

Stack: python 3.12 (uv venv), torch 2.9.1+cu128 (sm_120 for RTX 50xx),
flash-attn 2.8.3 wheel, triton-windows 3.5.1, then source builds of
nvdiffrast 0.4.0, FlexGEMM, CuMesh and o-voxel (CUDA 12.8 nvcc + MSVC 2022).
Community Windows patches applied automatically:
  tools/patches/trellis2_pr100_windows_build.diff         (o-voxel MSVC fixes)
  tools/patches/trellis2_flexgemm_msvc_template_data_ptr.patch

Requires: uv + git + curl on PATH, Visual Studio 2022 C++ build tools,
~45 GB free on the target drive (weights 16 GB + SD3.5 refs 16 GB + env).

Usage: powershell -ExecutionPolicy Bypass -File tools/trellis_setup.ps1
#>
param(
    [string]$Root = "D:/tools/trellis2",
    [string]$CudaHome = "D:/tools/trellis/cuda12.8",
    [string]$Repo = (Split-Path -Parent $PSScriptRoot)
)

$ErrorActionPreference = "Stop"
$env:UV_CACHE_DIR = "$Root/uv-cache"
$py = "$Root/venv/Scripts/python.exe"

function Run([string]$exe, [string[]]$argv) {
    & $exe @argv
    if ($LASTEXITCODE -ne 0) { throw "$exe $($argv -join ' ') failed with exit code $LASTEXITCODE" }
}
function Uv([string[]]$argv) {
    if (-not (Test-Path $py)) { throw "venv missing: $py" }
    Run "uv" (@("pip") + $argv + @("--python", $py))
}

New-Item -ItemType Directory -Force -Path $Root, "$Root/src", "$Root/hf" | Out-Null

# 1. Python 3.12 venv
if (-not (Test-Path $py)) {
    Write-Host "== uv venv $Root/venv"
    Run "uv" @("venv", "$Root/venv", "--python", "3.12.11")
}

# 2. PyTorch cu128 (torch 2.9 for the Windows-built extensions and sm_120)
Write-Host "== torch 2.9.1+cu128"
Uv @("install", "--index-url", "https://download.pytorch.org/whl/cu128", "torch==2.9.1", "torchvision==0.24.1")

# 3. Runtime deps (see external/TRELLIS2/setup.sh --basic, minus Linux-only bits)
Write-Host "== runtime deps"
Uv @("install", "setuptools", "wheel", "ninja", "pybind11", "packaging",
     "pillow", "imageio", "imageio-ffmpeg", "tqdm", "easydict", "opencv-python-headless",
     "trimesh", "transformers==4.57.1", "timm", "kornia", "zstandard", "plyfile", "scipy",
     "safetensors", "huggingface_hub", "xatlas", "diffusers", "accelerate", "sentencepiece", "protobuf",
     "triton-windows==3.5.1.post24")
Uv @("install", "git+https://github.com/EasternJournalist/utils3d.git@9a4eb15e4021b67b12c460c7057d642626897ec8")
# flash-attn prebuilt for cu128 / torch 2.9 / cp312 (bdashore3 releases)
Uv @("install", "https://github.com/bdashore3/flash-attention/releases/download/v2.8.3/flash_attn-2.8.3+cu128torch2.9.0cxx11abiFALSE-cp312-cp312-win_amd64.whl")

# 4. CUDA 12.8 nvcc home + headers for ATen (reused if TRELLIS 1 already unpacked it)
if (-not (Test-Path "$CudaHome/bin/nvcc.exe")) {
    Write-Host "== unpack CUDA 12.8.1 to $CudaHome"
    $cudaUrl = "https://developer.download.nvidia.com/compute/cuda/12.8.1/local_installers/cuda_12.8.1_572.61_windows.exe"
    New-Item -ItemType Directory -Force -Path "$Root/_cuda" | Out-Null
    $seven = "$Root/_cuda/7zr.exe"
    if (-not (Test-Path $seven)) { Run "curl.exe" @("-sS", "-L", "-o", $seven, "https://www.7-zip.org/a/7zr.exe") }
    $installer = "$Root/_cuda/cuda_12.8.1_572.61_windows.exe"
    if (-not (Test-Path $installer)) { Run "curl.exe" @("-sS", "-L", "-o", $installer, $cudaUrl) }
    Run $seven @("x", $installer, "cuda_nvcc", "cuda_cudart", "cuda_cccl", "cuda_nvrtc", "-o$Root/_cuda/pkg", "-y")
    New-Item -ItemType Directory -Force -Path "$CudaHome/bin", "$CudaHome/include", "$CudaHome/lib/x64" | Out-Null
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_nvcc/nvcc/bin/*" "$CudaHome/bin/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_nvcc/nvcc/nvvm" "$CudaHome/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_nvcc/nvcc/include/*" "$CudaHome/include/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_cudart/cudart/include/*" "$CudaHome/include/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_cccl/thrust/include/*" "$CudaHome/include/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_nvrtc/nvrtc_dev/include/*" "$CudaHome/include/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_nvcc/nvcc/lib/x64/*" "$CudaHome/lib/x64/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_cudart/cudart/lib/x64/*" "$CudaHome/lib/x64/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_cudart/cudart/bin/*" "$CudaHome/bin/"
    Copy-Item -Recurse -Force "$Root/_cuda/pkg/cuda_nvrtc/nvrtc_dev/lib/x64/*" "$CudaHome/lib/x64/"
    Remove-Item -Recurse -Force "$Root/_cuda/pkg", $installer
}
Uv @("install", "nvidia-cuda-nvcc-cu12==12.8.93", "nvidia-cuda-runtime-cu12==12.8.90",
     "nvidia-cuda-cccl-cu12==12.8.90", "nvidia-cusparse-cu12==12.5.10.65",
     "nvidia-cublas-cu12==12.8.5.5", "nvidia-cusolver-cu12==11.6.4.69")
foreach ($hdr in "cusparse", "cublas", "cusolver") {
    $inc = "$Root/venv/Lib/site-packages/nvidia/$hdr/include"
    if (Test-Path $inc) { Copy-Item -Recurse -Force "$inc/*" "$CudaHome/include/" }
}

# 5. Sources + community Windows patches
Write-Host "== sources"
if (-not (Test-Path "$Repo/external/TRELLIS2/trellis2")) {
    Run "git" @("clone", "--depth", "1", "https://github.com/microsoft/TRELLIS.2.git", "$Repo/external/TRELLIS2")
}
Push-Location "$Repo/external/TRELLIS2"
if (-not (Test-Path "o-voxel/build_windows.bat")) {
    Run "git" @("apply", "$Repo/tools/patches/trellis2_pr100_windows_build.diff")
}
Run "git" @("-C", "o-voxel", "submodule", "update", "--init", "--recursive")
Pop-Location
if (-not (Test-Path "$Root/src/FlexGEMM/.git")) {
    Run "git" @("clone", "--depth", "1", "https://github.com/JeffreyXiang/FlexGEMM.git", "$Root/src/FlexGEMM")
    Run "git" @("-C", "$Root/src/FlexGEMM", "apply", "$Repo/tools/patches/trellis2_flexgemm_msvc_template_data_ptr.patch")
}
if (-not (Test-Path "$Root/src/CuMesh/.git")) {
    Run "git" @("clone", "--depth", "1", "https://github.com/JeffreyXiang/CuMesh.git", "$Root/src/CuMesh")
    Run "git" @("-C", "$Root/src/CuMesh", "submodule", "update", "--init", "--recursive")
}

# 6. Native CUDA extensions (sets MSVC + nvcc 12.8, sm_120, builds all four)
$env:TRELLIS_CUDA_HOME = $CudaHome
Write-Host "== build extensions"
Run "cmd.exe" @("/c", "$Repo\tools\trellis2_build_ext.bat", "all")
# Pin the 3D grid-sample Triton kernel to one known-good config: its autotuner
# intermittently raises cudaErrorInvalidConfiguration on Windows/sm_120 while
# baking PBR textures (tools/patches/flexgemm_grid_sample_single_config.py).
Copy-Item -Force "$Repo/tools/patches/flexgemm_grid_sample_single_config.py" "$Root/venv/Lib/site-packages/flex_gemm/kernels/triton/grid_sample/config.py"

# 7. Weights: TRELLIS.2-4B + public mirrors of the gated DINOv3 / RMBG-2.0 repos
$env:HF_HOME = "$Root/hf"
Write-Host "== download weights (16 GB, one-off)"
Run $py @("-c", "from huggingface_hub import snapshot_download as d; d('microsoft/TRELLIS.2-4B'); d('camenduru/dinov3-vitl16-pretrain-lvd1689m'); d('camenduru/RMBG-2.0'); print('weights ok')")

# 8. Lock + smoke note
& uv pip freeze --python $py | Out-File -FilePath "$Root/requirements-lock.txt" -Encoding utf8
Write-Host ""
Write-Host "TRELLIS.2 environment ready at $Root"
Write-Host "Check: $py tools/trellis_generate.py --image external/TRELLIS2/assets/example_image/<pick>.webp --name trellis2_smoke --pipeline-type 512 --height 0.5 --no-register"
Write-Host "Note: Windows build needs the two patches in tools/patches (docs/TRELLIS.md)."
