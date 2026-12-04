#!/bin/bash

if [ "$1" == 'ARDUINO' ];
then
    CONTAINER_NAME='led_driver_arduino'
    DOCKER_FILENAME='Arduino.Dockerfile'
elif [ "$1" == 'IDF' ] || [ "$1" == '' ];
then
    CONTAINER_NAME='led_driver_idf'
    DOCKER_FILENAME='Idf.Dockerfile'
elif [ "$1" == 'ALL' ];
then
    bash compile_with_docker.sh ARDUINO || exit 1
    mv -f iot-led-driver.bin main.ino.bin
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

if [ -e 'logs.txt' ];
then
    mv -f logs.txt logs.old
fi

docker build -t $CONTAINER_NAME -f $DOCKER_FILENAME . 2>&1 | tee logs.txt && ERROR=${PIPESTATUS[0]}
if [ $ERROR -ne 0 ]; then exit; fi
CONTAINER_ID=`docker run -d -p 8000:8000 $CONTAINER_NAME`
sleep 1s
rm -f iot-led-driver.bin
wget http://0.0.0.0:8000/build/iot-led-driver.bin
docker kill $CONTAINER_ID
docker rm $CONTAINER_ID

CPP_CODE=`find main -type f \( -name "*.h" -or -name "*.cpp" \) -and -not -name "resources.*" -exec cat {} \; | wc -l`
JS_CODE=`find resources -type f -name "*.js" -exec cat {} \; | wc -l`
HTML_CODE=`find resources -type f -name "*.html" -exec cat {} \; | wc -l`
CSS_CODE=`find resources -type f -name "*.css" -exec cat {} \; | wc -l`
OTHER_CODE=`find resources -type f -name "*.svg" -or -name "*.json" -exec cat {} \; | wc -l`

MAIN_BYTES=`find main -type f -not -name "resources.*" -exec cat {} \; | wc -c`
RESOURCES_BYTES=`find resources -type f -exec cat {} \; | wc -c`
BIN_BYTES=`cat iot-led-driver.bin | wc -c`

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
