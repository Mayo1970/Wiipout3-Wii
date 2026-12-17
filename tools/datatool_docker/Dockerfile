# PC data tool image: extracts the disc into assets/ for the Wii build.
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake make pkg-config git curl patch ca-certificates libflac-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
