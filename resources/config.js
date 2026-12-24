"use strict";


function time2sec(time_str) {
    const parts = time_str.split(':');
    /* some browsers omit the seconds when they are 0 */
    return Number(parts[2] ?? 0) + Number(parts[1]) * 60 + Number(parts[0]) * 3600;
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
        "version": Number($id('config-version').value),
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
            "defaultAnimationScaling": defaultAnimationScaling.get(),
            "autoShutdown": {
                "enabled": $id('enable-shutdown-timeout').checked,
                "timeout": time2sec($id('shutdown-timeout').value),
                "fadeOutTime": time2sec($id('fadeout-time').value)
            },
            "sleepTimer": {
                "fadeOutTime": time2sec($id('sleep-timer-fadeout-time').value)
            }
        },
        "filters": {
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
            "invertOutputs": $id('invert-outputs').checked,
            "invertKnobs": [0, 1, 2, 3].map(i=>$id('invert-knob-' + i).checked)
        },
        "setup": {
            "pending": $id('setup-pending').checked
        }
    };
}


/* Migrations of configuration files exported by older firmware versions. The same functions (names and logic) as
   in main/src/migrations.cpp - keep both in sync. They have to run before the validation, which fills missing keys
   with defaults. Every function returns true when it changed the configuration. */
const migrations = {

    /* Version of configurations saved before the versioning was introduced. The version is the date of the last change
       of the configuration format (YYYYMMDD); the latest one is in default_config.json. */
    FIRST_VERSION: 10000000,


    isObject(value) {
        return typeof value === 'object' && value !== null && !Array.isArray(value);
    },


    /* Keys renamed after fixing typos; configurations saved by older firmware versions still use the old names. */
    migrateLegacyKeys(configuration) {
        const renames = [
            ['potentionemterConfiguration', 'potentiometerConfiguration'],
            ['scalling', 'scaling'],
        ];
        const hardwareJson = configuration.hardware;
        if (!migrations.isObject(hardwareJson)) return false;
        let changed = false;
        for (const [oldKey, newKey] of renames) {
            if (hardwareJson[oldKey] == null) continue;
            if (hardwareJson[newKey] == null)
                hardwareJson[newKey] = hardwareJson[oldKey];
            delete hardwareJson[oldKey];
            changed = true;
        }
        return changed;
    },


    /* A configuration saved before the setup wizard existed has no "setup" entry. Such a device has already been
       configured, so the wizard must not start on its own. Fresh configurations (no file, unreadable, invalid or after
       a reset) are created from default_config.json, which has "pending": true. */
    markExistingConfigurationAsSetUp(configuration) {
        if (configuration.setup?.pending != null) return false;
        if (configuration.setup == null)
            configuration.setup = {};
        if (!migrations.isObject(configuration.setup)) return false;
        configuration.setup.pending = false;
        return true;
    },


    /* The maximum of hardware.gateLoadingTime was lowered (32 us -> 10 us). An older value above the new limit would make
       the whole configuration invalid and replace it with the defaults (including Wi-Fi), so it is clamped instead. */
    clampGateLoadingTime(configuration, configSchema) {
        const gateLoadingTime = configuration.hardware?.gateLoadingTime;
        const limit = configSchema['hardware-settings']?.fields?.gateLoadingTime?.max_value;
        if (typeof gateLoadingTime !== 'number' || typeof limit !== 'number' || gateLoadingTime <= limit)
            return false;
        configuration.hardware.gateLoadingTime = limit;
        return true;
    },


    /* The pattern of wifi.hostname was fixed (a backslash was accepted by mistake). A hostname that does not match it
       would make the whole configuration invalid and replace it with the defaults (including Wi-Fi), so only the hostname
       is replaced with the default one. */
    fixInvalidHostname(configuration, configSchema, defaults) {
        const hostname = configuration.wifi?.hostname;
        if (typeof hostname !== 'string' || validateJson(hostname, configSchema, 'hostname-string') === '')
            return false;
        console.log('Invalid hostname replaced with the default one');
        configuration.wifi.hostname = defaults.wifi.hostname;
        return true;
    },


    /* A missing version means a configuration saved before the versioning. An invalid one (not an integer or below
       FIRST_VERSION) means a damaged or hand-edited file - it is treated the same way (all migrations are applied, they
       are safe to run again) instead of rejecting the whole configuration. */
    getVersion(configuration) {
        const version = configuration.version;
        if (version == null)
            return migrations.FIRST_VERSION;
        if (!jsonIsInt(version) || version < migrations.FIRST_VERSION) {
            console.log('Invalid configuration version - all migrations applied');
            return migrations.FIRST_VERSION;
        }
        return version;
    },


    /* Every block upgrades configurations saved with the given version or an older one. A new block goes at the end,
       labelled with the latest version so far (the configurations it upgrades); then the version in default_config.json
       is set to the date of the change. Migrations have to be safe to run again: an invalid version runs all of them,
       and after a firmware downgrade (a version newer than the latest one, all blocks skipped) the version is lowered,
       so the newer blocks run again after the next upgrade. At the end the version is set to the latest one. */
    migrate(configuration, configSchema, defaults) {
        if (!migrations.isObject(configuration)) return false;
        const latestVersion = defaults.version;
        const version = migrations.getVersion(configuration);
        let changed = false;

        if (version <= 10000000) {
            /* bitwise | on purpose - all migrations have to run */
            changed |= migrations.migrateLegacyKeys(configuration)
                | migrations.markExistingConfigurationAsSetUp(configuration)
                | migrations.clampGateLoadingTime(configuration, configSchema)
                | migrations.fixInvalidHostname(configuration, configSchema, defaults);
        }

        if (configuration.version !== latestVersion) {
            configuration.version = latestVersion;
            changed = true;
        }
        return Boolean(changed);
    },

};


async function validateImportedConfig(parsed) {
    const schema = await loadJsonSchema();
    const defaults = await loadJsonResource('/default_config.json');
    migrations.migrate(parsed, schema, defaults);
    const result = await assertJson(parsed, 'main', defaults);
    if (result.status !== 'ok')
        throw result.message;
    return result.data;
}


function fillConfig(config) {
    $id('config-version').value = config.version;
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
    defaultAnimationScaling.set(config.channels.defaultAnimationScaling ?? ANIMATION_SCALING_DEFAULT);
    $id('enable-shutdown-timeout').checked = config.channels.autoShutdown.enabled;
    $id('shutdown-timeout').value = sec2time(config.channels.autoShutdown.timeout);
    $id('fadeout-time').value = sec2time(config.channels.autoShutdown.fadeOutTime);
    $id('sleep-timer-fadeout-time').value = sec2time(config.channels.sleepTimer.fadeOutTime);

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
    for (let i=0;i<4;i++)
        $id('invert-knob-' + i).checked = config.hardware.invertKnobs?.[i] ?? false;
    $id('setup-pending').checked = config.setup?.pending ?? false;
    updateAnimationScalingVisibility();
}


const defaultAnimationScaling = createAnimationScalingPanel($id('default-animation-scaling'), 'groups');


function updateAnimationScalingVisibility() {
    defaultAnimationScaling.setChannelsVisibility($id('activate-color-knob').checked, $id('activate-white-knob').checked);
}


$id('activate-color-knob').addEventListener('change', updateAnimationScalingVisibility);
$id('activate-white-knob').addEventListener('change', updateAnimationScalingVisibility);
$id('animation-scaling-default-btn').addEventListener('click', ()=>defaultAnimationScaling.set(ANIMATION_SCALING_DEFAULT));
$id('animation-scaling-zero-btn').addEventListener('click', ()=>defaultAnimationScaling.set(ANIMATION_SCALING_ZERO));
$id('animation-scaling-current-btn').addEventListener('click', async ()=>defaultAnimationScaling.set(await getAnimationScaling()));


/* Loading blocks only the configuration (the menu still works), saving blocks the whole page: leaving it
   would cancel the request. The area is already blocked in config.html, here its content becomes inert as well.
   Unblocked at the end of config_components.js. */
const configArea = $id('config-area');
const LOADING_MESSAGE = 'Loading the configuration...';
setInterfaceLock(configArea, LOADING_MESSAGE);


$id('save-settings-btn').addEventListener('click', async ()=>{
    /* the form is filled only after the configuration has been loaded from the device */
    if (config === null)
        return alert('The configuration has not been loaded from the device yet.');
    const newConfig = dumpConfig();
    const error = await withInterfaceLock(document.body, 'Saving the configuration...', ()=>saveConfig(newConfig));
    if (error !== null)
        return alert(error);
    wifiWasModified = false;
    /* the wizard should start on the next visit even if it was skipped in this tab */
    if (newConfig.setup.pending)
        clearSetupWizardSkip();
});
/* configPromise never rejects (saving waits for it): a failed reload resolves to null and leaves the form as it is */
$id('revert-settings-btn').addEventListener('click', async ()=>{
    configPromise = refreshConfig().catch((error)=>{
        console.warn('Reloading the configuration failed: ' + error);
        return null;
    });
    if (await withInterfaceLock(configArea, LOADING_MESSAGE, ()=>configPromise) === null)
        return alert('The configuration could not be loaded from the device. Please try again later.');
    fillConfig(config);
    wifiWasModified = false;
});
$id('default-settings-btn').addEventListener('click', async ()=>{
    if (confirm("All settings "+"(wifi credentials, filters, etc)"+" will be reverted to default values."+" "+"Are you sure you want to continue?")) {
        const error = await withInterfaceLock(document.body, 'Restoring the default configuration...', async ()=>{
            let defaults;
            try {
                defaults = await fetchConfigJson('/default_config.json');
            } catch {
                return 'The default configuration could not be loaded. Please try again later.';
            }
            return await saveConfig(defaults);
        });
        if (error !== null)
            return alert(error);
        fillConfig(config);
        wifiWasModified = false;
        /* the defaults start the setup wizard */
        clearSetupWizardSkip();
    }
});
async function importConfig(readConfig) {
    try {
        const parsed = await readConfig();
        if (parsed === null) return;
        /* the schema and the defaults may have to be downloaded first */
        const newConfig = await withInterfaceLock(configArea, 'Checking the configuration...', ()=>validateImportedConfig(parsed));
        fillConfig(newConfig);
        config = newConfig;
        alert("Configuration imported."+" "+"Now you can save them.");
    } catch {
        fillConfig(config);
        alert('Error occurred.'+' Invalid configuration file.');
    }
}


/* Import / export dialogs: closed by the Close button, the Escape key or a click outside the dialog */
function setupActionDialog(dialog, openButton) {
    openButton.addEventListener('click', ()=>dialog.showModal());
    for (const btn of dialog.querySelectorAll('.action-dialog-close-btn'))
        btn.addEventListener('click', ()=>dialog.close());
    dialog.addEventListener('click', (event)=>{
        /* the dialog has no padding, so a click on the dialog element itself is a click on the backdrop */
        if (event.target === dialog)
            dialog.close();
    });
}

/* the dialog is closed before the action, so alerts and prompts are not shown behind it */
function addDialogAction(dialog, button, action) {
    button.addEventListener('click', ()=>{
        dialog.close();
        action();
    });
}

const importDialog = $id('import-dialog');
const exportDialog = $id('export-dialog');
setupActionDialog(importDialog, $id('import-settings-btn'));
setupActionDialog(exportDialog, $id('export-settings-btn'));

addDialogAction(importDialog, $id('import-file-btn'), ()=>importConfig(importConfigFromFile));
addDialogAction(importDialog, $id('import-clipboard-btn'), ()=>importConfig(async ()=>{
    const text = await readTextFromClipboard('Paste the configuration (JSON) here:');
    if (text === null || text.trim() === '') return null;
    return JSON.parse(text);
}));
addDialogAction(exportDialog, $id('export-file-btn'), ()=>exportConfigToJSON(dumpConfig()));
addDialogAction(exportDialog, $id('export-clipboard-btn'), ()=>copyJsonToClipboard(dumpConfig()));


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


initUpdateChecker().then(()=>{
    window.onbeforeunload = (event)=>{
        if (config !== null && !deepEqual(dumpConfig(), config)) {
            event.preventDefault();
            event.returnValue = true;
        }
    };
});


const defaultAnimationOptionsPromise = (async () => {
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


/* for the import of a configuration file - right after the data of the page */
prefetchJsonSchema(defaultAnimationOptionsPromise);

