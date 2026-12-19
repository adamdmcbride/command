# Sourced by combine.sh when SPEED=1: Codex's stable GL/ES speed series (lead c4b9cf15, soc40/idx.cmd order)
w=/mnt/command-os/work
fin=$w/finite40.wJ79kGVz; sgs=$w/stablegs40.0YUpyaSw; co=$w/coord40.8Gqen5xj; ra=$w/ratio40.FuVHBuDO
for d in "$fin" "$sgs" "$co" "$ra"; do (cd "$d"; sha256sum --quiet -c records.sha); done
speed=("$fin"/{quotient,signed,packed,floor,dynamic,cap,both,combo,signedroot,inverse,reuse,pair,curve,step,unit,finite}.patch "$sgs"/{vertex,factor,gsvertex}.patch "$co"/{compact,array,local,lazy,domain,refine,wide,square,estimate,quant}.patch "$co/input/relink.patch" "$co"/{fast,narrow,fold,packed,shared,select,shortids,cachekey}.patch "$ra/lit.patch")
for s in "${speed[@]}"; do
 tag="speed_$(basename "$(dirname "$s")"|cut -d. -f1)_$(basename "$s" .patch)"
 if git -C mesa-main apply -R --check "$s" 2>/dev/null; then echo "$tag" >> "$log/contained"; echo "CONTAINED $tag"
 else try "$tag" "$s"; fi
done
