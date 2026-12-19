# Intel Haswell Mesa source replay

Use a clean, separate Mesa checkout with Git tree
`d8ea3a6ac31f9766977b513978bcb18e35147fff`. Run from the Command OS root
with MESA set to the absolute path of that checkout.

```sh
set -eu
test "$(git -C "$MESA" rev-parse --show-toplevel)" = "$MESA"
test "$(git -C "$MESA" rev-parse 'HEAD^{tree}')" = d8ea3a6ac31f9766977b513978bcb18e35147fff
test -z "$(git -C "$MESA" status --porcelain)"
list=components/intel/mesa/COMBINED.sha256
shasum -a 256 -c "$list"
while read -r digest file; do
    git -C "$MESA" apply --whitespace=error-all "$PWD/$file"
done < "$list"
```

The manifest lists 39 patches in application order. Start with the 18
Vulkan patches. Of the 31 GL entries, 11 already reverse-apply exactly.
Use Vulkan's vec4 bindless sampler header write as described in
[gl/FINAL_SERIES](gl/FINAL_SERIES), keeping the other variant for GL-only
builds. Apply the remaining 19 GL patches and the two Crocus performance
patches. The individual series retain their own scope and held-out changes.

On December 19 a fresh replay matched the independently composed source
tree byte for byte. This checks source composition only. The combined
driver still needs a build and device tests. See each lane's results for
the original kit versions and outstanding conformance failures.
