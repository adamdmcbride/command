# MacBook: source to use the Intel GL lane's GPU-tested rusticl-on-crocus kit in place, read-only
# (OpenCL 3.1 FULL on the Iris 5100; no SVM, pipes, device enqueue or generic address space).
CLK=${MAC_CLKIT:-/home/deck/claude-intel-gl/cld8}
export OCL_ICD_VENDORS=$CLK/etc/OpenCL/vendors RUSTICL_ENABLE=crocus RUSTICL_FEATURES=fp64
export LD_LIBRARY_PATH=$CLK/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export MESA_SHADER_CACHE_DIR=$HOME/claude-khronos/shadercache MAC_CL_KIT=${CLK##*/}
