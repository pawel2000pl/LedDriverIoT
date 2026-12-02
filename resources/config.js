"use strict";


function time2sec(time_str) {
    const parts = time_str.split(':');
    return Number(parts[2]) + Number(parts[1]) * 60 + Number(parts[0]) * 3600;
}


function to_digits(num, digits=2) {
    let s = num.toString();
    while (s.length < digits)
        s = '0' + s;
    return s;
}


function sec2time(time_as_seconds) {
    const hours = Math.floor(time_as_seconds / 3600);
    const minutes = Math.floor(time_as_seconds % 3600 / 60);
    const seconds = Math.floor(time_as_seconds % 60);
    return to_digits(hours) + ':' + to_digits(minutes) + ':' + to_digits(seconds);
}


function dumpConfig() {
    return {
        "wifi": {
            "hostname": $id('wifi-hostname').value,
            "sta_priority": $id('sta-priority-list').getValues(),
            "access_point": {
                "enabled": $id('enable-ap').checked,
                "ssid": $id('ap-ssid').value,
                "password": $id('ap-password').value,
                "hidden": $id('ap-hidden').checked,
                "captive": $id('ap-captive').checked,
                "channel": Number($id('ap-channel').value),
                "address": $id('ap-address').value,
                "gateway": $id('ap-gateway').value,
                "subnet": $id('ap-subnet').value,
                "periodic_scan": $id('ap-periodic-scan').checked
            },
            "periodic_scan_time": time2sec($id('periodic-scan-time').value)
        },
        "channels": {
            "webMode": $id('web-mode-colorspace').value,
            "knobMode": $id('knobs-mode-colorspace').value,
            "defaultColorEnabled": $id('enable-default-color').checked,
            "defaultColor": $id('default-color-picker').color,
            "defaultAnimation": Number($id('default-animation').value),
            "autoShutdown": {
                "enabled": $id('enable-shutdown-timeout').checked,
                "timeout": time2sec($id('shutdown-timeout').value),
                "fadeOutTime": time2sec($id('fadeout-time').value)
            }
        },
        "filters": {
            "inputFilters": {
                "hue": $id('input-hue').getValues(),
                "saturation": $id('input-saturation').getValues(),
                "value": $id('input-value').getValues(),
                "lightness": $id('input-lightness').getValues(),
                "red": $id('input-red').getValues(),
                "green": $id('input-green').getValues(),
                "blue": $id('input-blue').getValues(),
                "white": $id('input-white').getValues()
            },
            "globalInputFilters": $id('input-common-filter').getValues(),
            "globalOutputFilters": $id('output-common-filter').getValues(),
            "outputFilters": {
                "red": $id('output-red').getValues(),
                "green": $id('output-green').getValues(),
                "blue": $id('output-blue').getValues(),
                "white": $id('output-white').getValues()
            }
        },
        "hardware": {
            "potentiometerConfiguration": $id('input-table').getValues(),
            "transistorConfiguration": $id('output-table').getValues(),
            "bias": {
                "down": Number($id('low-bias-input').value),
                "up": Number($id('high-bias-input').value)
            },
            "scaling": {
                "red": Number($id('red-scaling-factor').value),
                "green": Number($id('green-scaling-factor').value),
                "blue": Number($id('blue-scaling-factor').value),
                "white": Number($id('white-scaling-factor').value)
            },
            "phaseMode": Number($id('phase-mode').value),
            "knobActivateDelta": Number($id('knob-activate-input').value),
            "knobsNoisesReduction": Number($id('knob-noises-reduction').value),
            "gateLoadingTime": Number($id('gate-loading-time').value),
            "frequency": Number($id('frequency-selector').value),
            "enableColorKnob": $id('activate-color-knob').checked,
            "enableWhiteKnob": $id('activate-white-knob').checked,
            "invertOutputs": $id('invert-outputs').checked
        }
    };
}


function migrateLegacyKeys(config) {
    // Configuration files exported by older firmware versions use misspelled keys
    const hardware = config?.hardware;
    if (!hardware) return config;
    const renames = [['potentionemterConfiguration', 'potentiometerConfiguration'], ['scalling', 'scaling']];
    for (const [oldKey, newKey] of renames) {
        if (!(oldKey in hardware)) continue;
        if (!(newKey in hardware)) hardware[newKey] = hardware[oldKey];
        delete hardware[oldKey];
    }
    return config;
}


function fillConfig(config) {
    $id('wifi-hostname').value = config.wifi.hostname;
    $id('sta-priority-list').setValues(config.wifi.sta_priority);
    $id('enable-ap').checked = config.wifi.access_point.enabled;
    $id('ap-ssid').value = config.wifi.access_point.ssid;
    $id('ap-password').value = config.wifi.access_point.password;
    $id('ap-hidden').checked = config.wifi.access_point.hidden;
    $id('ap-captive').checked = config.wifi.access_point.captive;
    $id('ap-channel').value = config.wifi.access_point.channel;
    $id('ap-address').value = config.wifi.access_point.address;
    $id('ap-gateway').value = config.wifi.access_point.gateway;
    $id('ap-subnet').value = config.wifi.access_point.subnet;
    $id('ap-periodic-scan').checked = config.wifi.access_point.periodic_scan;
    $id('periodic-scan-time').value = sec2time(config.wifi.periodic_scan_time);

    $id('web-mode-colorspace').value = config.channels.webMode;
    $id('knobs-mode-colorspace').value = config.channels.knobMode;
    $id('enable-default-color').checked = config.channels.defaultColorEnabled;
    $id('default-color-picker').color = config.channels.defaultColor;
    $id('default-animation').value = config.channels.defaultAnimation;
    $id('enable-shutdown-timeout').checked = config.channels.autoShutdown.enabled;
    $id('shutdown-timeout').value = sec2time(config.channels.autoShutdown.timeout);
    $id('fadeout-time').value = sec2time(config.channels.autoShutdown.fadeOutTime);

    $id('input-hue').setValues(config.filters.inputFilters.hue);
    $id('input-saturation').setValues(config.filters.inputFilters.saturation);
    $id('input-value').setValues(config.filters.inputFilters.value);
    $id('input-lightness').setValues(config.filters.inputFilters.lightness);
    $id('input-red').setValues(config.filters.inputFilters.red);
    $id('input-green').setValues(config.filters.inputFilters.green);
    $id('input-blue').setValues(config.filters.inputFilters.blue);
    $id('input-white').setValues(config.filters.inputFilters.white);
    $id('input-common-filter').setValues(config.filters.globalInputFilters);
    $id('output-common-filter').setValues(config.filters.globalOutputFilters);
    $id('output-red').setValues(config.filters.outputFilters.red);
    $id('output-green').setValues(config.filters.outputFilters.green);
    $id('output-blue').setValues(config.filters.outputFilters.blue);
    $id('output-white').setValues(config.filters.outputFilters.white);

    $id('input-table').setValues(config.hardware.potentiometerConfiguration);
    $id('output-table').setValues(config.hardware.transistorConfiguration);

    $id('low-bias-input').value = config.hardware.bias.down;
    $id('high-bias-input').value = config.hardware.bias.up;

    $id('red-scaling-factor').value = config.hardware.scaling.red;
    $id('green-scaling-factor').value = config.hardware.scaling.green;
    $id('blue-scaling-factor').value = config.hardware.scaling.blue;
    $id('white-scaling-factor').value = config.hardware.scaling.white;

    $id('phase-mode').value = config.hardware.phaseMode;
    $id('knob-activate-input').value = config.hardware.knobActivateDelta;
    $id('knob-noises-reduction').value = config.hardware.knobsNoisesReduction;
    $id('gate-loading-time').value = config.hardware.gateLoadingTime;
    $id('frequency-selector').value = config.hardware.frequency;
    $id('activate-color-knob').checked = config.hardware.enableColorKnob;
    $id('activate-white-knob').checked = config.hardware.enableWhiteKnob;
    $id('invert-outputs').checked = config.hardware.invertOutputs;
}


$id('save-settings-btn').addEventListener('click', async ()=>{ await configPromise; config = dumpConfig(); saveConfig(); });
$id('revert-settings-btn').addEventListener('click', async ()=>{ configPromise = refreshConfig(); await configPromise; fillConfig(config); });
$id('default-settings-btn').addEventListener('click', async ()=>{
    if (confirm("All settings "+"(wifi credentials, filters, etc)"+" will be reverted to default values."+" "+"Are you sure you want to continue?")) {
        await refreshConfig(true);
        await saveConfig();
    }
});
$id('export-settings-btn').addEventListener('click', ()=>exportConfigToJSON(dumpConfig()));
$id('import-settings-btn').addEventListener('click', async ()=>{
    try {
        const newConfig = migrateLegacyKeys(await importConfigFromFile());
        if (newConfig === null) return;
        fillConfig(newConfig);
        config = newConfig;
        alert("Configuration imported."+" "+"Now you can save them.");
    } catch {
        fillConfig(config);
        alert('Error occurred.'+' Invalid configuration file.');
    }
});


function refreshNetworks() {
    return fetch('/refresh_networks');
}


function openAccessPoint() {
    fetch('/open_access_point');
}


function reconnect() {
    fetch('/reconnect');
}


function deleteCert() {
    fetch('/delete_cert');
}


function restart() {
    fetch('/restart');
}


async function getTailoredScaling() {
    const response = await fetch('/get_tailored_scaling');
    const data = await response.json();
    $id('red-scaling-factor').value = data[0];
    $id('green-scaling-factor').value = data[1];
    $id('blue-scaling-factor').value = data[2];
    $id('white-scaling-factor').value = data[3];
}


updateClientApp().then(()=>{
    window.onbeforeunload = (event)=>{
        if (config !== null && !deepEqual(dumpConfig(), config)) {
            event.preventDefault();
            event.returnValue = true;
        }
    };
});


(async () => {
    let arr = new Array();
    const select = $id('default-animation');
    for (let i=0;i<63;i++) {
        const option = $new('option');
        option.value = i;
        option.assigned = false;
        option.textContent = '[[ Loading options... ]]';
        select.appendChild(option);
        arr.push(option);
    }
    await configPromise;
    let response = await fetch('/animations.json');
    if (response.status !== 200)
        response = await fetch('/default_animations.json');
    const data = await response.json();
    data.forEach((element, i) => {
        arr[i].textContent = element.name;
        arr[i].assigned = true;
    });
    arr.forEach(element => {
        if (!element.assigned) element.remove();
    });
    const onchange = (event) => {
        const value = Number(event.target.value);
        if (value < 0) return;
        if (data[value].data.length == 0) return;
        const color = data[value].data[0].base_color;
        $id('default-color-picker').color = {hue: color[0], saturation: 1, value: 1, white: 1};
    };
    select.onchange = onchange;
})();

