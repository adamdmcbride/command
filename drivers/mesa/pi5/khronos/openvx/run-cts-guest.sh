#!/bin/bash
# M5 Lima guest: OpenVX CTS on the Khronos sample implementation (CPU reference, not a GPU result), using the
# slices in run-cts.sh. Keeps CPU load off the Pi, whose GPU queue other lanes time.
K=/mnt/command-os/work/claude-khronos
mkdir -p $K/pi-layout/openvx; cd $K/pi-layout/openvx
ln -sfn $K/inst inst; mkdir -p build; ln -sfn $K/build/openvx build/openvx; ln -sfn $K/src/OpenVX-sample-impl/cts/test_data test_data
HOME=$K/pi-layout-home; mkdir -p $HOME; ln -sfn $K/pi-layout $HOME/claude-khronos; mkdir -p $K/pi-layout/logs
ln -sfn $K/openvx-run-cts.sh $K/pi-layout/openvx/run-cts.sh
HOME=$HOME IMPL=sample bash $K/openvx-run-cts.sh "$@"
