# Node.js for the JS checks of compilation_utils/quick_check.sh (the same binary in both Dockerfiles).
ARG NODE_VERSION=22
FROM node:${NODE_VERSION}-bookworm-slim AS node

FROM debian:12-slim AS build

# update and install in one layer: a cached, outdated package list would make the install fail (404)
RUN apt-get update && apt-get install -y curl git g++ python3 python3-pip python3-serial
COPY --from=node /usr/local/bin/node /usr/local/bin/node
RUN node --version
RUN curl -fsSL https://raw.githubusercontent.com/arduino/arduino-cli/master/install.sh | sh

RUN arduino-cli config init
RUN arduino-cli config set network.connection_timeout 0
RUN arduino-cli config add board_manager.additional_urls https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
RUN arduino-cli core update-index
RUN arduino-cli board listall
RUN arduino-cli core install esp32:esp32

RUN mkdir -p /app
COPY compilation_utils /app/compilation_utils
COPY doc /app/doc
COPY resources /app/resources
COPY main /app/main
COPY License.txt /app/License.txt
WORKDIR /app
# The same checks as in Idf.Dockerfile; any error fails the build.
# It also generates main/src/resources.{h,cpp} used by the build below.
RUN bash compilation_utils/quick_check.sh --strict
RUN python3 compilation_utils/show_version.py > version.txt
RUN mkdir -p /tmp/app-build
WORKDIR /app/main
RUN arduino-cli compile -b esp32:esp32:esp32c3:CDCOnBoot=cdc,PartitionScheme=min_spiffs --warnings all --build-property compiler.optimization_flags=-Os --build-property upload.maximum_size=1966080 --build-property compiler.cpp.extra_flags="-DHTTPS_LOGLEVEL=0 -MMD -felide-constructors -c" --output-dir /tmp/app-build ./main.ino 2>&1

RUN mkdir -p /var/www/build
RUN cp /tmp/app-build/main* /var/www/build/
RUN cp -r /app/doc /var/www/doc
RUN cp /app/License.txt /var/www/doc/license.txt
RUN cp /app/License.txt /var/www/build/license.txt
RUN cp /app/compilation_utils/index.html /var/www/index.html
RUN cp /app/resources/favicon.svg /var/www/favicon.svg

WORKDIR /var/www/build
RUN find -type f -not -name "*.md5" -and -not -name "*.size" -exec bash -c "md5sum {} | head -c 32 > {}.md5" \;
RUN find -type f -not -name "*.md5" -and -not -name "*.size" -exec bash -c "du {} | grep -oP '^[0-9]*' > {}.size" \;
RUN for f in main.ino.*; do mv -- "$f" "iot-led-driver.${f#main.ino.}"; done || echo skip
RUN date > /var/www/build/timestamp.txt
RUN cp -r /app/resources/version.json /var/www/build/version.json

# Only the build results, for "docker build --target binaries --output type=local,dest=<dir>"
# (used by compile_with_docker.sh to copy the binary without starting a container).
FROM scratch AS binaries
COPY --from=build /var/www/build/ /

# Default target: a web server with the build results ("docker run -p 8000:8000 <image>").
FROM build AS server
EXPOSE 8000
CMD ["python3", "-m", "http.server", "--directory", "/var/www"]
