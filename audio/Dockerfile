FROM qtbuilder:latest

USER root
RUN apt-get update \
    && apt-get install -y --no-install-recommends dbus-daemon libsdbus-c++-dev libgstreamer1.0-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY services/common /src/services/common
COPY services/audio /src/services/audio
RUN cmake -S /src/services/audio -B /build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build --parallel

CMD ["ctest", "--test-dir", "/build", "--output-on-failure"]
