FROM ubuntu:24.04 AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential ca-certificates cmake git libcurl4-openssl-dev libspdlog-dev libssl-dev \
    && rm -rf /var/lib/apt/lists/*

RUN git clone --depth 1 --branch v0.5.1 https://github.com/troldal/OpenXLSX.git /deps/OpenXLSX \
    && test "$(git -C /deps/OpenXLSX rev-parse HEAD)" = 2eb596ac69d5ef8c1a1be1de8ee481b5ce39baea \
    && git init /deps/cpp-microservice-scaffold \
    && git -C /deps/cpp-microservice-scaffold fetch --depth 1 \
         https://gitee.com/bitedu-cpp-team/cpp-microservice-scaffold.git 693e7e10ae5923d0605ad8fe39c78676d6d46a04 \
    && git -C /deps/cpp-microservice-scaffold checkout --detach FETCH_HEAD

WORKDIR /source
COPY CMakeLists.txt ./
COPY source/ source/
COPY build/www/ build/www/
RUN cmake -S . -B /app -DCHAT2EXCEL_LIB_SOURCE=/deps -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    && cmake --build /app --target chat2excel_server --parallel 2

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates libcurl4t64 libspdlog1.12 libssl3t64 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY --from=build /app/chat2excel_server /app/chat2excel_server
COPY --from=build /app/www /app/www
ENV CHAT2EXCEL_HOST=0.0.0.0 CHAT2EXCEL_WEB_DIR=/app/www
USER 65534:65534
EXPOSE 10000
CMD ["/app/chat2excel_server"]
