FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates git python3 python3-venv wget xz-utils \
        cmake ninja-build make gperf ccache device-tree-compiler gcc libc6-dev \
        clang libclang-rt-18-dev \
    && rm -rf /var/lib/apt/lists/* \
    && git config --global --add safe.directory '*'

ENV HS_SRC=/src \
    HS_NCS=/ncs \
    HS_OUT=/out \
    CCACHE_DIR=/out/ccache

WORKDIR /ncs
