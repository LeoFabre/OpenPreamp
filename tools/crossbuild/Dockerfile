# tools/crossbuild/Dockerfile — aarch64 cross-build + qemu-run image for native-preamp.
# Reproducible: the base image, the clang toolchain, the arm64 cross libs, and the Bela sysroot
# overlay are all pinned (see sysroot.lock / build-image.sh).
#
# Toolchain: clang-15 (matches the device's clang 15.0.6) + lld, used as a cross-compiler via
# --target=aarch64-linux-gnu. The arm64 libc/libstdc++ come from the *-arm64-cross packages
# (sysroot at /usr/aarch64-linux-gnu). The Bela-specific overlay (includes + prebuilt core objects
# + evl/seasocks) is unpacked at /opt/bela-sysroot and referenced via explicit -I/-L in bela-flags.mk.
ARG BASE_IMAGE=debian:bookworm-slim
FROM ${BASE_IMAGE}

RUN apt-get update && apt-get install -y --no-install-recommends \
      clang-15 lld-15 \
      libc6-dev-arm64-cross libstdc++-12-dev-arm64-cross \
      qemu-user-static \
      curl ca-certificates zstd make xz-utils \
    && rm -rf /var/lib/apt/lists/* \
    && ln -sf /usr/bin/clang-15 /usr/local/bin/clang \
    && ln -sf /usr/bin/clang++-15 /usr/local/bin/clang++ \
    && ln -sf /usr/bin/ld.lld-15 /usr/local/bin/ld.lld

# Bela sysroot overlay. build-image.sh is responsible for OBTAINING the tarball (either the freshly
# extracted one in --local mode, or the pinned Release asset downloaded + sha256-verified on the host
# via gh in remote mode) and passing its path as SYSROOT_LOCAL. The image itself just COPYs it —
# no network, no token ever inside the image.
ARG SYSROOT_LOCAL
COPY ${SYSROOT_LOCAL} /tmp/sysroot.tar.zst
RUN mkdir -p /opt/bela-sysroot && \
    tar --zstd -xf /tmp/sysroot.tar.zst -C /opt/bela-sysroot && \
    rm /tmp/sysroot.tar.zst && \
    test -d /opt/bela-sysroot/root/Bela/include && \
    test -n "$(ls /opt/bela-sysroot/root/Bela/build/core/*.o 2>/dev/null)" && \
    echo "SYSROOT OK"

ENV BELA_SYSROOT=/opt/bela-sysroot
ENV CROSS_SYSROOT=/usr/aarch64-linux-gnu
WORKDIR /work
