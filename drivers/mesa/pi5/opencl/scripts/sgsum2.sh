#!/bin/bash
# sgsum2.sh: summarises clk output of probes/sgd2.cl (lid gid bad first per item).
awk '/arg 0:/{for(i=5;i<=NF;i++) w[n++]=strtonum("0x"$i)} END{nb=0; for(j=0;j<n/4;j++) if(w[4*j+2]) { nb++; if (shown<6) { printf "item%d lid=%d gid=%d bad=%d first=%d\n", j, w[4*j], w[4*j+1], w[4*j+2], w[4*j+3]; shown++ } } printf "SGD2 items=%d items-with-bad=%d\n", n/4, nb}'
