# IOT RGB Led driver

Project was designed for XIAO ESP32C3 and Waveshare ESP32C3-Zero.<br>
Compilable with Arduino and ESP-IDF.

## Example hardware application

![image](doc/example_application.png)

## Screenshots

### Mobile

![image](doc/gui_mobile.png)

### Landscape (for computers)

![image](doc/gui_landscape.png)



### No-script (for bricks)

![image](doc/gui_bricks.png)


### Favorites

![image](doc/favorites.png)


### Configuration

![image](doc/gui_config.png)

### Everything available also in dark-mode (auto detect)


## How to use a docker container

#### Requirements
* Linux with Docker Engine 23.0 or newer and the **Buildx** component (BuildKit). The legacy builder is not supported (`compile_with_docker.sh` uses `--output`). Install the package:
  * `docker-buildx-plugin` - Docker installed from the Docker repository (`docker-ce`),
  * `docker-buildx` - Docker installed from the Debian/Ubuntu repository (`docker.io`).

  Check it with `docker buildx version`. When Docker is used with `sudo`, Buildx must be installed system-wide (from a package), not in `~/.docker/cli-plugins` of your user.
* Access to the Docker daemon (`sudo` or membership in the `docker` group).
* `bash` (for `compile_with_docker.sh`).
* Internet access during the build (base images, `arduino-cli` with the ESP32 core, ESP-IDF components) and a few GB of free disk space.

Everything else (ESP-IDF, `arduino-cli`, Python, `g++`, Node.js) is installed inside the images.

Before the compilation, both images run `compilation_utils/quick_check.sh --strict` (validation of the JSON files and the schema, generated resources, comparison of the C++/JS/Python validators, JS syntax). Any error fails the build.

#### Build and run a web server with the binary
```
docker build -t led_driver_idf -f Idf.Dockerfile . && docker run -it -p 8000:8000 led_driver_idf
# or
# docker build -t led_driver_arduino -f Arduino.Dockerfile . && docker run -it -p 8000:8000 led_driver_arduino
```
then open http://0.0.0.0:8000 in your browser and download a binary file.

#### Build and copy the binary to the project directory
```
./compile_with_docker.sh          # ESP-IDF (the same as IDF)
./compile_with_docker.sh ARDUINO  # Arduino
./compile_with_docker.sh ALL      # both: main.ino.bin (Arduino) and iot-led-driver.bin (ESP-IDF)
```
The script builds the image (tagged `led_driver_idf` / `led_driver_arduino`, so it can be started as the web server above), then copies `iot-led-driver.bin` (renames to `main.ino.bin` for Arduino build) to the project directory without starting a container. The build log is saved to `logs.txt` (the previous one to `logs.old`).

The build results alone can also be exported to any directory:
```
docker build --target binaries --output type=local,dest=out -f Idf.Dockerfile .
```

The file `iot-led-driver.bin` / `main.ino.bin` can be uploaded on `Configuration` page in `Update` tab.

## How to compile without a docker container

#### For all compilations
Before the compilation, it is required to compile resources to `.cpp` and `.h` files. It is also required after any modification of any file in the `resources` directory.
To compile resources, execute in the project directory:
~~~
python3 ./compilation_utils/compile_resources.py
~~~

#### For idf:
On the first usage of microcontroller you should run `idf.py erase_flash` to ensure that flash partitions will be initialized properly.<br>
Run `idf.py build` in the project directory.

#### For Arduino:
Open the file `main/main.ino` in Arduino. Set the following parameters:
* board: ESP32C3 - Dev module (requires additional installation)
* CPU Frequency: 160MHz (default)
* Flash size: 4MB
* Partition scheme: Minimal SPIFFS (1.9MB APP with OTA / 190kB SPIFFS)

## Runtime statistics
The runtime statistics are available on `/statistics.txt` endpoint.<br>
The last system statistics (sorted):
~~~
=== Tasks info ===
Name             |        Ticks | CPU % | Free stack |  Stack ptr
-----------------+--------------+-------+------------+------------
=== Tasks info ===
Name             |                Ticks |  CPU % | Last % | Free stack |  Stack ptr
-----------------+----------------------+--------+--------+------------+-----------
IDLE             |           8063420032 |  93.2% |  93.5% |       1216 | 0x3fca5570
loopTask         |            364971392 |   4.2% |   3.9% |       3296 | 0x3fca6c30
animations       |            103681418 |   1.1% |   1.2% |       1516 | 0x3fcb4cf4
wifi             |             66651790 |   0.7% |   0.7% |       2956 | 0x3fcacdf4
knobs            |             23150672 |   0.2% |   0.2% |       1652 | 0x3fcb3cec
esp_timer        |              8515211 |   0.0% |   0.1% |       3676 | 0x3fca2eb4
tcpip            |              7021033 |   0.0% |   0.0% |       2684 | 0x3fca9274
shutdown         |              4495730 |   0.0% |   0.0% |       1760 | 0x3fcb44f0
mdns             |               733371 |   0.0% |   0.0% |       3000 | 0x3fcb8064
sys_evt          |                 2383 |   0.0% |   0.0% |       2180 | 0x3fcaa4ac
arduino_events   |                 1071 |   0.0% |   0.0% |       3480 | 0x3fcab020
Tmr Svc          |                   41 |   0.0% |   0.0% |       1772 | 0x3fca5be4

CPU %  - since boot
Last % - in the last 15.0 s


=== Heap info ===
Total size:            	253848
Minimum free heap:     	 87336	( 34% )
Total free bytes:      	137360	( 54% )
Total allocated bytes: 	116488	( 45% )
Largest free block:    	114688	( 45% )
Blocks free:           	     6
Blocks allocated:      	   432
~~~

## How to connect for the first time

* Scan networks and find network with SSID `LedDriver` and connect to them with `ledDriver` password. Then type in browser `http://192.168.1.1`.
* If you do not see any network with SSID `LedDriver`, create it (as a Hotspot) on your phone with password `ledDriver` and restart the driver. The Hotspot must work with WiFi 5 or an older version.

On the first visit of the web panel the setup wizard starts. It guides you through the configuration of the LED strip (polarity, colors of the outputs, gate loading time, white balance, power limit), the knobs, the default color and the Wi-Fi connection. It can be skipped, and run again later from the configuration page.

Unfortunately, there is no way to predetermine driver's IP address in a network other than its own AccessPoint. <br>
The driver supports mDNS technology. After connecting to your network, try to enter the driver's hostname with suffix `.local` (f.e.: `http://led-driver.local`) in an address bar of a browser. Sometimes this technology requires a while to be detected by other devices in the network.<br>
In case of using `https` protocol you may be warned about danger of self signed or untrusted certificate.
Skip it and/or add this certificate to exceptions. 


## Hardware

### How it works

Select one of four possible configurations:
* Multiplexer #1
* Multiplexer #2
* Multiplexer #3
* simple #1
* simple #2
* unconnected

Each configuration might be modified by disconnecting potentiometers or removing thermistors.
The software matches pins automatically.

### Table with led driver pinout

...and possible hardware configurations

Pin|Name|XIAO|Waveshare|Multiplexer #1|Multiplexer #2|Multiplexer #3|Simple #1|Simple #2|Comment
---|----|----|---------|--------------|--------------|--------------|--------------|----------------|-------
1|LNA_IN|ANT|ANT|ANT|ANT|ANT|ANT|ANT|
2|VDD3P3|VCC 3,3|VCC 3,3|VCC 3,3|VCC 3,3|VCC 3,3|VCC 3,3|VCC 3,3|
3|VDD3P3|VCC 3,3|VCC 3,3||||||
4|XTAL_32K_P|internal|GP0||||||Cannot be connected during the booting (H/Z)
5|XTAL_32K_N|internal|GP1||||||Cannot be connected during the booting (H/Z)
6|GPIO2|D0|GP2|Mult COM|Mult COM|Mult COM|Potentiometer 0|Potentiometer 0|
7||EN|EN||||||
8|GPIO3|D1|GP3|H/Z|GND|UP|Potentiometer 1|Potentiometer 1|
9|MTMS|D2|GP4|FAN|FAN|FAN|Potentiometer 2|Potentiometer 2|
10|MTDI|D3|GP5|FLASH RST|FLASH RST|FLASH RST|FLASH RST|LED OUT 0|
11|VDD3P3_RTC|VCC 3,3|VCC 3,3||||||
12|MTCK|D4|GP6|Mult. SEL0|Mult. SEL0|Mult. SEL0|FAN (short them all)|LED OUT 1|
13|MTDO|D5|GP7|Mult. SEL1|Mult. SEL1|Mult. SEL1|FAN (short them all)|LED OUT 2|
14|GPIO8|D8|GP8|LED OUT 1|LED OUT 1|LED OUT 1|LED OUT 1|LED OUT 3|
15|GPIO9|D9|GP9|LED OUT 2|LED OUT 2|LED OUT 2|LED OUT 2|FLASH RST|Pulled-up during the booting (internal)
16|GPIO10|D10|GP10|LED OUT 3|LED OUT 3|LED OUT 3|LED OUT 3|FAN (short them all)|
17|VDD3P3_CPU|VCC 3,3|VCC 3,3||||||
18|VDD_SPI|VDD SPI|VDD SPI||||||
19|SPIHD|internal|internal||||||
20|SPIWP|internal|internal||||||
21|SPICS0|internal|internal||||||
22|SPICLK|internal|internal||||||
23|SPID|internal|internal||||||
24|SPIQ|internal|internal||||||
25|GPIO18|internal|ESP_USB_DP||||||
26|GPIO19|internal|ESP_USB_DM||||||
27|U0RXD|D7|GP20|LED OUT 0|LED OUT 0|LED OUT 0|LED OUT 0||
28|U0TXD|D6|GP21|Mult. SEL2|Mult. SEL2|Mult. SEL2|FAN (short them all)|FAN (short them all)|
29|XTAL_N|internal|internal||||||
30|XTAL_P|internal|internal||||||
31|VDDA|internal|internal||||||
32|VDDA|internal|internal||||||
33|GND|GND|GND||||||
Mult. Ch0||||Thermistor 0|Potentiometer 0|Thermistor 0|||
Mult. Ch1||||Thermistor 1|Potentiometer 1|Thermistor 1|||
Mult. Ch2||||Thermistor 2|Potentiometer 2|Thermistor 2|||
Mult. Ch3||||Thermistor 3|Potentiometer 3|Thermistor 3|||
Mult. Ch4||||Potentiometer 0|||||
Mult. Ch5||||Potentiometer 1|||||
Mult. Ch6||||Potentiometer 2|||||
Mult. Ch7||||Potentiometer 3|||||


### XIAO ESP32C3 board pinout - cheat sheet
![image](doc/xiao-esp32c3-board.png)


### Waveshare ESP32C3-Zero board pinout - cheat sheet
![image](doc/waveshare-esp32c3-zero.png)


### ESP32-C3 VROOM V2 pinout - cheat sheet
![image](doc/esp32c3vroom_v2.png)


### ESP32-C3 pinout - cheat sheet
![image](doc/esp32c3pinout.png)

## Working with AI-agent

Run the following command during the agent's work to allow for compilation and checking logs.

```
touch touch_to_compile 
while which idf.py
do 
    inotifywait -e modify,attrib,close_write touch_to_compile
    echo "Compilation started at $(date)" >> touch_to_compile
    python3 compilation_utils/compile_resources.py
    idf.py build 2>&1 | tee logs.txt
    echo "Compilation finished at $(date)" >> touch_to_compile
done
```
This command must be executed in configured `idf` environment (`which idf.py` must succeed).

