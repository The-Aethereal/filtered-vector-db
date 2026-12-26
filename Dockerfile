# Builds the engine and a small demo. Needs only Docker:
#   docker build -t vecdb . && docker run --rm vecdb          # one-minute demo on generated data
#   docker run --rm -it -v "$PWD/mydb:/data" vecdb bash       # the tools: vecdb, paper_search, ...
FROM ubuntu:24.04 AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates cmake g++ git ninja-build python3 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN cmake --preset release -DVECDB_BUILD_TESTS=OFF -DVECDB_BUILD_BENCH=OFF && cmake --build --preset release \
 && bash tests/cli/cli_smoke.sh build/release/vecdb build/release/paper_search \
 && VECDB_LIB=build/release/libvecdb_c.so python3 python/test_vecdb.py \
 && strip build/release/vecdb build/release/paper_search build/release/crash_harness build/release/libvecdb_c.so

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends python3 && rm -rf /var/lib/apt/lists/* \
 && useradd --create-home vecdb && install -d -o vecdb /data
COPY --from=build /src/build/release/vecdb /src/build/release/paper_search /src/build/release/crash_harness /usr/local/bin/
COPY --from=build /src/build/release/libvecdb_c.so /usr/local/lib/
COPY python/vecdb.py /usr/lib/python3/dist-packages/
COPY scripts/docker_demo.sh /usr/local/bin/vecdb-demo
ENV VECDB_LIB=/usr/local/lib/libvecdb_c.so
USER vecdb
WORKDIR /data
CMD ["bash", "/usr/local/bin/vecdb-demo"]
