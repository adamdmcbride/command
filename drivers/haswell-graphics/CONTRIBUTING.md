# Contributing

A useful report contains a minimal original shader or SPIR-V assembly fixture, expected behavior, observed behavior, compiler and SDK versions, and the smallest command that reproduces the difference.

For a translator change, include a passing example and a closely related case that must still fail. Check both operand orders when applicable. Verify that rejected input stays unchanged. Run the build and tests in the README. For rendering results, include the actual backend, hardware, pixel comparison and number of frames. Label offline validation, GPU rendering and visible desktop presentation separately.

Please keep proprietary libraries, extracted shaders, machine logs, credentials, signing identities, developer paths and prebuilt binaries out of contributions. Link to the original source and identify the applicable license for third-party work. A patch to a dependency belongs with that project's maintainers when it can be isolated and reproduced there.
