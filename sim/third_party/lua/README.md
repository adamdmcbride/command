# Lua for the native simulation (`sim/third_party/lua`)

Recoil's own Lua, vendored as source so that BAR's synced Lua (its gadgets and
Lua unit scripts) runs on the same virtual machine it runs on in the engine.
Built as the static library `barsim_luavm`; the host that uses it is `sim/lua`.

## Origin

Copied unchanged (but for `BARSIM_NO_LUA_LOCK` in `luaconf.h`: no call per API
function for a lock nobody needs) from the Recoil source tree the oracle engine was built from
(`.codex/recoil-clean/2026.06.08-rehydrated`, engine version 2026.06.08):

| Here | From | What |
| --- | --- | --- |
| `src/`, `include/lua.h`, `lualib.h`, `lauxlib.h`, `luaconf.h`, `LuaUser.h`, `lua_privileges.h` | `rts/lib/lua/src`, `rts/lib/lua/include` | Lua 5.1.4 with Recoil's changes (listed in `README_SPRING`: `lua_Number` is `float`, math through streflop, sync-safe `tostring`, no bytecode loading, NaN/Inf argument checks, hashed strings) |
| `COPYRIGHT`, `HISTORY`, `README`, `README_SPRING`, `patch-lua-5.1.4-2.diff` | `rts/lib/lua/` | Lua's licence (MIT) and Recoil's notes |
| `streflop_libm/flt-32/*.cpp`, `streflop_libm/LGPL.txt` | `rts/lib/streflop/libm/flt-32`, `rts/lib/streflop/LGPL.txt` | The single-precision libm routines Lua's math reaches (glibc 2.4 / fdlibm as streflop imports them; Sun's notice in each file, LGPL for streflop's changes). 34 of streflop's 66 files: `sin cos tan asin acos atan atan2 sinh cosh tanh exp log log10 pow fmod floor ceil frexp ldexp hypot erf` and what they call |

Lua itself is under the MIT licence (`COPYRIGHT`); Recoil's changes are GPL v2
or later; the libm files carry Sun's permissive notice and streflop's LGPL.
All of it is compatible with the simulation's GPL v2 or later.

## What is new here

| File | What it is |
| --- | --- |
| `CMakeLists.txt` | Builds `barsim_luavm` with the simulation's strict IEEE flags (`-ffp-contract=off -fno-fast-math`) and Recoil's `REPORT_LUANAN` |
| `shim/streflop_cond.h`, `shim/System/*.h` | Stand-ins for the engine headers the Lua sources include: the `math::` names bound to the libm files above, `likely`/`unlikely`, a clock that always reads 0 (`os.clock` is not in a synced state anyway) |
| `streflop_libm/math_private.h`, `libm_math.h`, `streflop_libm_bridge.h` | Bridge for the libm files: streflop's SSE/NEON configuration, where `Simple` is plain `float` |
| `barsim/LuaUser.cpp` | Replaces `rts/lib/lua/include/LuaUser.cpp` (which is tied to the engine): the allocator (the C allocator), no locking, and Recoil's `spring_lua_ftoa` / `spring_lua_format` copied line for line (number printing is synced: gadgets build keys and messages from numbers) |

Left out: `LuaInclude.h` and the original `LuaUser.cpp` (engine dependencies).
`liolib`, `loslib`, `loadlib` and `ldblib` are compiled but a synced state never
opens them (`CSyncedLuaHandle::Init` opens base, math, table and string only).

## Numbers

Recoil builds its Lua with streflop in SSE mode on x86-64 and NEON mode on
arm64. In both, `lua_Number` is an IEEE single and `+ - * /` are the
processor's; `%` and `^` are `a - floor(a/b)*b` and streflop's `pow`;
`math.sqrt` is the processor's square root (`_mm_sqrt_ss`), everything else in
`math.*` is the libm above. The same sources compiled with the same flags give
the same bits, and that is tested: `sim/tests/lua_numerics_command_engine.tsv` holds
8,442 expressions (arithmetic on awkward operands, every `math.*` function over
a range of arguments, `tostring`, `string.format`, `tonumber`) evaluated by
real Recoil (`sim/lua/oracle/run_lua_oracle.py numerics`), and
`barsim_lua_tests` requires the native VM to give the same float bits and the
same strings. 8,429 are equal.

The other 13 are one value, 2^31, printed (`tostring`, `..`, `%f`, `%s`, ...):
Recoil's `spring_lua_ftoa` begins with `int x = f`, which is out of range for
2^31. The recording engine is an arm64 build, where the conversion saturates
and the number prints as `2147483647`; on x86-64, where BAR is played, it does
not and prints `2147483648`. The native VM guards the conversion and prints
`2147483648` on every machine.

Functions whose result could still differ from Recoil's:

- Printing a number goes through the C library in three places, as it does in
  Recoil (`std::pow(10.0f, n)`, `std::log10`, `std::modf` in `spring_lua_ftoa`).
  Recoil's own result therefore depends on the platform's libm for numbers
  printed in scientific notation or below 1; the 8,442 recorded cases agree on
  this machine.
- `string.format` with `%g`, `%e`, `%d`, `%x` on non-integers goes to the C
  library's `sprintf`, as in Recoil.
- Denormals: streflop can be built to flush them to zero
  (`STREFLOP_NO_DENORMALS`); Recoil's build leaves that off and so does this
  one. Checked for `1e-45` and `1e-46` in the table.

## Synced safety

As in Recoil (`CSyncedLuaHandle::Init`, done by the host in `sim/lua/src/host.cpp`):
no `io`, `os`, `debug`, `package`; no `dofile`, `loadfile`, `loadlib`, `require`,
`rawequal`, `rawget`, `rawset`, `newproxy`, `gcinfo`, `collectgarbage`;
`loadstring` refuses bytecode; `math.random` and `math.randomseed` are the
simulation's synced stream (`Sim::SyncedRandom()`, Recoil's `gsRNG`).

Table iteration order is the VM's own and therefore Recoil's for string, number
and boolean keys (strings hash by content, numbers by value). Keys that are
tables, functions, coroutines or userdata hash by address in this VM, here as
in Recoil, so their order can differ from run to run and from machine to
machine; Recoil warns when synced code iterates such a table
(`CSyncedLuaHandle::SyncedNext`) and BAR's synced code does not rely on it.
`__gc` cannot be reached from synced code (no `newproxy`, no userdata types
with finalisers are given to it), so garbage collection cannot change what a
gadget does; `barsim_lua_tests` runs a match with a full collection before
every frame and requires the same state hash on every frame.

Short cuts (marked BARSIM; every result, error text and iteration order is what it was,
`TestVmShortCuts`): `lvm.cpp` reads a field, a global or a method without a call into
`luaV_gettable` (`fastgettable`: the raw value, or nil when the table has no `__index`, asked
through `fasttm` as `luaV_gettable` asks it) and writes one in place when the key holds a
value that is not nil (`fastsettable`: the slot `luaH_set` would find, `flags` cleared, the
same barrier); CPU-2: churn 200 1.7 % and fight 800 0.4 % fewer instructions a step, Lua's
part 3 %. `lvm.cpp` also steps `next` and `ipairs` loops without a frame (`OP_TFORLOOP`; not when a
call or return hook, an error, the stack's or the nesting's end would show); `ltable.cpp` has
`luaH_clone` (`include/lua_clone.h`: a table copied place by place), `luaH_nextquiet`;
whole numbers print by `std::to_chars`.

For the host's budgets (LIM-1, `sim/lua/src/budget.cpp`): `LUA_MASKBUDGET` (`lua.h`) has
`traceexec` (`lvm.cpp`) call a count hook directly, without the stack room and the
hook-off `luaD_callhook` gives it, so a hook that only counts allocates nothing and the
heap is the same with it as without; and `lua_setallocfailf` (`lmem.cpp`) names a
function told which thread asked when the allocator refuses a block, before LUA_ERRMEM.

Changed here: `lstrlib.cpp`, `string.format` with `%d`, `%x` and the like on
numbers outside the integer range: the cast gives what x86-64 gcc gives on every
machine (it is undefined in C++ and differs between arm64 and x86-64).
