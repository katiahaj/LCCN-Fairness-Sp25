FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive

# Install system dependencies (cached layer)
RUN apt-get update && \
    apt-get install -y --no-install-recommends \
      ca-certificates \
      curl \
      bzip2 \
      build-essential \
      python3 \
      python3-dev \
      python3-pip \
      cmake \
      pkg-config \
      nlohmann-json3-dev \
      libboost-all-dev && \
    rm -rf /var/lib/apt/lists/*

# Install uv (cached layer)
RUN curl -LsSf https://astral.sh/uv/install.sh | sh
ENV PATH="/root/.local/bin:$PATH"

# Install cppyy (cached layer, needed for ns-3 Python bindings)
RUN pip3 install cppyy

# Download and build ns-3 (expensive, cached layer)
ARG NS3_VERSION=3.45
RUN curl -fsSL https://www.nsnam.org/releases/ns-allinone-${NS3_VERSION}.tar.bz2 \
     -o /tmp/ns-allinone-${NS3_VERSION}.tar.bz2 && \
    tar xjf /tmp/ns-allinone-${NS3_VERSION}.tar.bz2 -C /opt && \
    rm /tmp/ns-allinone-${NS3_VERSION}.tar.bz2

WORKDIR /opt/ns-allinone-${NS3_VERSION}/ns-${NS3_VERSION}
RUN ./ns3 configure --enable-examples --enable-tests --enable-python-bindings && \
    ./ns3 build

ENV NS3_ROOT=/opt/ns-allinone-${NS3_VERSION}/ns-${NS3_VERSION}
ENV PATH="${NS3_ROOT}:$PATH"

# Install Python dependencies with uv (cached layer)
RUN uv pip install --system pandas matplotlib seaborn numpy

WORKDIR ${NS3_ROOT}
CMD ["bash"]
