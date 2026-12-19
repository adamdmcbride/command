# Pi, sourced: OpenCL for AdaptiveCpp = the OpenCL lane's newest rusticl kit (~/claude-opencl/kits/kit-*,
# read only), through a private ICD vendor dir; nothing installed. Exports CL_KIT with the kit name.
K=$HOME/claude-khronos
# Default: the OpenCL lane kit the coordinator named GPU-tested (kit-s26, sha 65fd782e); CL_KIT_DIR overrides.
CLK=${CL_KIT_DIR:-$HOME/claude-opencl/kits/kit-s26}; CLK=${CLK%/}; export CL_KIT=${CLK##*/}
mkdir -p $K/env/ocl-icd; echo "$CLK/libRusticlOpenCL.so.1" > $K/env/ocl-icd/rusticl.icd
export OCL_ICD_VENDORS=$K/env/ocl-icd RUSTICL_ENABLE=v3d LD_LIBRARY_PATH=$CLK:$K/inst/acpp/lib:${LD_LIBRARY_PATH:-}
export ACPP_VISIBILITY_MASK=${ACPP_VISIBILITY_MASK:-ocl}
