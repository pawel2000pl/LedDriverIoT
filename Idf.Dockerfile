# ESP-IDF 6.x build of the project (Arduino-ESP32 4.x as an IDF component).
# Pin an exact IDF release so that builds are reproducible.
# To try a newer patch release, change only this line (e.g. v6.1.2) or use release-v6.1.
ARG IDF_VERSION=v6.1.1
# Node.js for the JS checks of compilation_utils/quick_check.sh (the same binary in both Dockerfiles).
ARG NODE_VERSION=22
FROM node:${NODE_VERSION}-bookworm-slim AS node

FROM espressif/idf:${IDF_VERSION} AS build

COPY --from=node /usr/local/bin/node /usr/local/bin/node
RUN node --version

WORKDIR /app

COPY CMakeLists.txt /app/CMakeLists.txt
COPY partitions.csv /app/partitions.csv
COPY sdkconfig /app/sdkconfig
COPY compilation_utils /app/compilation_utils
COPY doc /app/doc
COPY resources /app/resources
COPY main /app/main
COPY License.txt /app/License.txt

# The same checks as in Arduino.Dockerfile; any error fails the build.
# It also generates main/src/resources.{h,cpp} used by the build below.
RUN bash compilation_utils/quick_check.sh --strict
RUN python3 compilation_utils/show_version.py > version.txt

# Print the exact toolchain/IDF versions into logs.txt, then build.
RUN bash -c 'source "$IDF_PATH/export.sh" > /dev/null && idf.py --version && idf.py build'

RUN mkdir -p /var/www/build
RUN cp /app/build/iot-led-driver* /var/www/build/
RUN cp /app/dependencies.lock /var/www/build/dependencies.lock
RUN cp -r /app/doc /var/www/doc
RUN cp /app/License.txt /var/www/doc/license.txt
RUN cp /app/License.txt /var/www/build/license.txt
RUN cp /app/compilation_utils/index.html /var/www/index.html
RUN cp /app/resources/favicon.svg /var/www/favicon.svg

WORKDIR /var/www/build
RUN find -type f -not -name "*.md5" -and -not -name "*.size" -exec bash -c "md5sum {} | head -c 32 > {}.md5" \;
RUN find -type f -not -name "*.md5" -and -not -name "*.size" -exec bash -c "du {} | grep -oP '^[0-9]*' > {}.size" \;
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
