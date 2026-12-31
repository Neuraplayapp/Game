import triton

# Single fixed config (BM=8, BK=8, 2 warps). The FlexGEMM Triton autotuner's
# benchmark loop intermittently raises cudaErrorInvalidConfiguration while
# tuning the 3D grid-sample kernel on Windows/sm_120 (seen during TRELLIS.2
# texture baking). This is the config the autotuner picks for every cached
# RTX 5080 shape, so pinning it removes the crash without a visible slowdown.
autotune_config = [
    triton.Config({'BM': 8, 'BK': 8}, num_warps=2),
]
