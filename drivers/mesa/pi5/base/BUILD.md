# Pi 5 private Mesa development build

The [consolidated patch](deliver2/Pi5.patch) is a source artifact for **Command's Mesa tree at 5040b58efe5f8b3894ef58aafa6b9ea67698f25f**. That tree already includes the initial Command Vulkan 1.4 work. It is not the original upstream Mesa tree. Keep this work isolated. The driver versions, test programs and evidence are summarized in [Standards.md](Standards.md).

## Reproduce in a clean, disposable copy

Use the exact revision in the ARM64 build environment. Start in the Mesa source directory. Set `proof` to the absolute path of this report's directory. Preserve the current checkout and all installed libraries.

```sh
set -eu
test "$(git rev-parse HEAD)" = 5040b58efe5f8b3894ef58aafa6b9ea67698f25f
test -z "$(git status --porcelain)"
(cd "$proof/deliver2" && sha256sum -c Pi5.sha)
git apply --check --whitespace=error-all "$proof/deliver2/Pi5.patch"
git apply --whitespace=error-all "$proof/deliver2/Pi5.patch"
sha256sum --quiet -c "$proof/deliver2/content.sha"
```

With the pinned SDK and configured `mc-build-pf` directory alongside the source, the targets are `src/broadcom/vulkan/libvulkan_broadcom.so` and `src/gallium/targets/dri/libgallium-27.0.0-devel.so`. The SDK, toolchain, build directory and paths matter for binary reproducibility. Neither the SDK nor the build directory is bundled here. [The build record](deliver2.cmd) identifies the original SDK archive and demonstrates reconstruction in a private mount namespace without a GPU. It is a record of a specific run and uses single-use output names. There is no installation step.

After verification, undo only the isolated change in the same disposable copy.

```sh
git apply --reverse --check "$proof/deliver2/Pi5.patch"
git apply --reverse "$proof/deliver2/Pi5.patch"
git diff --exit-code HEAD
```

## Recorded outputs

The workspace on the M5 is `~/Developer/command-build/command-os/work/port17.1vfCaNKG`. The source combines an [ordered series of 134 patches](bundle/order.txt) and one generated shader header. The [input digests](bundle/bundle.sha) include the order. The consolidated patch replaces the whole series on the cited base. Applying both would duplicate changes. To form the final diff I removed a trailing blank line from the inherited `quotient_nir.hpp` input. The [first build](deliver1.log) and the [strict application and rebuild](deliver2.log) produced identical drivers. The warning in the latter log is from reassembling the original input series. The delivered patch passed strict whitespace validation.

| ARM64 artifact | SHA-256 | Use |
|---|---|---|
| `joint2/pairgl.so` | `d1e0c0b18b18806c688c3427afffa92014b9aab9e871244c522c3890b126fe3f` | GL 4.0 core, ES 3.2, new desktop multisample queries |
| `joint2/pairvk.so` | `5f3ef4e12b2222fb3093d8e5d6bb1e0f4b4d920a4031f8e0ae7d5206200b664f` | Combined V3DV build including the modified shader compiler |
| `vk2/fixed.so` | `bd0e706ddfe847efadd8616368dae0100c48ac3a272640e2eac58e2002d4be83` | Standalone Vulkan change against the previously tested Vulkan baseline. This is the only build submitted for the short Pi Vulkan review. |

The combined driver cannot inherit any Vulkan CTS result. Its two [command buffer and transfer object hashes](joint2/pairvk.sha) match the [isolated variant](vk2/fixed.sha). Its full library hash differs. [All 24,960 checks](joint2/pairvk.out) passed and [27 objects linked](joint2/pairvk.load). Full GPU execution and performance are unverified.

## Verification material

- [New GL capability condition](build/queries.patch), [GL test](build/query.cpp), [first build](first.cmd), [reference](ref1.cmd), [command trace](first/changed.out), [private combined build](joint2.cmd) and [reversal](joint2.log).
- [Uniform instrumentation](watch/observer.patch) was removed before the final build. [First](joint2/one.bind) and [second](joint2/two.bind) observations match. [The independent reader](verify/check.cpp) checked 96 vertex sample-count bindings, 96 vertex widths, 96 fragment image widths and the complete software output, then [rejected 2,970 alterations](verify/pass.log). Both texture sample requests allocated four. This cannot establish mixed 1× and 4× pixel behavior.
- [Vulkan standalone correction](vk/0011-v3dv-push-constant-extent.patch), [test source](vk/ranges.cpp), [rebuild record](vk2.cmd), [earlier public-command control](../mesa-match/submit40-1217/RESULT.md) and [two-client hardware candidate](../mesa-match/roles40-1217/REVIEW.md). The 256-byte array is the internal recording capacity. The public probe uses a 128-byte layout.
- The [operator's component review](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/partial-clear40-roles-02/REVIEW.md) requires both GPU client identities, verified driver mappings, maximum cooling, exact case output and an independent return. The [archived provider comparison](roles-map.log) covers all 27 expected names and hashes. Every provider still needs verification on the actual boot.
- Retained stops include the [first range prediction](vk1.log), [missing include in the first instrumented client](joint1/client.link) and [first attempt with a ten-or-forty draw guard](guard1.log). The corrected drawing guard is compiled specifically for 72 draws. The [source assembly](deliver2.cmd) contains no instrumentation or test executable.


## Evidence checks

All [447 selected M5 artifacts](m5-artifacts.sha) were rehashed successfully on the builder. The [280 corresponding local files](m5-local.sha) match by path and SHA-256. The first comparison used the local output name `verify/result.log`. It matched the M5 reader's actual output `verify/pass.log`, while a file captured during the initial source transfer under the name `verify/result.log` on the M5 was empty. The first mismatch is retained in [the initial cross-check](initial-crosscheck.log). The corrected comparison uses the actual output on each machine.

[Focused hardware test scope](FOCUSED.md) includes the proposed client identity, observer requirements and the distinction between software reference, driver command recording and hardware execution.
