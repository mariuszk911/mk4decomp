# Build image for the AmigaOS/m68k port (TARGET_AMIGA).
#
# amigadev/m68k-amigaos-gcc:latest has the toolchain (GCC 6.5.0b in
# /opt/amiga/bin), the AHI SDK, python3 and lha, but no make. Its Debian
# release is archived, so make comes from Debian bullseye (glibc 2.31,
# older than the image's 2.33) through a build stage.
#
# Build:  tools/docker/amiga/run.sh --build-image
# Use:    tools/docker/amiga/run.sh make amiga-dist TARGET=amiga
#
# CI caches this image on ghcr.io under a hash of this file. A changed
# upstream :latest does not change the hash: edit this file to rebuild.
FROM debian:bullseye-slim AS make
RUN apt-get update \
 && apt-get install -y --no-install-recommends make \
 && rm -rf /var/lib/apt/lists/*

FROM amigadev/m68k-amigaos-gcc:latest
COPY --from=make /usr/bin/make /usr/bin/make
RUN make --version | head -1
ENV HOME=/tmp
WORKDIR /work
