# Cross-compiling Linux and Windows

Install Docker and prepare the verified dependency prefix described in
[deps/README.md](deps/README.md). The build uses a Linux/amd64 image with
GCC, MinGW and the tools listed in `Dockerfile.win-lin`.

For qualified replay, obtain the archived reference image from the
contributor and run `docker load -i /path/to/qualified-image.tar`. Select
the exact image ID documented in [deps/REBUILD.md](deps/REBUILD.md) using
`LINUX_BUILD_IMAGE`. Building a replacement image from the Dockerfile
requires the matching historical package repository; an alternative image
does not imply byte-identical or qualified toolchain replay.

```sh
export BPB_DEPS_ROOT="$PWD/.bpb-deps"
export LINUX_BUILD_IMAGE=sha256:75864ad8e87647a428ad15ad9d4727ff985882af5a4667f5b15038952c6f7b84
./build_xpl.sh -f
```

The example above is for macOS: `-f` builds all three platforms. On Linux the
script ignores `-f` and builds the Linux and Windows plugins directly using
the host compilers. To select a different compatible Docker image on macOS,
set `LINUX_BUILD_IMAGE` (default: `bpb-cross`). See
[deps/REBUILD.md](deps/REBUILD.md) for the qualified reference toolchain.
The source checkout and independent dependency prefix are mounted separately;
no libacfutils checkout is needed.

