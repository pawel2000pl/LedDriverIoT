"use strict";

var channels = {
    red: 0.89,
    green: 0.91,
    blue: 0.71,
};

const filterNames = [
    "LIN", "SQR", "SQRT", "EXP", "ASIN", "COS", "XSQR", "XSQRT", "XEXP"
];


function normalizeFunction(fun, min=0, max=1) {
    const fmin = fun(min);
    const fmax = fun(max);
    return (x)=>(fun(x*(max-min)+min)-Math.min(fmax, fmin)) / Math.abs(fmax-fmin);
}


function symFunction(fun) {
    return (x) => 1-fun(1-x);
}


const filterFunctions = [
    x=>x,
    x=>x*x,
    x=>Math.sqrt(x),
    normalizeFunction(x=>Math.exp(Math.PI*(x-1))),
    normalizeFunction(x=>Math.asin(x*2-1)),
    normalizeFunction(x=>Math.cos((x - 1) * Math.PI))
];


filterFunctions.push(symFunction(filterFunctions[1]));
filterFunctions.push(symFunction(filterFunctions[2]));
filterFunctions.push(symFunction(filterFunctions[3]));


function constrainFunction(fun, min_y=0, max_y=1) {
    return (x)=>{
        const y = fun(x);
        return (y < min_y) ? min_y : (y > max_y) ? max_y : y;
    };
}


function mixFilterFunctions(filters) {
    let values = [];
    for (let i=0;i<9;i++)
        values.push(filters[i]);
    return constrainFunction(normalizeFunction((x)=>{
      let sum = 0;
      for (let i=0;i<9;i++)
        sum += values[i] * filterFunctions[i](x);
      return sum;
    }));
}


function createInverseFunction(originalFunction) {
    const minus = originalFunction(0) > originalFunction(1);
    const searchFunction = minus ? (x)=>1-originalFunction(x) : originalFunction;
    function inverseFunction(y) {
        let left = 0;
        let right = 1;
        const epsilon = 1e-6;
        while (right - left > epsilon) {
            const mid = (left + right) / 2;
            if (searchFunction(mid) < y) {
                left = mid;
            } else {
                right = mid;
            }
        }
        return left;
    }
    return minus ? (x)=>inverseFunction(1-x) : inverseFunction;
}

const channelsInModes = {
    hsv: ["hue", "saturation", "value"],
    hsl: ["hue", "saturation", "lightness"],
    rgb: ["red", "green", "blue"],
};


var config = null;


async function fetchJson(path) {
    const response = await fetch(path, {signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS)});
    if (!response.ok)
        throw new Error(path + ': HTTP ' + response.status);
    return await response.json();
}


async function fetchJsonArray(path) {
    const data = await fetchJson(path);
    if (!Array.isArray(data))
        throw new Error(path + ': not a JSON array');
    return data;
}


async function fetchConfigJson(path) {
    const data = await fetchJson(path);
    if (data === null || typeof data !== 'object' || Array.isArray(data))
        throw new Error(path + ': not a JSON object');
    return data;
}


/* The configuration of the device. There is no fallback to the defaults: the pages (and /default_config.json) may come from the browser cache
   while the device is off, and the defaults have "setup.pending": true - the main page would open the setup wizard
   and the configuration page would show (and could save) the defaults instead of the real configuration.
   Rejects on any error; `config` is changed only on success. */
async function refreshConfig() {
    config = await fetchConfigJson('/config.json');
    return config;
}


const CONFIG_RETRY_MIN_MS = 2000;
const CONFIG_RETRY_MAX_MS = 10000;


/* A notice at the top of the page while the device does not answer */
function setDeviceUnreachableNotice(visible) {
    let notice = $id('device-unreachable-notice');
    if (!visible) {
        if (notice) notice.remove();
        return;
    }
    if (notice) return;
    notice = $new('div');
    notice.id = 'device-unreachable-notice';
    notice.className = 'p-like device-unreachable';
    notice.textContent = 'The device is not reachable (it may be turned off or restarting). Retrying...';
    document.body.prepend(notice);
}


/* Data needed at page start: `load` is retried (one request at a time) until the device answers,
   so the result never rejects and the pages simply wait for it */
async function loadUntilReachable(load) {
    let delay = CONFIG_RETRY_MIN_MS;
    for (;;) {
        try {
            const result = await load();
            setDeviceUnreachableNotice(false);
            return result;
        } catch (error) {
            console.warn('Loading failed: ' + error);
            setDeviceUnreachableNotice(true);
            await new Promise((resolve)=>setTimeout(resolve, delay));
            delay = Math.min(2 * delay, CONFIG_RETRY_MAX_MS);
        }
    }
}


var configPromise = loadUntilReachable(refreshConfig);


/* `config` is changed only after the device has confirmed saving, so after an error the changes still count as unsaved.
   Never rejects, resolves to null or to an error message (see trySaveJson() in utils.js). */
async function saveConfig(newConfig) {
    await configPromise;
    const error = await trySaveJson(newConfig, '/config.json');
    if (error === null)
        config = newConfig;
    return error;
}


function exportConfigToJSON(new_config=null) {
    const dump_data = new_config === null ? config : new_config;
    downloadJsonData(dump_data, 'config.json');
}


/* Not validated here - the configuration has to be migrated first (config.js: validateImportedConfig) */
function importConfigFromFile() {
    return uploadJsonData();
}
