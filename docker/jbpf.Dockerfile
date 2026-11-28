# Build the jbpf-enabled OCUDU gNB (ocudu-e3 + the UCSD/TAMU hooks) for the open-ai-ran tutorial.
# Leaves OCUDU's own docker/Dockerfile alone. Run ./init_modules.sh first (jbpf submodule) -- see README_JBPF.md.
FROM ubuntu:24.04 AS build
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      git ca-certificates cmake ninja-build make clang lld patch \
      libsctp-dev libyaml-cpp-dev libmbedtls-dev libfftw3-dev \
      libgtest-dev libzmq3-dev pkg-config build-essential \
      libboost-dev libboost-program-options-dev libboost-filesystem-dev \
    && rm -rf /var/lib/apt/lists/*
COPY . /ocudu
WORKDIR /ocudu
# Idempotent: skips the patches that are already applied in the copied tree.
RUN ./apply_jbpf_patches.sh
WORKDIR /ocudu/build
RUN CC=clang CXX=clang++ cmake -GNinja -DCMAKE_BUILD_TYPE=Release \
      -DENABLE_JBPF=ON -DENABLE_ZEROMQ=ON -DENABLE_UHD=OFF -DENABLE_DPDK=OFF -DBUILD_TESTS=OFF ..
# jbpf stages its headers into out/inc as it builds its libraries; build them first, or a parallel build races.
RUN ninja -j"$(nproc)" jbpf_mem_mgmt jbpf_io jbpf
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
# The tutorial's telemetry codelets and xApps use jbpf_time_get_ns() as epoch time.
ENV JBPF_TIME_CLOCK=realtime
CMD ["sleep","infinity"]
