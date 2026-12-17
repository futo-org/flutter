# FUTO Flutter

Patches for the Linux engine of [Flutter](https://github.com/flutter/flutter), used by FUTO Home, and a workflow that publishes release builds of it.

- `source` is upstream Flutter, pinned to the version the patches are for.
- `patches` are the patches, applied in order.

## Building

```sh
git submodule update --init
mise run patches:apply
mise run engine:sync
mise run engine:build:release
```

`patches:apply` applies the patches as commits on a detached HEAD in `source`. To change a patch, change those commits and run `mise run patches:export`. `source` then shows as modified in git, but only `patches` should be committed. Staging `source`, e.g. with `git add source` or `git commit -a`, pins it to the local commit with the patches applied, which the release workflow rejects.

## Testing

```sh
mise run engine:test:release
mise run engine:test:sanitizers
```

These build and run the Linux embedder unit tests under Xvfb, so `xvfb-run` has to be installed. `engine:test:release` builds them in the release build and `engine:test:sanitizers` builds them unoptimized with the address and undefined behavior sanitizers in `source/engine/src/out/host_debug_unopt_sanitizers`. Arguments are passed to the tests, e.g. `mise run engine:test:release --gtest_filter='FlSubsurfaceTest.*'`.

Leak detection is off, as GTK leaks memory it allocates once and the system libraries are built without frame pointers, so leaks can't be traced back to the code that caused them. Undefined behavior that upstream code has is suppressed in `testing/ubsan_suppressions.txt`. The `function` check is suppressed everywhere, as `g_clear_pointer` calls destroy functions through `GDestroyNotify` with the GLib of the sysroot.

On some systems, such as with at-spi2-core 2.62, `FlViewTest.StateUpdateDoesNotHappenInInit` fails because ATK logs a critical when a view embeds its accessible without an AT-SPI plug ID. For the same reason the tests aren't run with `G_DEBUG=fatal-criticals` like on upstream CI.

## Updating Flutter

```sh
git -C source fetch --tags
git -C source checkout <version>
mise run engine:sync
mise run patches:apply
```

`engine:sync` runs `gclient sync -D` in `source` to update the engine dependencies to the ones the new version uses. If a patch doesn't apply, fix the conflict in `source` and run `git -C source am --continue`. Then run `mise run patches:export`, build and test it, and commit with `git add patches && git commit`. This includes the new Flutter version of `source`, which `patches:apply` has already staged.

## Releases

Run the FUTO Release workflow with the version `<flutter version>-futo.<n>`, e.g. `3.50.1-futo.1`. It builds the GTK and embedder engines for x64 and arm64 and publishes them on a GitHub release.
