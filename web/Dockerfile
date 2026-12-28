# The paper search site, complete: engine, sample papers and language model.
#   docker build -f web/Dockerfile -t vecdb-site . && docker run --rm -p 8000:8000 vecdb-site
FROM ubuntu:24.04 AS engine
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates cmake g++ git ninja-build python3 \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt CMakePresets.json ./
COPY cmake cmake
COPY include include
COPY src src
COPY tools tools
RUN cmake --preset release -DVECDB_BUILD_TESTS=OFF -DVECDB_BUILD_BENCH=OFF \
 && cmake --build --preset release --target vecdb_c && strip build/release/libvecdb_c.so

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates python3 python3-venv \
 && rm -rf /var/lib/apt/lists/* && useradd --create-home --uid 10001 site
WORKDIR /app
COPY web/requirements.txt web/requirements.txt
RUN python3 -m venv /venv && /venv/bin/pip install -q --no-cache-dir -r web/requirements.txt
COPY --from=engine /src/build/release/libvecdb_c.so /usr/local/lib/
COPY python/vecdb.py python/
COPY web web
ENV VECDB_LIB=/usr/local/lib/libvecdb_c.so PYTHONUNBUFFERED=1 VECDB_WEB_STATE=/state PORT=8000
# WITH_MODEL=0 leaves the model out: free text is then matched by words. A model that is already in web/var/model
# (python -m web.embed) is used instead of downloading it again.
ARG WITH_MODEL=1
RUN if [ "$WITH_MODEL" = 1 ]; then /venv/bin/python -m web.embed; else rm -rf web/var/model; fi
RUN /venv/bin/python -m web.build --out web/var/sample && install -d -o site /state && chown -R site web/var
USER site
VOLUME /state
EXPOSE 8000
HEALTHCHECK --interval=30s --timeout=5s --start-period=20s \
  CMD ["/venv/bin/python", "-c", "import os,urllib.request as u; u.urlopen('http://127.0.0.1:'+os.environ['PORT']+'/healthz', timeout=4)"]
CMD ["/venv/bin/python", "-m", "web.app", "--host", "0.0.0.0"]
