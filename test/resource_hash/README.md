# resource_hash regression tests

`resource_hash_concurrency_test` polls `MaaResourceGetHash` from four threads while 100 rounds of
`MaaPostImage` / `MaaResourceWait` / `MaaResourceClear` run on another thread. Before the
`hash_mutex_` guard in `source/MaaFramework/Resource/ResourceMgr.cpp` this reported a ThreadSanitizer
race on the cached `std::string` (a reader copying a buffer another thread was reallocating); after
it the run is clean and prints `rounds=100 reads=<n> callbacks=<n> failures=0`.

## Status

This project is **standalone and is not wired into the top-level CMake build or into CI**, matching
the existing `source/MaaUtils/test/iostream` layout. Configure and build it by hand against an
already-built `libMaaFramework.so`; nothing here runs on `git push` or on a pull request.

## Build and run

```bash
cmake -S test/resource_hash -B build-hash-race \
    -DCMAKE_BUILD_TYPE=Debug \
    -DMAAFRAMEWORK_LIBRARY=<path>/bin/libMaaFramework.so
cmake --build build-hash-race
TSAN_OPTIONS=halt_on_error=0:exitcode=66 \
    LD_LIBRARY_PATH=<path>/bin:$LD_LIBRARY_PATH \
    ctest --test-dir build-hash-race --output-on-failure
```

A ThreadSanitizer build of the library is required for the race to be visible; a plain build only
checks that the polling loop and the callbacks still succeed.

The test needs a writable directory of image files; CMake creates `empty-images` next to the
binary and passes it as the argument.
