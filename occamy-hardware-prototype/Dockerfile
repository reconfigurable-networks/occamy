# Open-source toolchain for the Occamy hardware prototype. Quartus 17.0, Questa and the Questa
# license are mounted from the host (see README).
FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates wget curl git make build-essential gcc-9 g++-9 \
        python2 python3 python3-matplotlib python3-numpy \
        libxft2 libxext6 libncurses5 libtinfo5 tcl util-linux lsb-release nano gdb \
    && rm -rf /var/lib/apt/lists/*

RUN update-alternatives --install /usr/bin/gcc gcc /usr/bin/gcc-9 10 \
    && update-alternatives --install /usr/bin/g++ g++ /usr/bin/g++-9 10 \
    && update-alternatives --install /usr/bin/python python /usr/bin/python2 10

# connectal's scripts run under Python 2 and need ply.
RUN curl -fsSL https://bootstrap.pypa.io/pip/2.7/get-pip.py -o /tmp/get-pip.py \
    && python2 /tmp/get-pip.py \
    && python2 -m pip install ply==3.11 \
    && rm /tmp/get-pip.py

# Bluespec compiler 2023.01 and bsc-contrib.
ADD https://github.com/B-Lang-org/bsc/releases/download/2023.01/bsc-2023.01-ubuntu-22.04.tar.gz /root/
RUN cd /root && tar -xf bsc-2023.01-ubuntu-22.04.tar.gz \
    && mkdir -p /opt/tools/bsc \
    && mv bsc-2023.01-ubuntu-22.04 /opt/tools/bsc/ \
    && ln -s bsc-2023.01-ubuntu-22.04 /opt/tools/bsc/latest \
    && rm bsc-2023.01-ubuntu-22.04.tar.gz
ENV PATH="/opt/tools/bsc/latest/bin:$PATH"
ENV BLUESPECDIR=/opt/tools/bsc/latest/lib

RUN cd /root && git clone https://github.com/B-Lang-org/bsc-contrib \
    && cd bsc-contrib && git checkout aa20533 && make
ENV BSC_CONTRIB_DIR=/root/bsc-contrib/inst/lib

WORKDIR /root/occamy-hardware-prototype
