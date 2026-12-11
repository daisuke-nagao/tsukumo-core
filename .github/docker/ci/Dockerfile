# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# Build and test tools for the host and RV32 jobs of Kernel CI.
FROM ubuntu:26.04

LABEL org.opencontainers.image.source=https://github.com/daisuke-nagao/tsukumo-core

RUN apt-get update \
    && DEBIAN_FRONTEND=noninteractive apt-get install --yes \
        ca-certificates \
        clang-21 \
        cmake \
        git \
        libclang-rt-21-dev \
        lld-21 \
        llvm-21 \
        ninja-build \
        python3 \
        qemu-system-riscv \
    && rm -rf /var/lib/apt/lists/*

ENV PATH=/usr/lib/llvm-21/bin:$PATH
