#!/bin/bash
# sgsum.sh: summarises clk output of probes/sgd.cl (4 words per item: lid gid laddr count).
awk '/arg 0:/{for(i=5;i<=NF;i++) w[n++]=strtonum("0x"$i)} END{bad=0; for(j=0;j<n/4;j++){ if(w[4*j+3]!=9) bad++; a[w[4*j+2]]++; if (w[4*j]!=j%9 || w[4*j+1]!=int(j/9)) idbad++ } na=0; for(x in a) na++; printf "SGD items=%d count!=9: %d id-wrong: %d distinct-laddr: %d\n", n/4, bad, idbad, na; for(j=0;j<12;j++) printf "%d:%d,%d,%x,%d ", j, w[4*j], w[4*j+1], w[4*j+2], w[4*j+3]; print ""}'
