#!/bin/bash
# Builds the firmware in Docker (BuildKit) and copies iot-led-driver.bin to the project directory.
# Requirements: see Readme.md (How to use a docker container).

if [ "$1" == 'ARDUINO' ];
then
    CONTAINER_NAME='led_driver_arduino'
    DOCKER_FILENAME='Arduino.Dockerfile'
    BIN_FILENAME='main.ino.bin'
elif [ "$1" == 'IDF' ] || [ "$1" == '' ];
then
    CONTAINER_NAME='led_driver_idf'
    DOCKER_FILENAME='Idf.Dockerfile'
    BIN_FILENAME='iot-led-driver.bin'
elif [ "$1" == 'ALL' ];
then
    bash compile_with_docker.sh ARDUINO || exit 1
    bash compile_with_docker.sh IDF || exit 1
    exit 0
else
    echo "Incorrect arguments"
    echo "Usage:"
    echo " * ./compile_with_docker.sh"
    echo " * ./compile_with_docker.sh IDF"
    echo " * ./compile_with_docker.sh ARDUINO"
    echo " * ./compile_with_docker.sh ALL"
    exit 1
fi

if ! docker buildx version > /dev/null 2>&1;
then
    echo "The docker buildx component (BuildKit) is missing or docker is not accessible."
    echo "See the requirements in Readme.md (How to use a docker container)."
    exit 1
fi

if [ -e 'logs.txt' ];
then
    mv -f logs.txt logs.old
fi

# The image with the web server (the default target), the same as "docker build" in the Readme.
docker build --progress=plain --load -t $CONTAINER_NAME -f $DOCKER_FILENAME . 2>&1 | tee logs.txt
ERROR=${PIPESTATUS[0]}
if [ $ERROR -ne 0 ]; then echo "Docker build failed (see logs.txt)"; exit $ERROR; fi

# Copy the build results to the host without starting a container
# (all build steps come from the cache of the build above).
OUTPUT_DIR=`mktemp -d`
docker build --progress=plain --target binaries --output type=local,dest="$OUTPUT_DIR" -f $DOCKER_FILENAME . 2>&1 | tee -a logs.txt
ERROR=${PIPESTATUS[0]}
if [ $ERROR -ne 0 ]; then rm -rf "$OUTPUT_DIR"; echo "Export of the build results failed (see logs.txt)"; exit $ERROR; fi
cp -f "$OUTPUT_DIR/iot-led-driver.bin" $BIN_FILENAME
ERROR=$?
rm -rf "$OUTPUT_DIR"
if [ $ERROR -ne 0 ]; then echo "iot-led-driver.bin not found in the build results"; exit $ERROR; fi

CPP_CODE=`find main -type f \( -name "*.h" -or -name "*.cpp" \) -and -not -name "resources.*" -exec cat {} \; | wc -l`
JS_CODE=`find resources -type f -name "*.js" -exec cat {} \; | wc -l`
HTML_CODE=`find resources -type f -name "*.html" -exec cat {} \; | wc -l`
CSS_CODE=`find resources -type f -name "*.css" -exec cat {} \; | wc -l`
OTHER_CODE=`find resources -type f -name "*.svg" -or -name "*.json" -exec cat {} \; | wc -l`

MAIN_BYTES=`find main -type f -not -name "resources.*" -exec cat {} \; | wc -c`
RESOURCES_BYTES=`find resources -type f -exec cat {} \; | wc -c`
BIN_BYTES=`cat $BIN_FILENAME | wc -c`

echo "Compilation successful"
echo "The code has (including local libraries):"
echo "  $CPP_CODE lines in CPP"
echo "  $JS_CODE lines in JS"
echo "  $HTML_CODE lines in HTML"
echo "  $CSS_CODE lines in CSS"
echo "  $OTHER_CODE lines in other languages"
echo "Total "$(($CPP_CODE + $JS_CODE + $HTML_CODE + $CSS_CODE + $OTHER_CODE))" lines and "$(($MAIN_BYTES + $RESOURCES_BYTES))" bytes"
echo "The binary file has $BIN_BYTES bytes ($(($BIN_BYTES * 100 / 1966080))%)"

if [ -v SUDO_USER ];
then
    chown "${SUDO_USER:-$USER}:${SUDO_USER:-$USER}" iot-led-driver.bin 2> /dev/null
    chown "${SUDO_USER:-$USER}:${SUDO_USER:-$USER}" main.ino.bin 2> /dev/null
    chown "${SUDO_USER:-$USER}:${SUDO_USER:-$USER}" logs.txt 2> /dev/null
    chown "${SUDO_USER:-$USER}:${SUDO_USER:-$USER}" logs.old 2> /dev/null
fi
