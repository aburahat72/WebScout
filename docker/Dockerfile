
FROM ubuntu:26.04

ENV DEBIAN_FRONTEND=noninteractive

# ============================================================
# Development Dependencies
# ============================================================

RUN apt-get update && apt-get install -y \
    build-essential \
    cmake \
    ninja-build \
    gdb \
    git \
    curl \
    wget \
    pkg-config \
    clang \
    clang-format \
    clang-tidy \
    libgtest-dev \
    libcurl4-openssl-dev \
    libxml2-dev \
    libbenchmark-dev \
    python3 \
    tree \
    && rm -rf /var/lib/apt/lists/*

# ============================================================
# Workspace
# ============================================================

WORKDIR /workspace

# ============================================================
# Default Shell
# ============================================================

CMD ["/bin/bash"]
