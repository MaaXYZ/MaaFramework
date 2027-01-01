# MuMu ADB discovery regression tests

On Windows, with the project's MaaUtils submodule initialized:

```powershell
cmake -S test/toolkit_mumu -B build-mumu-tests
cmake --build build-mumu-tests --config Release
ctest --test-dir build-mumu-tests -C Release --output-on-failure
```

The test can also be enabled in a full framework build with
`-DBUILD_TOOLKIT_MUMU_TESTING=ON`. For standalone builds, an alternative
MaaUtils source directory may be selected with `-DMAAUTILS_SOURCE_DIR=...`.

The endpoint cases compile the production parser and resolver against the
project's meojson headers. They cover bridged and NAT endpoints, stopped and
missing VM indices, malformed and empty indexed responses, old manager
fallbacks, and ambiguous legacy flat responses.

The process cases run the production bounded-command reader against controlled
child processes (the test executable itself), using real Windows processes and
stdout pipes. They verify complete stdout beyond a pipe buffer, nonzero/failed
launches, timeouts for silent, partial, closed and continuous stdout, inherited
writers, direct-child exit and steady-state handle counts. The test does not
launch MuMuManager or access a real emulator. Timings allow scheduler slack;
the reader is not a hard real-time mechanism.

This standalone test does not build or exercise all of MaaToolkit.
