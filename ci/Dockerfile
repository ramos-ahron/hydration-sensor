FROM ubuntu:24.04@sha256:168a88cc61bdd95c8f871e3903d4e0a525e340c2b28a70dadd6d1503ecc7c391

ARG DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates git python3 python3-venv wget xz-utils \
        cmake ninja-build make gperf ccache device-tree-compiler gcc libc6-dev \
        clang libclang-rt-18-dev \
    && rm -rf /var/lib/apt/lists/* \
    && git config --global --add safe.directory '*'

COPY --from=ghcr.io/astral-sh/uv:0.9.7@sha256:ba4857bf2a068e9bc0e64eed8563b065908a4cd6bfb66b531a9c424c8e25e142 /uv /usr/local/bin/uv

ENV HS_SRC=/src \
    HS_NCS=/ncs \
    HS_OUT=/out \
    CCACHE_DIR=/out/ccache

WORKDIR /ncs
