# Build the jbpf-enabled OCUDU gNB (this repo). Off-by-default; -DENABLE_JBPF=on turns it on.
FROM ubuntu:24.04 AS build
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      git ca-certificates cmake ninja-build make clang lld \
      libsctp-dev libyaml-cpp-dev libmbedtls-dev libfftw3-dev \
      libgtest-dev libzmq3-dev pkg-config build-essential \
      libboost-dev libboost-program-options-dev libboost-filesystem-dev \
    && rm -rf /var/lib/apt/lists/*
COPY . /ocudu
WORKDIR /ocudu/build
RUN CC=clang CXX=clang++ cmake -GNinja -DCMAKE_BUILD_TYPE=Release \
      -DENABLE_JBPF=on -DINITIALIZE_SUBMODULES=OFF -DENABLE_ZEROMQ=ON \
      -DENABLE_UHD=OFF -DENABLE_DPDK=OFF -DBUILD_TESTS=OFF ..
# jbpf 3p deps are ExternalProjects (IMPORTED .a) — build them first so Ninja sees them on disk.
RUN ninja -j"$(nproc)" ubpf jbpf-mimalloc jbpf_libck
RUN ninja -j"$(nproc)" gnb
RUN ls -la /ocudu/build/apps/gnb/gnb

FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      libsctp1 libyaml-cpp0.8 libmbedtls14t64 libmbedcrypto7t64 libmbedx509-1t64 \
      libfftw3-single3 libfftw3-double3 libatomic1 libzmq5 \
      libboost-program-options1.83.0 libboost-filesystem1.83.0 \
      iproute2 iputils-ping iperf3 net-tools \
    && rm -rf /var/lib/apt/lists/*
COPY --from=build /ocudu/build/apps/gnb/gnb /usr/local/bin/gnb
CMD ["sleep","infinity"]
