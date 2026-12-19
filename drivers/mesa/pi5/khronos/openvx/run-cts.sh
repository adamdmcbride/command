#!/bin/bash
# Pi: OpenVX CTS in the slices upstream CI uses (.github/workflows/ci.yml), one process per slice.
# IMPL=sample (Khronos sample impl: CPU reference, no GPU lock, nice 15) or IMPL=mivisionx (OpenCL on V3D via
# rusticl: GPU queue, env/gpu.sh) or IMPL=mac (MacBook: MIVisionX x86_64 on rusticl crocus, mac-gpu-cool.sh). Results: logs/openvx-<IMPL>/<slice>.txt; summary lines "SLICE name passed/total".
K=$HOME/claude-khronos; O=$K/openvx; IMPL=${IMPL:-sample}; L=$K/logs/openvx-$IMPL${TAG:+-$TAG}; mkdir -p $L
case $IMPL in
  sample) LIB=$O/inst/openvx/bin; CTS=$O/build/openvx/cts/bin/vx_test_conformance;;
  mivisionx) LIB=$K/inst/mivisionx/lib:${CL_KIT_DIR:-$HOME/claude-opencl/kits/kit-s26}  # kit dir: rusticl's LLVM libs
    [ -n "${DIRECT:-}" ] && LIB=$K/inst/mivisionx/lib${CL_KIT_DIR:+:$CL_KIT_DIR}  # suite.sh: the bundled driver's rusticl
    export AGO_LOG_STDERR=1; CTS=$O/build/mivisionx-cts/bin/vx_test_conformance
    export AGO_DEFAULT_TARGET=${AGO_TARGET:-GPU};;  # MIVisionX: run every node on the OpenCL (V3D) target
  mac) if [ -n "${DIRECT:-}" ] && [ -z "${CL_KIT_DIR:-}" ]; then CLK=/nonexistent; else . $K/mac-cl-env.sh; echo "MAC_CL_KIT $MAC_CL_KIT"; fi  # Intel GL lane's rusticl crocus kit, in place
    LIB=$K/inst/mivisionx-x86_64/lib:$CLK/lib; CTS=$O/build/mivisionx-x86_64-cts/bin/vx_test_conformance
    export AGO_DEFAULT_TARGET=${AGO_TARGET:-GPU};;  # MacBook: MIVisionX on rusticl crocus (Haswell), heat-guarded per slice
esac
S=(
 "base GraphBase.*:Logging.*:SmokeTestBase.*:SmokeTest.*:TargetBase.*:Target.*"
 "graph Graph.*:GraphEnhanced.*:GraphCallback.*:GraphDelay.*:GraphDelayTensor.*:GraphROI.*:UserNode.*:-GraphPipeline.*:-GraphStreaming.*"
 "objects Scalar.*:Array.*:ObjectArray.*:Matrix.*:Convolution.*:Distribution.*:LUT.*:Histogram.*"
 "udo UserDataObject.*"
 "userkernel UserNode.*:UserKernel.*"
 "ix Graph/ExportImport*:*IX*:ExtensionObject.*"
 "pipeline GraphPipeline.*:-*loop_count=100*:-*loop_count=1000*"
 "pipeline-long *loop_count=100*:*loop_count=1000*"
 "streaming GraphStreaming.*"
 "nn TensorNetworks.*:*NN*:VxKernelOfNNAndNNEF.*:VxParameterOfNNAndNNEF.*:MetaFormatOfNNAndNNEF.*:UserKernelsOfNNAndNNEF.*"
 "nnef *NNEF*"
 "color ColorConvert.*:ChannelExtract.*:ChannelCombine.*:vxConvertDepth.*:vxuConvertDepth.*"
 "filter Box3x3.*:Gaussian3x3.*:Median3x3.*:Dilate3x3.*:Erode3x3.*:Sobel3x3.*:Magnitude.*:Phase.*:NonLinearFilter.*:Convolve.*:EqualizeHistogram.*:HistogramEq*:Threshold.*:AccumulateWeighted*:Accumulate*:AccumulateSquare*"
 "arith vxAddSub.*:vxuAddSub.*:vxMultiply.*:vxuMultiply.*:vxBinOp8u.*:vxuBinOp8u.*:vxBinOp16s.*:vxuBinOp16s.*:vxBinOp1u.*:vxuBinOp1u.*:vxNot.*:vxuNot.*:vxAbsDiff.*:vxuAbsDiff.*:WeightedAverage.*"
 "geometry Scale.*:WarpAffine.*:WarpPerspective.*:Remap.*:HalfScaleGaussian.*"
 "features HarrisCorners.*:FastCorners.*:vxCanny.*:vxuCanny.*"
 "stats MeanStdDev.*:MinMaxLoc.*:Integral.*"
 "image Image.*:vxCopyImagePatch.*:vxMapImagePatch.*:vxCreateImageFromChannel.*:vxCopyRemapPatch.*:vxMapRemapPatch.*"
 "pyramid GaussianPyramid.*:LaplacianPyramid.*:LaplacianReconstruct.*:OptFlowPyrLK.*"
 "tensorop TensorOp.*:Min.*:Max.*"
 "tensor Tensor*.*:-TensorOp.*"
 "enh HogCells.*:HogFeatures.*:MatchTemplate.*:LBP.*"
 "enh2 Copy.*:Nonmaxsuppression.*:Houghlinesp.*"
 "bilateral BilateralFilter.*"
 "control ControlFlow.*"
)
[ -n "${SLICE:-}" ] && S=("$SLICE")  # one custom slice: SLICE="name filter"
for s in "${S[@]}"; do n=${s%% *}; f=${s#* }
  [ -n "${ONLY:-}" ] && ! [[ $n =~ $ONLY ]] && continue
  [ -s $L/$n.txt ] && grep -q "^#REPORT" $L/$n.txt && { echo "SKIP $n"; continue; }
  [ $IMPL = mivisionx ] && { [ -e $K/logs/SUSPECT-openvx-$IMPL-$n ] && { echo "SKIP $n (suspected V3D reset)"; continue; }; [ -e $K/queue/STOP ] && { echo "STOP: $(cat $K/queue/STOP)"; break; }; }
  run="env LD_LIBRARY_PATH=$LIB:$(dirname $(dirname $CTS))/lib:${LD_LIBRARY_PATH:-} VX_TEST_DATA_PATH=$O/test_data/ timeout ${T:-1100} $CTS --filter=$f"
  if [ $IMPL = sample ]; then nice -n 15 $run > $L/$n.txt 2>&1
  elif [ -n "${DIRECT:-}" ]; then ${SCREEN:?}  --term "OpenVX CTS $n" $run > $L/$n.txt 2>&1  # scripts/suite.sh: caller holds the lock
  elif [ $IMPL = mac ]; then $K/mac-gpu-cool.sh $K/with-screen.sh --term "OpenVX CTS $n" $run > $L/$n.txt 2>&1
  else GPU_TIMEOUT=${T:-1100} $K/env/gpu.sh $K/env/guard.sh openvx-$IMPL-$n $K/env/with-screen.sh --term "OpenVX CTS $n" bash -c ". $K/sycl/cl-env.sh; $run" > $L/$n.txt 2>&1; fi  # R-0684: output shown on the screen
  echo "SLICE $n rc=$? $(grep -m1 "^#REPORT" $L/$n.txt)"
done
