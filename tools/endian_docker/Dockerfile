# Little-endian host and 32-bit big-endian PowerPC (Wii word size) check image.
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential libasan8 libubsan1 gcc-powerpc-linux-gnu libc6-dev-powerpc-cross \
        binutils-powerpc-linux-gnu qemu-user cmake make pkg-config git curl xz-utils patch \
        xxd glslc python3 ca-certificates \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
