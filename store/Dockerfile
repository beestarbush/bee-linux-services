FROM qtbuilder:latest

USER root
RUN apt-get update \
    && apt-get install -y --no-install-recommends dbus-daemon libsdbus-c++-dev libsqlite3-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY services/common /src/services/common
COPY services/store /src/services/store
RUN cmake -S /src/services/store -B /build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build --parallel

CMD ["ctest", "--test-dir", "/build", "--output-on-failure"]
