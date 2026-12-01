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

`patches:apply` applies the patches as commits on a detached HEAD in `source`. To change a patch, change those commits and run `mise run patches:export`.

## Updating Flutter

```sh
git -C source fetch --tags
git -C source checkout <version>
mise run patches:apply
```

If a patch doesn't apply, fix the conflict in `source` and run `git -C source am --continue`. Then run `mise run patches:export`, build and test it, and commit `source` and `patches`.

## Releases

Run the FUTO Release workflow with the version `<flutter version>-futo.<n>`, e.g. `3.50.1-futo.1`. It builds the GTK and embedder engines for x64 and arm64 and publishes them on a GitHub release.
