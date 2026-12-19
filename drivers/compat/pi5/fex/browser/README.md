# Pi browser graphics comparisons

The player reached its menu, but the embedded browser reported three GPU
helper exits with status 139 in each of the two December 15 comparisons.
The cause remains unresolved. All sources here are diagnostic. The default
launchers, graphics settings and installed libraries are unchanged.

## Isolate the graphics layers

* matched.cpp compares the GLX pbuffer and an independent RGBA8 framebuffer
  on native ARM64 and through FEX. Both reproduced GL error 1282 on the
  original surface under matching display settings. inspect.cpp adds the
  native viewport, scissor, X geometry and DRI3 export checks. The
  [Xwayland experiment](../../xwayland/README.md) corrected that readback.
* order.cpp and guest-order.cpp request ordinary desktop GL and GLES
  profiles in sequence. The guest client omits the native XCB export query.
  The private Xwayland and paired [FEX thunks](../README.md) supported the
  GLES 3.1 pbuffer and framebuffer draws on V3D.
* visual.cpp requests the root visual and uses matched ANGLE libraries.
  Desktop EGL initialization returned 12289. The explicit GLES control
  rendered the green clear and magenta shader test. The first observer
  missed mappings. A later run verified both library mappings. The
  [driver](../../../../../mesa/command/tests/v3d/README.md) was the
  Expat-compatible stock rebuild. share.cpp covers context groups and
  worker handoff in an offline reference environment only.

## Compare the application runs

The first menu trial used installed Gallium b41f692d. All three helpers
mapped ANGLE and V3D. Each had seven samples with zero reported engine
counters while the main game rendered. These observations cannot account
for the time between samples. With the c965dfd5 rebuild the same three
exits recurred. An outside observer followed an absolute symlink into
its own filesystem and stopped. Only the server, game and one helper
were confirmed on that build. Retain the failed observation.

The [Rust review programs](review) take historical text as data. Compile
each with rustc --edition 2021. compare checks the two workload lines and
driver checksums between the two launch plans. canonical proposes a
single corrected observer path while retaining checks inside the namespace.
It does not run the plan or retroactively validate the failed trial.
lifetimes joins the retained first-run process samples and events.
warnings runs its own controls without arguments or reads a scoped index
file. All three failure intervals contained 134 lookup warnings. The third
interval had an intervening line. These counts do not identify a caller.

Build diagnostics.cpp and sequence.cpp separately with C++17. Feed each
only an already scoped text stream. The first emits recognized numeric
fields. The second compares the ordered names from lookups.inc. Both
successful standalone controls matched the sequence. Missing names alone
cannot locate the failure.

catalog.cpp needs libxml2, [gl.xml](https://github.com/KhronosGroup/OpenGL-Registry/blob/main/xml/gl.xml)
(SHA-256 b9ca2cfa5c676e901c20d34af3407f1687cde0f1336a5ff7a8974d04c7494ad3),
the matching FEX thunkgen_guest_libGL.inl and a file of unique warning
names. Supply those three files in order. The recorded run classified
123 names against 3,301 registry commands and 3,102 invokers. Matching
declarations do not justify symbol substitution.
