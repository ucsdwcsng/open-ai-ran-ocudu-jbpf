# Build environment for the gNB and the E3Controller on this bench, without installing -dev packages on the host.
# It holds only the toolchain and the libraries; the sources and the host's UHD 4.10 (/usr/local) are mounted at
# run time by bringup/build_gnb.sh, so the binaries are built against the UHD that matches the X410.
#   docker build -t e3-edgeric-builder -f bringup/docker/builder.Dockerfile bringup/docker
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      git ca-certificates cmake ninja-build make clang lld patch pkg-config build-essential \
      libsctp-dev libyaml-cpp-dev libmbedtls-dev libfftw3-dev libgtest-dev libzmq3-dev \
      libboost-all-dev libusb-1.0-0-dev libelf-dev libpcap-dev python3 libpython3.12-dev libudev-dev libexpat1-dev libcap-dev zlib1g-dev \
      nlohmann-json3-dev autoconf automake libtool m4 bison flex file sudo \
    && rm -rf /var/lib/apt/lists/*
# asn1c for libe3's E3AP grammar: the mouse07410 fork at the commit libe3 0.4.0 pins (libe3/build_libe3,
# install_asn1c_from_source), built the same way. The E3Controller's build.sh finds it in /opt/asn1c/bin.
RUN git clone https://github.com/mouse07410/asn1c /tmp/asn1c && cd /tmp/asn1c \
    && git checkout 940dd5fa9f3917913fd487b13dfddfacd0ded06e && autoreconf -iv \
    && CFLAGS="-O2 -fno-strict-aliasing" ./configure --prefix /opt/asn1c/ && make -j"$(nproc)" && make install \
    && rm -rf /tmp/asn1c
ENV LD_LIBRARY_PATH=/usr/local/lib
