"use strict";

/* Setup wizard (first configuration).
   The whole logic runs here; the device only provides:
   - POST /setup/output - direct control of the outputs (raw LEDC duty per physical output),
   - GET /setup/knobs - raw potentiometer statistics,
   both with a token: only one client at a time may run the wizard (HTTP 409 for the others).
   Nothing is saved until the last step. Exiting the wizard sends back the unchanged configuration,
   which ends the direct mode on the device. */

const SETUP_STATE_KEY = 'setupWizardState';
const SETUP_STATE_TIMEOUT_MS = 3600 * 1000;
const KEEPALIVE_INTERVAL_MS = 10000;
const OUTPUT_RETRY_MS = 1000;
const KNOB_POLL_PAUSE_MS = 100;
const WAITING_MESSAGE_DELAY_MS = 300;
/* after the restart: the driver is looked for at its new address */
const PROBE_START_DELAY_MS = 8000;
const PROBE_INTERVAL_MS = 2500;
const PROBE_TIMEOUT_MS = 4000;

const LEDC_MAX_DUTY = 2047;
const GATE_TEST_FREQUENCY = 32000;
const GATE_MAX_TIME_US = 10;
const GATE_MAX_DUTY = Math.floor(GATE_MAX_TIME_US * GATE_TEST_FREQUENCY * LEDC_MAX_DUTY / 1e6);

const CHANNEL_RED = 0;
const CHANNEL_GREEN = 1;
const CHANNEL_BLUE = 2;
const CHANNEL_WHITE = 3;
const CHANNEL_OFF = 4;
const CHANNEL_NAMES = ['red', 'green', 'blue', 'white', 'off'];
const CHANNEL_LABELS = ['Red', 'Green', 'Blue', 'White', 'Not lit'];
const CHANNEL_COLORS = ['#ff0000', '#00ff00', '#0000ff', '#ffffff', '#000000'];

/* knob sources in hardware.potentiometerConfiguration: 0-3 potentiometers, 4 constant low, 5 constant high */
const SOURCE_LOW = 4;
const SOURCE_HIGH = 5;
const KNOB_KEYS = ['hue', 'saturation', 'value', 'lightness', 'red', 'green', 'blue', 'white'];

const KNOB_MIN_RANGE = 0.25;
const KNOB_LSB = 1 / 4095;
const KNOB_NOISE_FACTOR = 4;
const KNOB_MAX_NOISE_REDUCTION = 3;
const KNOB_MAX_ACTIVATE_DELTA = 0.15;

const DIM_LEVEL = 0.1;
const TEST_LEVEL = 0.5;

const STEP_ORDER = [
    'intro', 'stripType', 'polarity', 'mapping', 'gate', 'calibration', 'power',
    'knobs', 'knobFunctions', 'defaultColor', 'hostname', 'wifi', 'apPassword', 'finish'
];

const TINTS = [
    {label: 'Slightly blue', color: '#c0c0fa', reduce: [CHANNEL_BLUE]},
    {label: 'Slightly red', color: '#fac0c0', reduce: [CHANNEL_RED]},
    {label: 'Slightly green', color: '#c0fac0', reduce: [CHANNEL_GREEN]},
    {label: 'Slightly magenta', color: '#fac0fa', reduce: [CHANNEL_RED, CHANNEL_BLUE]},
    {label: 'Slightly yellow', color: '#fafac0', reduce: [CHANNEL_RED, CHANNEL_GREEN]},
    {label: 'Slightly cyan', color: '#c0fafa', reduce: [CHANNEL_GREEN, CHANNEL_BLUE]}
];
const CALIBRATION_FIRST_STEP = 0.25;
const CALIBRATION_MIN_STEP = 0.02;

const POWER_LIMITS = [0.25, 0.5, 0.75, 0.9];
const POWER_WEIGHTS = [1, 1, 1, 3];

const vshKnobs = (p)=>({value: p[0], lightness: p[0], red: p[0], saturation: p[1], green: p[1], hue: p[2], blue: p[2]});
const KNOB_OPTIONS = [
    {count: 1, needs: 'rgb', mode: 'hsv', label: 'Color hue (saturation and brightness at maximum)',
        map: (p)=>({hue: p[0], saturation: SOURCE_HIGH, value: SOURCE_HIGH, lightness: SOURCE_HIGH})},
    {count: 1, needs: 'white', mode: 'hsv', label: 'White brightness',
        map: (p)=>({white: p[0]})},
    {count: 2, needs: 'rgb', mode: 'hsv', label: 'Brightness and color hue (saturation at maximum)',
        map: (p)=>({value: p[0], lightness: p[0], hue: p[1], saturation: SOURCE_HIGH})},
    {count: 2, needs: 'rgbw', mode: 'hsv', label: 'Color hue and white brightness',
        map: (p)=>({hue: p[0], saturation: SOURCE_HIGH, value: SOURCE_HIGH, lightness: SOURCE_HIGH, white: p[1]})},
    {count: 3, needs: 'rgb', mode: 'hsv', label: 'Brightness, saturation and color hue',
        map: vshKnobs},
    {count: 3, needs: 'rgbw', mode: 'hsv', label: 'Brightness, white brightness and color hue',
        map: (p)=>({value: p[0], lightness: p[0], white: p[1], hue: p[2], saturation: SOURCE_HIGH})},
    {count: 3, needs: 'rgb', mode: 'rgb', label: 'Red, green and blue',
        map: vshKnobs},
    {count: 4, needs: 'rgbw', mode: 'hsv', label: 'Brightness, saturation, color hue and white brightness',
        map: (p)=>Object.assign(vshKnobs(p), {white: p[3]})},
    {count: 4, needs: 'rgbw', mode: 'rgb', label: 'Red, green, blue and white',
        map: (p)=>Object.assign(vshKnobs(p), {white: p[3]})}
];


/* ---------- state ---------- */

/* S - the whole wizard state, kept in sessionStorage so that a reload (or a restart of the device) resumes it */
var S = null;
var busy = false;
/* The driver handles requests slowly (especially over HTTPS) - at most one request of each kind at a time,
   always in order, and the buttons of a step stay disabled until the driver shows what the step asks about. */
var renderCounter = 0;
var outputChain = Promise.resolve();
var outputGeneration = 0;
var lastOutput = null;
var stepReady = Promise.resolve(true);
var knobPoller = null;
var pollerIdle = Promise.resolve();
var stopping = false;
var pendingRequests = 0;
var lastRequestAt = 0;
const colorPicker = $id('setup-color-picker');


function clone(data) {
    return JSON.parse(JSON.stringify(data));
}


function round(value, digits) {
    const k = Math.pow(10, digits);
    return Math.round(value * k) / k;
}


function clamp(value, min, max) {
    return Math.min(max, Math.max(min, value));
}


function sleep(ms) {
    return new Promise((resolve)=>setTimeout(resolve, ms));
}


function randomToken() {
    const bytes = new Uint8Array(16);
    crypto.getRandomValues(bytes);
    return Array.from(bytes).map((b)=>b.toString(16).padStart(2, '0')).join('');
}


function saveState() {
    try {
        sessionStorage.setItem(SETUP_STATE_KEY, JSON.stringify({savedAt: Date.now(), state: S}));
    } catch {}
}


function loadState() {
    try {
        const saved = JSON.parse(sessionStorage.getItem(SETUP_STATE_KEY));
        if (saved && saved.state && saved.state.started && Date.now() - saved.savedAt < SETUP_STATE_TIMEOUT_MS)
            return saved.state;
    } catch {}
    return null;
}


function clearState() {
    try {
        sessionStorage.removeItem(SETUP_STATE_KEY);
    } catch {}
}


const hasRgb = ()=>S.stripType === 'rgb' || S.stripType === 'rgbw';
const hasWhite = ()=>S.stripType === 'white' || S.stripType === 'rgbw';
const channelPresent = (channel)=>channel < CHANNEL_WHITE ? hasRgb() : channel === CHANNEL_WHITE ? hasWhite() : false;
const stripTypeLabel = (type)=>({rgb: 'RGB', white: 'White', rgbw: 'RGB + white (RGBW)'})[type] ?? 'unknown';


function scalingArray() {
    const scaling = S.config.hardware.scaling;
    return [scaling.red, scaling.green, scaling.blue, scaling.white];
}


function setScalingArray(values) {
    CHANNEL_NAMES.slice(0, 4).forEach((name, i)=>{
        S.config.hardware.scaling[name] = round(clamp(values[i], 0, 1), 4);
    });
}


/* ---------- communication ---------- */

async function setupRequest(url, options={}) {
    if (busy) throw new Error('busy');
    let response;
    pendingRequests++;
    try {
        response = await fetch(url, options);
    } catch (error) {
        setStatus('Connection problem - check that you are still connected to the driver.');
        throw error;
    } finally {
        pendingRequests--;
        lastRequestAt = Date.now();
    }
    if (response.status === 409) {
        showBusy();
        throw new Error('busy');
    }
    const data = await response.json();
    if (data.status !== 'ok') {
        setStatus('Error: ' + data.message);
        throw new Error(data.message);
    }
    setStatus('');
    return data;
}


/* null (and a message) when the schema cannot be downloaded - the next call tries again */
async function validateWizardJson(data, schemaName) {
    try {
        return await assertJson(data, schemaName);
    } catch {
        setStatus('Connection problem - check that you are still connected to the driver.');
        return null;
    }
}


function getKnobs(reset=false) {
    return setupRequest('/setup/knobs?token=' + S.token + (reset ? '&reset=1' : ''));
}


/* mean readings over a short period (the device collects about 50 samples per second) */
async function measureKnobs(ms) {
    await getKnobs(true);
    await sleep(ms);
    return await getKnobs(false);
}


/* Resolves to true when the driver has set the output, false when the request was dropped
   (a newer output was requested, the wizard is closing or another device runs the wizard).
   The requests are sequential, so that an older one never overwrites a newer one; a failed one is repeated.
   The same output as the previous one is not sent again (force = send anyway). */
function sendOutput(output, force=false) {
    const data = {
        duty: output.duty.map((d)=>clamp(Math.round(d), 0, LEDC_MAX_DUTY)),
        invert: output.invert,
        frequency: output.frequency ?? S.config.hardware.frequency
    };
    const key = JSON.stringify(data);
    if (!force && lastOutput !== null && lastOutput.key === key)
        return lastOutput.promise;
    const generation = ++outputGeneration;
    const body = JSON.stringify(Object.assign({token: S.token}, data));
    const attempt = async ()=>{
        while (generation === outputGeneration && !stopping && !busy) {
            try {
                await setupRequest('/setup/output', {
                    method: 'POST',
                    headers: {'Content-Type': 'application/json'},
                    body: body
                });
                return true;
            } catch {
                if (busy) return false;
                await sleep(OUTPUT_RETRY_MS);
            }
        }
        return false;
    };
    /* not in parallel with the last request of a stopped knob poller */
    const promise = outputChain.then(()=>pollerIdle).then(attempt);
    outputChain = promise.catch(()=>false);
    const entry = {key: key, promise: promise};
    lastOutput = entry;
    promise.then((ok)=>{
        if (!ok && lastOutput === entry)
            lastOutput = null;
    });
    return promise;
}


/* Knob readings for the live bars: the next request only after the previous one has finished */
function startKnobPolling(update) {
    const poller = {active: true, current: Promise.resolve()};
    const loop = async ()=>{
        while (poller.active && !busy) {
            poller.current = getKnobs(false).then((data)=>{
                if (poller.active) update(data);
            }).catch(()=>sleep(OUTPUT_RETRY_MS));
            await poller.current;
            if (poller.active)
                await sleep(KNOB_POLL_PAUSE_MS);
        }
    };
    poller.stop = ()=>{
        poller.active = false;
        return poller.current;
    };
    loop();
    return poller;
}


/* resolves when the request in progress (if any) has finished */
function stopKnobPolling() {
    const poller = knobPoller;
    knobPoller = null;
    if (poller !== null)
        pollerIdle = poller.stop();
    return pollerIdle;
}


/* before saving the configuration: no output request may come after it (it would turn the direct mode on again) */
async function stopCommunication() {
    stopping = true;
    await stopKnobPolling();
    await outputChain;
}


async function saveConfiguration(configuration) {
    const response = await fetch('/config.json', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify(configuration)
    });
    const data = await response.json();
    if (data.status !== 'ok')
        throw new Error(data.message);
}


/* duty per physical output for the levels of the logical channels [red, green, blue, white] */
function dutyForLevels(levels) {
    return S.mapping.map((channel)=>channel < CHANNEL_OFF ? clamp(levels[channel], 0, 1) * LEDC_MAX_DUTY : 0);
}


/* all present channels at the given level, with the current scaling */
function scaledOutput(level) {
    const scaling = scalingArray();
    return {
        duty: dutyForLevels([0, 1, 2, 3].map((c)=>channelPresent(c) ? level * scaling[c] : 0)),
        invert: S.invert
    };
}


/* the promise resolves to true when the driver shows the output of the current step */
function applyOutput(force=false) {
    if (!S || !S.started || busy || stopping) return Promise.resolve(true);
    const step = STEPS[S.step];
    const output = step.output ? step.output() : scaledOutput(DIM_LEVEL);
    return output ? sendOutput(output, force) : Promise.resolve(true);
}


/* ---------- DOM helpers ---------- */

function el(tag, props={}, children=[]) {
    const element = $new(tag);
    for (const [key, value] of Object.entries(props)) {
        if (key === 'class') element.className = value;
        else if (key === 'text') element.textContent = value;
        else if (key === 'onclick') element.addEventListener('click', value);
        else if (key === 'style') element.setAttribute('style', value);
        else element[key] = value;
    }
    for (const child of children)
        element.appendChild(typeof child === 'string' ? document.createTextNode(child) : child);
    return element;
}


const p = (text, cls='p-like')=>el('div', {class: cls, text: text});
const button = (text, onclick, cls='')=>el('button', {text: text, onclick: onclick, class: cls});
const buttons = (...items)=>el('div', {class: 'setup-buttons'}, items);
const swatch = (color)=>el('span', {class: 'color-bar', style: 'background:' + color});


function setStatus(text) {
    $id('setup-status').textContent = text;
}


function setFooter() {
    const footer = $id('setup-footer');
    footer.innerHTML = '';
    if (S && S.started && !busy)
        footer.appendChild(buttons(button('Exit wizard (discard changes)', whileLocked(exitWizard))));
}


function showBusy() {
    busy = true;
    stopKnobPolling();
    const container = $id('setup-wizard');
    container.innerHTML = '';
    container.appendChild(el('h2', {text: 'Setup in progress on another device'}));
    container.appendChild(p('The setup wizard is running on another device. Finish the setup there, or wait 2 minutes and refresh this page.'));
    container.appendChild(buttons(button('Refresh', ()=>location.reload())));
    setStatus('');
    setFooter();
}


/* ---------- navigation ---------- */

function isApplicable(step) {
    switch (step) {
        case 'calibration': return !S.outputsSkipped && hasRgb();
        case 'polarity': case 'mapping': case 'gate': case 'power': return !S.outputsSkipped;
        case 'knobs': return S.knobs.available.length > 0;
        case 'knobFunctions': return S.knobs.calibrated.length > 0;
        default: return true;
    }
}


function nextFrom(step) {
    let index = STEP_ORDER.indexOf(step);
    do index++; while (index < STEP_ORDER.length - 1 && !isApplicable(STEP_ORDER[index]));
    goTo(STEP_ORDER[index]);
}


function next() {
    nextFrom(S.step);
}


function goTo(step) {
    S.step = step;
    render();
}


function wizardButtons() {
    return [...$id('setup-wizard').querySelectorAll('button'), ...$id('setup-footer').querySelectorAll('button')];
}


/* Disables the (enabled) buttons until the promise resolves to true; nothing is enabled again after a re-render */
function lockButtonsUntil(ready) {
    const renderId = renderCounter;
    const locked = wizardButtons().filter((b)=>!b.disabled);
    let done = false;
    locked.forEach((b)=>{ b.disabled = true; });
    setTimeout(()=>{
        if (!done && renderId === renderCounter && $id('setup-status').textContent === '')
            setStatus('Waiting for the driver...');
    }, WAITING_MESSAGE_DELAY_MS);
    ready.then((ok)=>{
        done = true;
        if (renderId !== renderCounter) return;
        if ($id('setup-status').textContent === 'Waiting for the driver...')
            setStatus('');
        if (ok)
            locked.forEach((b)=>{ b.disabled = false; });
    });
}


/* runs an action (e.g. a request) with the buttons disabled - no double clicks */
function whileLocked(action) {
    return ()=>{
        const done = (async ()=>{
            try {
                await action();
            } catch {}
            return true;
        })();
        lockButtonsUntil(done);
        return done;
    };
}


function render() {
    if (busy) return;
    stopKnobPolling();
    renderCounter++;
    saveState();
    const container = $id('setup-wizard');
    container.innerHTML = '';
    const step = STEPS[S.step];
    stepReady = applyOutput();
    container.appendChild(el('h2', {text: step.title}));
    step.render(container);
    setFooter();
    lockButtonsUntil(stepReady);
}


async function exitWizard() {
    await stopCommunication();
    try {
        /* the unchanged configuration ends the direct mode on the device */
        await saveConfiguration(S.original);
    } catch {}
    clearState();
    skipSetupWizard();
    window.location = '/index.html';
}


/* ---------- steps ---------- */

const STEPS = {

    intro: {
        title: 'Welcome',
        render: (c)=>{
            c.appendChild(p('This is the first configuration of the LED driver. The wizard will guide you through the basic settings: the LED strip, the knobs, the default color and the Wi-Fi connection.'));
            c.appendChild(p('Nothing is saved until the last step.'));
            c.appendChild(buttons(button('Start', whileLocked(start), 'setup-big-button')));
            c.appendChild(buttons(
                button('Skip', ()=>{ skipSetupWizard(); window.location = '/index.html'; }),
                button('Skip and do not remind me again', whileLocked(dismiss))
            ));
        },
        output: ()=>null
    },

    stripType: {
        title: 'LED strip',
        render: (c)=>{
            c.appendChild(p('What kind of LED strip do you have?'));
            const choose = (type)=>{
                S.stripType = type;
                S.config.hardware.enableColorKnob = hasRgb();
                S.config.hardware.enableWhiteKnob = hasWhite();
                if (S.mappingPhase === 'check') goTo('mapping');
                else next();
            };
            c.appendChild(buttons(
                button('RGB (colors)', ()=>choose('rgb'), 'setup-big-button'),
                button('White', ()=>choose('white'), 'setup-big-button'),
                button('RGB + white (RGBW)', ()=>choose('rgbw'), 'setup-big-button')
            ));
        },
        output: ()=>({duty: [0, 0, 0, 0], invert: S.invert})
    },

    polarity: {
        title: 'LED strip connection',
        render: (c)=>{
            const phase = S.polarityPhase;
            if (phase === 'error') {
                c.appendChild(p('The LED strip does not light up in any of the tested states. It is probably connected incorrectly.', 'p-like setup-error'));
                c.appendChild(p('Check the connection: try to connect the strip the other way round, or press the connector firmly.'));
                c.appendChild(buttons(
                    button('Try again', ()=>{ S.polarityPhase = 'high'; render(); }, 'setup-big-button'),
                    button('Skip the LED strip setup', ()=>{ S.outputsSkipped = true; nextFrom('power'); })
                ));
                return;
            }
            if (phase === 'high')
                c.appendChild(p('Connect the LED strip to the driver (if it is not connected yet).'));
            c.appendChild(p('Is the LED strip lit now?'));
            const answer = (lit)=>{
                if (lit) {
                    /* lit with the high state on the pins = not inverted */
                    S.invert = phase === 'low';
                    S.config.hardware.invertOutputs = S.invert;
                    next();
                } else {
                    S.polarityPhase = phase === 'high' ? 'low' : 'error';
                    render();
                }
            };
            c.appendChild(buttons(
                button('Yes', ()=>answer(true), 'setup-big-button'),
                button('No', ()=>answer(false), 'setup-big-button')
            ));
        },
        output: ()=>{
            if (S.polarityPhase === 'high')
                return {duty: [LEDC_MAX_DUTY, LEDC_MAX_DUTY, LEDC_MAX_DUTY, LEDC_MAX_DUTY], invert: false};
            return {duty: [0, 0, 0, 0], invert: false};
        }
    },

    mapping: {
        title: 'LED strip colors',
        render: (c)=>{
            if (S.mappingPhase === 'check') {
                renderMappingCheck(c);
                return;
            }
            const index = S.mappingIndex;
            c.appendChild(p('Output ' + (index + 1) + ' of 4 is turned on. What color is the LED strip now?'));
            const choose = (channel)=>{
                S.mappingResult[index] = channel;
                if (index < 3) {
                    S.mappingIndex++;
                } else {
                    S.mapping = S.mappingResult.slice();
                    S.mapping.forEach((channel, i)=>{
                        S.config.hardware.transistorConfiguration['output ' + i] = channel;
                    });
                    S.mappingPhase = 'check';
                }
                render();
            };
            const options = [CHANNEL_WHITE, CHANNEL_RED, CHANNEL_GREEN, CHANNEL_BLUE, CHANNEL_OFF].map((channel)=>
                button('', ()=>choose(channel), 'setup-big-button setup-color-button')
            );
            options.forEach((btn, i)=>{
                const channel = [CHANNEL_WHITE, CHANNEL_RED, CHANNEL_GREEN, CHANNEL_BLUE, CHANNEL_OFF][i];
                btn.appendChild(swatch(CHANNEL_COLORS[channel]));
                btn.appendChild(document.createTextNode(' ' + CHANNEL_LABELS[channel]));
            });
            c.appendChild(buttons(...options));
            if (index > 0)
                c.appendChild(buttons(button('Back', ()=>{ S.mappingIndex--; render(); })));
        },
        output: ()=>{
            if (S.mappingPhase === 'check')
                return {duty: [0, 0, 0, 0], invert: S.invert};
            const duty = [0, 0, 0, 0];
            duty[S.mappingIndex] = LEDC_MAX_DUTY;
            return {duty: duty, invert: S.invert};
        }
    },

    gate: {
        title: 'Gate loading time (optional)',
        render: (c)=>{
            const gate = S.gate;
            if (gate.phase === 'error') {
                c.appendChild(p('The gate loading time would be longer than ' + GATE_MAX_TIME_US + ' µs. This indicates a problem with the driver or with the connection of the LED strip.', 'p-like setup-error'));
                c.appendChild(buttons(
                    button('Start over', ()=>{ S.gate = newGateState(); render(); }, 'setup-big-button'),
                    button('Skip (set 0)', ()=>{ S.config.hardware.gateLoadingTime = 0; next(); })
                ));
                return;
            }
            c.appendChild(p('The LED strip is now driven with very short pulses. Look closely at the strip (it is easier in a dark room).'));
            c.appendChild(p('Do you see any light on the LED strip, for example single sparkles?'));
            c.appendChild(p('Test value: ' + gate.duty + ' / ' + LEDC_MAX_DUTY + ' (' + round(gateTime(gate.duty), 3) + ' µs)', 'p-like info-div'));
            c.appendChild(buttons(
                button('Yes, I see light', ()=>gateAnswer(true), 'setup-big-button'),
                button('No, it is dark', ()=>gateAnswer(false), 'setup-big-button')
            ));
            c.appendChild(buttons(button('Skip this step', next)));
        },
        output: ()=>({
            duty: S.mapping.map((channel)=>channel < CHANNEL_OFF ? S.gate.duty : 0),
            invert: S.invert,
            frequency: GATE_TEST_FREQUENCY
        })
    },

    calibration: {
        title: 'White balance (optional)',
        render: (c)=>{
            const cal = S.calibration;
            c.appendChild(p('The LED strip should now be white - only the color channels are used. Look at the beginning of the strip. What color do you see?'));
            c.appendChild(buttons(button('White (perfect)', ()=>{
                setScalingArray(cal.scale.concat([scalingArray()[CHANNEL_WHITE]]));
                next();
            }, 'setup-big-button')));
            c.appendChild(buttons(...TINTS.map((tint)=>{
                const btn = button('', ()=>applyTint(tint), 'setup-color-button');
                btn.appendChild(swatch(tint.color));
                btn.appendChild(document.createTextNode(' ' + tint.label));
                return btn;
            })));
            c.appendChild(p('Red: ' + round(cal.scale[0], 3) + ', green: ' + round(cal.scale[1], 3) + ', blue: ' + round(cal.scale[2], 3) + ' (correction step: ' + round(cal.step * 100, 1) + '%)', 'p-like info-div'));
            const controls = [];
            if (cal.history.length)
                controls.push(button('Undo', ()=>{ Object.assign(cal, cal.history.pop()); render(); }));
            controls.push(button('Reset', ()=>{ S.calibration = newCalibrationState(true); render(); }));
            controls.push(button('Skip this step', next));
            c.appendChild(buttons(...controls));
        },
        output: ()=>{
            const scale = S.calibration.scale;
            return {duty: dutyForLevels([TEST_LEVEL * scale[0], TEST_LEVEL * scale[1], TEST_LEVEL * scale[2], 0]), invert: S.invert};
        }
    },

    power: {
        title: 'Power supply',
        render: (c)=>{
            c.appendChild(p('Is the power supply strong enough for the whole LED strip?'));
            c.appendChild(p('The power of an LED strip is usually given in watts per meter - multiply it by the length of the strip and compare the result with the power of the power supply.', 'p-like info-div'));
            c.appendChild(buttons(button('Yes', next, 'setup-big-button')));
            c.appendChild(p('No, limit the power of the LED strip to:'));
            c.appendChild(buttons(...POWER_LIMITS.map((limit)=>button(Math.round(limit * 100) + '%', ()=>{
                limitPower(limit);
                next();
            }))));
            c.appendChild(p('Current maximum power: ' + Math.round(currentPower() * 100) + '%', 'p-like info-div'));
        }
    },

    knobs: {
        title: 'Knobs',
        render: renderKnobStep,
        output: ()=>scaledOutput(TEST_LEVEL)
    },

    knobFunctions: {
        title: 'Knob functions',
        render: (c)=>{
            const count = S.knobs.calibrated.length;
            const [usable, options] = knobOptions(count);
            if (count > 1)
                c.appendChild(p('Knob 1 is the first knob you have set up, knob 2 the second one, and so on.'));
            if (usable < count)
                c.appendChild(p('With this LED strip ' + (usable === 1 ? 'only one knob is' : 'only ' + usable + ' knobs are') + ' used. The other knobs will not work.'));
            c.appendChild(p('How should the knobs work?'));
            if (S.knobOption === null || S.knobOption >= options.length)
                S.knobOption = 0;
            const list = el('div', {class: 'p-like setup-options'});
            options.forEach((option, i)=>{
                const id = 'knob-option-' + i;
                const input = el('input', {type: 'radio', name: 'knob-option', id: id, checked: i === S.knobOption});
                input.addEventListener('change', ()=>{ S.knobOption = i; saveState(); });
                list.appendChild(el('div', {}, [input, el('label', {htmlFor: id, text: option.label})]));
            });
            c.appendChild(list);
            c.appendChild(buttons(button('Next', ()=>{
                applyKnobOption(options[S.knobOption], usable);
                next();
            }, 'setup-big-button')));
        }
    },

    defaultColor: {
        title: 'Default color',
        render: (c)=>{
            const knobsAvailable = S.knobs.calibrated.length > 0 || (S.knobs.available.length > 0 && !S.knobsVisited);
            c.appendChild(p('What should the LED strip show after the driver is turned on?'));
            if (S.defaultColor.mode === 'knobs' && !knobsAvailable)
                S.defaultColor.mode = 'black';
            const modes = [];
            if (knobsAvailable) modes.push(['knobs', 'The color set by the knobs']);
            modes.push(['black', 'Nothing (the strip is off)']);
            modes.push(['color', 'A selected color']);
            const list = el('div', {class: 'p-like setup-options'});
            const pickerDiv = el('div', {class: 'p-like'});
            const updatePicker = ()=>{
                pickerDiv.style.display = S.defaultColor.mode === 'color' ? '' : 'none';
            };
            modes.forEach(([mode, label])=>{
                const id = 'default-color-' + mode;
                const input = el('input', {type: 'radio', name: 'default-color', id: id, checked: S.defaultColor.mode === mode});
                input.addEventListener('change', ()=>{ S.defaultColor.mode = mode; updatePicker(); saveState(); });
                list.appendChild(el('div', {}, [input, el('label', {htmlFor: id, text: label})]));
            });
            c.appendChild(list);
            colorPicker.color = S.defaultColor.color;
            pickerDiv.appendChild(colorPicker);
            c.appendChild(pickerDiv);
            updatePicker();
            const animation = el('input', {type: 'checkbox', id: 'default-animation', checked: S.defaultColor.animation});
            animation.addEventListener('change', ()=>{ S.defaultColor.animation = animation.checked; saveState(); });
            c.appendChild(el('div', {class: 'p-like'}, [animation, el('label', {htmlFor: 'default-animation', text: 'Animation (slight random changes of the color)'})]));
            c.appendChild(buttons(
                button('Next', ()=>{ applyDefaultColor(); next(); }, 'setup-big-button'),
                button('Skip', ()=>{ skipDefaultColor(knobsAvailable); next(); })
            ));
        }
    },

    hostname: {
        title: 'Name in the network',
        render: (c)=>{
            const input = el('input', {value: S.hostname, class: 'setup-input'});
            const address = p('');
            const updateAddress = ()=>{
                S.hostname = input.value.trim();
                address.textContent = 'The driver will be available in your Wi-Fi network at: http://' + S.hostname + '.local';
            };
            input.addEventListener('input', updateAddress);
            c.appendChild(p('Name of the driver:'));
            c.appendChild(input);
            c.appendChild(address);
            c.appendChild(p('If your device cannot open .local addresses, you can find the IP address of the driver in the settings of your router.', 'p-like info-div'));
            updateAddress();
            c.appendChild(buttons(button('Next', whileLocked(async ()=>{
                updateAddress();
                const result = await validateWizardJson(S.hostname, 'hostname-string');
                if (result === null)
                    return;
                if (result.status !== 'ok') {
                    setStatus('Invalid name: use 4-64 letters, digits and hyphens (a hyphen cannot be the first or the last character).');
                    return;
                }
                setStatus('');
                S.config.wifi.hostname = S.hostname;
                next();
            }), 'setup-big-button')));
        }
    },

    wifi: {
        title: 'Wi-Fi network',
        render: (c)=>{
            c.appendChild(p('Select your Wi-Fi network:'));
            const ssidInput = el('input', {value: S.wifi.ssid, class: 'setup-input'});
            const list = el('div', {class: 'p-like setup-options'});
            if (S.networks.length === 0)
                list.appendChild(p('No networks were found when the driver started.', 'info-div'));
            S.networks.forEach((ssid, i)=>{
                const id = 'network-' + i;
                const input = el('input', {type: 'radio', name: 'network', id: id, checked: S.wifi.ssid === ssid});
                input.addEventListener('change', ()=>{ ssidInput.value = ssid; });
                list.appendChild(el('div', {}, [input, el('label', {htmlFor: id, text: ssid})]));
            });
            c.appendChild(list);
            c.appendChild(p('If your network is not on the list, you can also type its name manually (as for a hidden network).'));
            c.appendChild(el('div', {class: 'p-like'}, [el('span', {text: 'Network name: '}), ssidInput]));
            const passwordInput = el('input', {value: S.wifi.password, class: 'setup-input masked'});
            const show = el('input', {type: 'checkbox', id: 'show-wifi-password'});
            show.addEventListener('change', ()=>passwordInput.classList.toggle('masked', !show.checked));
            c.appendChild(el('div', {class: 'p-like'}, [el('span', {text: 'Password: '}), passwordInput]));
            c.appendChild(el('div', {}, [show, el('label', {htmlFor: 'show-wifi-password', text: 'Show password'})]));
            c.appendChild(p('The password cannot be checked now - the driver connects to the network after the restart.', 'p-like info-div'));
            c.appendChild(buttons(
                button('Next', whileLocked(async ()=>{
                    const ssid = ssidInput.value;
                    S.wifi = {ssid: ssid, password: passwordInput.value};
                    saveState();
                    if (ssid.trim() === '') {
                        setStatus('Enter the network name or skip this step.');
                        return;
                    }
                    const entry = {ssid: ssid, password: passwordInput.value, hidden: !S.networks.includes(ssid), periodic_scan: false};
                    const result = await validateWizardJson(entry, 'wifi-entry');
                    if (result === null)
                        return;
                    if (result.status !== 'ok') {
                        setStatus('Invalid network name or password (the password must have 8-63 characters, or be empty for an open network).');
                        return;
                    }
                    setStatus('');
                    S.config.wifi.sta_priority = [entry];
                    S.config.wifi.access_point.enabled = true;
                    S.config.wifi.access_point.periodic_scan = true;
                    S.config.wifi.periodic_scan_time = 120;
                    S.wifiSelected = ssid;
                    next();
                }), 'setup-big-button'),
                button('Skip (keep the current Wi-Fi settings)', ()=>{
                    S.config.wifi.sta_priority = clone(S.original.wifi.sta_priority);
                    S.config.wifi.access_point.enabled = S.original.wifi.access_point.enabled;
                    S.config.wifi.access_point.periodic_scan = S.original.wifi.access_point.periodic_scan;
                    S.config.wifi.periodic_scan_time = S.original.wifi.periodic_scan_time;
                    S.wifiSelected = null;
                    setStatus('');
                    next();
                })
            ));
        }
    },

    apPassword: {
        title: 'Access point password (optional)',
        render: (c)=>{
            const ap = S.config.wifi.access_point;
            if (S.wifiSelected !== null)
                c.appendChild(p('The driver turns on its own access point "' + ap.ssid + '" only when the network "' + S.wifiSelected + '" is not available.'));
            else
                c.appendChild(p('The driver can work as an access point "' + ap.ssid + '" (when it is not connected to any of the configured Wi-Fi networks).'));
            if (S.original.wifi.access_point.password === 'ledDriver')
                c.appendChild(p('The access point uses the default password, which is known to everyone who has such a driver. It is recommended to change it.'));
            const input = el('input', {value: ap.password, class: 'setup-input masked'});
            const show = el('input', {type: 'checkbox', id: 'show-ap-password'});
            show.addEventListener('change', ()=>input.classList.toggle('masked', !show.checked));
            c.appendChild(el('div', {class: 'p-like'}, [el('span', {text: 'Password: '}), input]));
            c.appendChild(el('div', {}, [show, el('label', {htmlFor: 'show-ap-password', text: 'Show password'})]));
            c.appendChild(buttons(
                button('Change the password', ()=>{
                    if (input.value.length < 8 || input.value.length > 63) {
                        setStatus('The password must have 8-63 characters.');
                        return;
                    }
                    setStatus('');
                    ap.password = input.value;
                    next();
                }, 'setup-big-button'),
                button('Keep the current password', ()=>{
                    ap.password = S.original.wifi.access_point.password;
                    setStatus('');
                    next();
                })
            ));
        }
    },

    finish: {
        title: 'That is all',
        render: (c)=>{
            if (S.finished) {
                renderFinished(c);
                return;
            }
            c.appendChild(p('The configuration is ready. Nothing has been saved yet.'));
            const summary = el('ul', {class: 'p-like'});
            summaryLines().forEach((line)=>summary.appendChild(el('li', {text: line})));
            c.appendChild(summary);
            afterRestartInfo().forEach((text)=>c.appendChild(p(text)));
            c.appendChild(buttons(button('Save and restart', whileLocked(saveAndRestart), 'setup-big-button')));
            c.appendChild(buttons(
                button('Download configuration', ()=>downloadJsonData(finalConfiguration(), 'config.json')),
                button('Copy configuration to clipboard', ()=>copyJsonToClipboard(finalConfiguration()))
            ));
            c.appendChild(p('The exported configuration contains the Wi-Fi passwords as plain text.', 'p-like info-div'));
        }
    }
};


/* ---------- step logic ---------- */

function newGateState() {
    return {phase: 'search', duty: 1, dark: 0, lit: null};
}


/* gate loading time [us] equivalent to the duty at the test frequency (the device uses LEDC_PERIOD-1 = 2047 as the full period) */
function gateTime(duty) {
    return duty * 1e6 / (LEDC_MAX_DUTY * GATE_TEST_FREQUENCY);
}


function finishGate(litDuty) {
    S.config.hardware.gateLoadingTime = litDuty <= 1 ? 0 : round(gateTime(litDuty), 2);
    next();
}


/* Doubling (d = 2d + 1) until the light appears, then bisection between the last dark and the first lit value */
function gateAnswer(lit) {
    const gate = S.gate;
    if (lit) {
        gate.lit = gate.duty;
        if (gate.duty <= 1) return finishGate(gate.duty);
        gate.phase = 'bisect';
    } else {
        gate.dark = gate.duty;
        if (gate.phase === 'search') {
            if (gate.duty >= GATE_MAX_DUTY) {
                gate.phase = 'error';
                return render();
            }
            gate.duty = Math.min(2 * gate.duty + 1, GATE_MAX_DUTY);
            return render();
        }
    }
    if (gate.lit - gate.dark <= 1)
        return finishGate(gate.lit);
    gate.duty = Math.floor((gate.lit + gate.dark) / 2);
    render();
}


function newCalibrationState(fresh=false) {
    let scale = fresh ? [1, 1, 1] : scalingArray().slice(0, 3);
    const max = Math.max(...scale);
    scale = max > 0 ? scale.map((s)=>s / max) : [1, 1, 1];
    return {scale: scale, step: CALIBRATION_FIRST_STEP, direction: null, history: []};
}


/* The step is halved (down to 2%) when the correction goes against the previous one */
function applyTint(tint) {
    const cal = S.calibration;
    cal.history.push({scale: cal.scale.slice(), step: cal.step, direction: cal.direction});
    const direction = [0, 1, 2].map((c)=>(tint.reduce.includes(c) ? 1 : 0) - tint.reduce.length / 3);
    if (cal.direction !== null) {
        const dot = direction.reduce((sum, d, c)=>sum + d * cal.direction[c], 0);
        if (dot < 0)
            cal.step = Math.max(cal.step / 2, CALIBRATION_MIN_STEP);
    }
    cal.direction = direction;
    const scale = cal.scale.map((s, c)=>tint.reduce.includes(c) ? s * (1 - cal.step) : s);
    const max = Math.max(...scale);
    cal.scale = scale.map((s)=>s / max);
    render();
}


/* weighted mean of the scaling of the present channels (the white channel counts three times) */
function currentPower() {
    const scaling = scalingArray();
    let sum = 0;
    let weights = 0;
    for (let c=0;c<4;c++) {
        if (!channelPresent(c)) continue;
        sum += POWER_WEIGHTS[c] * scaling[c];
        weights += POWER_WEIGHTS[c];
    }
    return weights ? sum / weights : 0;
}


function limitPower(limit) {
    const power = currentPower();
    if (power <= limit) return;
    const k = limit / power;
    setScalingArray(scalingArray().map((s)=>s * k));
}


function renderMappingCheck(c) {
    const found = new Set(S.mapping.filter((channel)=>channel !== CHANNEL_OFF));
    const expected = new Set([CHANNEL_RED, CHANNEL_GREEN, CHANNEL_BLUE, CHANNEL_WHITE].filter(channelPresent));
    const missing = [...expected].filter((channel)=>!found.has(channel));
    const unexpected = [...found].filter((channel)=>!expected.has(channel));
    if (missing.length === 0 && unexpected.length === 0) {
        S.mappingPhase = 'done';
        /* not from inside render() */
        setTimeout(()=>nextFrom('mapping'), 0);
        return;
    }
    const names = (list)=>list.map((channel)=>CHANNEL_LABELS[channel].toLowerCase()).join(', ');
    c.appendChild(p('The detected colors do not match the selected type of the LED strip (' + stripTypeLabel(S.stripType) + ').', 'p-like setup-error'));
    if (missing.length)
        c.appendChild(p('Not found: ' + names(missing) + '.'));
    if (unexpected.length)
        c.appendChild(p('Found, but not expected: ' + names(unexpected) + '.'));
    c.appendChild(buttons(
        button('Change the type of the LED strip', ()=>goTo('stripType')),
        button('Repeat the color test', ()=>{ S.mappingPhase = 'test'; S.mappingIndex = 0; render(); }),
        button('Ignore and continue', ()=>{ S.mappingPhase = 'done'; nextFrom('mapping'); })
    ));
}


/* ---------- knobs ---------- */

function knobCandidates() {
    const assigned = S.knobs.calibrated.map((knob)=>knob.pot);
    return S.knobs.available.filter((pot)=>!assigned.includes(pot));
}


function renderKnobStep(c) {
    const knobs = S.knobs;
    S.knobsVisited = true;
    const number = knobs.calibrated.length + 1;
    const phase = knobs.phase;

    if (phase === 'rangeError') {
        const pending = knobs.pending;
        c.appendChild(p('Knob ' + number + ': the difference between the left and the right position is too small (' + round(Math.abs(pending.right - pending.left), 3) + ').', 'p-like setup-error'));
        c.appendChild(p('Make sure that you have turned the knob fully in both directions.'));
        c.appendChild(buttons(
            button('Try again', ()=>{ knobs.phase = 'left'; render(); }, 'setup-big-button'),
            button('Ignore', ()=>{ acceptKnob(pending); render(); })
        ));
        return;
    }

    const texts = {
        left: 'Turn knob ' + number + ' fully to the left.',
        right: 'Turn knob ' + number + ' fully to the right.',
        middle: 'Set knob ' + number + ' to about the middle position (it does not have to be exact).'
    };
    c.appendChild(p(texts[phase]));

    /* live readings of the knobs which have not been set up yet */
    const pots = phase === 'middle' ? [knobs.pending.pot] : knobCandidates();
    const bars = pots.map(()=>el('progress', {max: 1, value: 0, class: 'setup-knob-bar'}));
    c.appendChild(el('div', {class: 'p-like'}, bars));
    /* only after the driver has set the light of this step - one request at a time */
    const renderId = renderCounter;
    stepReady.then((ok)=>{
        if (ok && renderId === renderCounter && knobPoller === null)
            knobPoller = startKnobPolling((data)=>{
                pots.forEach((pot, i)=>{ bars[i].value = data.last[pot]; });
            });
    });

    const okButton = button('OK', whileLocked(()=>knobOk(okButton)), 'setup-big-button');
    const items = [okButton];
    if (phase !== 'middle')
        items.push(button('There are no more knobs', finishKnobs));
    c.appendChild(buttons(...items));
}


async function knobOk(okButton) {
    const knobs = S.knobs;
    okButton.textContent = 'Measuring...';
    await stopKnobPolling();
    try {
        if (knobs.phase === 'left') {
            knobs.left = (await measureKnobs(400)).mean;
            knobs.phase = 'right';
        } else if (knobs.phase === 'right') {
            const right = (await measureKnobs(400)).mean;
            const left = knobs.left;
            /* the knob which has changed the most between the left and the right position */
            let best = null;
            for (const pot of knobCandidates())
                if (best === null || Math.abs(right[pot] - left[pot]) > Math.abs(right[best] - left[best]))
                    best = pot;
            if (best === null)
                return finishKnobs();
            const pending = {pot: best, left: left[best], right: right[best]};
            if (Math.abs(pending.right - pending.left) < KNOB_MIN_RANGE) {
                knobs.pending = pending;
                knobs.phase = 'rangeError';
            } else {
                acceptKnob(pending);
            }
        } else if (knobs.phase === 'middle') {
            const data = await measureKnobs(1000);
            const pending = knobs.pending;
            knobs.calibrated.push({
                pot: pending.pot,
                min: Math.min(pending.left, pending.right),
                max: Math.max(pending.left, pending.right),
                inverted: pending.right < pending.left,
                deviation: data.deviation[pending.pot]
            });
            knobs.pending = null;
            knobs.phase = 'left';
            if (knobCandidates().length === 0)
                return finishKnobs();
        }
    } catch {}
    render();
}


function acceptKnob(pending) {
    S.knobs.pending = pending;
    S.knobs.phase = 'middle';
}


function finishKnobs() {
    const calibrated = S.knobs.calibrated;
    const hardware = S.config.hardware;
    if (calibrated.length > 0) {
        /* one bias for all knobs: every knob has to reach both 0 and 1 */
        const deviation = Math.max(KNOB_LSB, ...calibrated.map((knob)=>knob.deviation));
        const margin = 3 * deviation + KNOB_LSB;
        hardware.bias.down = round(clamp(Math.max(...calibrated.map((knob)=>knob.min)) + margin, 0, 0.45), 4);
        hardware.bias.up = round(clamp(1 - Math.min(...calibrated.map((knob)=>knob.max)) + margin, 0, 0.45), 4);
        hardware.invertKnobs = [0, 1, 2, 3].map((pot)=>calibrated.some((knob)=>knob.pot === pot && knob.inverted));
        /* Noise reduction: exponential moving average with alpha = exp(-reduction) (knobs.cpp).
           Its output noise is deviation * sqrt(alpha / (2 - alpha)); it has to stay below
           knobActivateDelta / KNOB_NOISE_FACTOR. */
        const reductionFor = (delta)=>{
            const q = Math.pow(delta / (KNOB_NOISE_FACTOR * deviation), 2);
            return -Math.log(Math.min(1, 2 * q / (1 + q)));
        };
        let delta = hardware.knobActivateDelta;
        let reduction = reductionFor(delta);
        while (reduction > KNOB_MAX_NOISE_REDUCTION && delta < KNOB_MAX_ACTIVATE_DELTA - 1e-9) {
            delta = Math.min(round(delta + 0.01, 3), KNOB_MAX_ACTIVATE_DELTA);
            reduction = reductionFor(delta);
        }
        hardware.knobActivateDelta = round(delta, 3);
        hardware.knobsNoisesReduction = round(Math.max(reduction, 0), 2);
    }
    nextFrom('knobs');
}


/* the options for the largest number of knobs which has any option for this LED strip */
function knobOptions(count) {
    const available = (option)=>option.needs === 'rgb' ? hasRgb() : option.needs === 'white' ? hasWhite() : hasRgb() && hasWhite();
    for (let usable=count;usable>0;usable--) {
        const options = KNOB_OPTIONS.filter((option)=>option.count === usable && available(option));
        if (options.length)
            return [usable, options];
    }
    return [0, []];
}


function applyKnobOption(option, usable) {
    const pots = S.knobs.calibrated.slice(0, usable).map((knob)=>knob.pot);
    const configuration = {};
    KNOB_KEYS.forEach((key)=>{ configuration[key] = SOURCE_LOW; });
    Object.assign(configuration, option.map(pots));
    S.config.hardware.potentiometerConfiguration = configuration;
    S.config.channels.knobMode = option.mode;
}


/* ---------- default color ---------- */

function setDefaultAnimation(enabled) {
    const randomness = enabled ? 1 : 0;
    S.config.channels.defaultAnimation = -1;
    S.config.channels.defaultAnimationScaling = {
        speed: 1,
        transitionBalance: 0,
        colorRandomness: [randomness, randomness, randomness, randomness]
    };
}


function applyDefaultColor() {
    const channels = S.config.channels;
    const mode = S.defaultColor.mode;
    if (mode === 'knobs') {
        channels.defaultColorEnabled = false;
    } else if (mode === 'black') {
        channels.defaultColorEnabled = true;
        channels.defaultColor = {hue: 0, saturation: 0, value: 0, white: 0};
    } else {
        S.defaultColor.color = colorPicker.color;
        channels.defaultColorEnabled = true;
        channels.defaultColor = S.defaultColor.color;
    }
    setDefaultAnimation(S.defaultColor.animation);
}


function skipDefaultColor(knobsAvailable) {
    const channels = S.config.channels;
    channels.defaultColorEnabled = !knobsAvailable;
    if (!knobsAvailable)
        channels.defaultColor = {hue: 0, saturation: 0, value: 0, white: 0};
}


/* ---------- finish ---------- */

function finalConfiguration() {
    const configuration = clone(S.config);
    configuration.setup = {pending: false};
    return configuration;
}


function summaryLines() {
    const hardware = S.config.hardware;
    const lines = ['LED strip: ' + stripTypeLabel(S.stripType)];
    if (!S.outputsSkipped) {
        lines.push('Inverted outputs: ' + (hardware.invertOutputs ? 'yes' : 'no'));
        lines.push('Outputs: ' + S.mapping.map((channel, i)=>(i + 1) + ' - ' + CHANNEL_LABELS[channel].toLowerCase()).join(', '));
        lines.push('Gate loading time: ' + hardware.gateLoadingTime + ' µs');
        lines.push('Scaling: ' + CHANNEL_NAMES.slice(0, 4).map((name)=>name + ' ' + round(hardware.scaling[name], 3)).join(', '));
    }
    lines.push('Knobs: ' + S.knobs.calibrated.length);
    const channels = S.config.channels;
    const color = channels.defaultColor;
    const black = color.value === 0 && color.white === 0;
    lines.push('Default color: ' + (!channels.defaultColorEnabled ? 'from the knobs' : black ? 'off' : 'selected color'));
    lines.push('Animation: ' + (channels.defaultAnimationScaling.colorRandomness.some((r)=>r > 0) ? 'yes' : 'no'));
    lines.push('Name: ' + S.config.wifi.hostname);
    lines.push('Wi-Fi: ' + (S.wifiSelected !== null ? S.wifiSelected : 'unchanged'));
    return lines;
}


function afterRestartInfo() {
    const ap = S.config.wifi.access_point;
    if (S.wifiSelected === null)
        return ['After the restart the driver connects in the same way as before. Its name in the network: ' + S.config.wifi.hostname + '.local'];
    return [
        'After the restart connect this device to the network "' + S.wifiSelected + '" and open: http://' + S.config.wifi.hostname + '.local',
        'If the driver cannot connect to the network "' + S.wifiSelected + '", it switches to the access point mode: connect to the network "' + ap.ssid + '" and open http://' + ap.address
    ];
}


function newAddress() {
    return S.config.wifi.hostname + '.local/';
}


function renderFinished(c) {
    c.appendChild(p('The configuration has been saved and the driver is restarting.'));
    afterRestartInfo().forEach((text)=>c.appendChild(p(text)));
    const address = 'http://' + newAddress();
    const probeStatus = p('Looking for the driver at ' + address + ' ...', 'p-like info-div');
    probeStatus.id = 'setup-probe-status';
    c.appendChild(probeStatus);
    const open = button('Open the main page', ()=>{}, 'setup-big-button');
    const openDiv = buttons(open);
    openDiv.id = 'setup-open-main-page';
    openDiv.style.display = 'none';
    openDiv.button = open;
    c.appendChild(openDiv);
    c.appendChild(el('h3', {text: 'If the driver cannot be found'}));
    const hints = el('ul', {class: 'p-like'});
    [
        'Some devices need a while to find this address in the network - wait a moment and try again.',
        'A VPN or custom DNS settings on this device may prevent opening the driver by its address.',
        'Open the settings of your router, find the driver in the list of connected devices and open its IP address in the browser.',
        'To find the IP address you can also use an app which shows the mDNS devices in the network, e.g. "mDNS Discovery" (Android) or "Discovery - DNS-SD Browser" (iPhone). Look for the name ' + S.config.wifi.hostname + '.'
    ].forEach((text)=>hints.appendChild(el('li', {text: text})));
    if (location.protocol === 'https:')
        hints.appendChild(el('li', {text: 'This page is open over HTTPS. The driver uses a self-signed certificate, so the browser may not detect the driver at the new address automatically - try to open the address manually.'}));
    c.appendChild(hints);
}


/* One request at a time until the driver answers at its new address. The driver does not send CORS headers,
   so the response is opaque - any response means that the address works. */
async function probeNewAddress() {
    const address = newAddress();
    const address_http = 'http://' + address;
    const address_https = 'https://' + address;
    await sleep(PROBE_START_DELAY_MS);
    for (let i=0;true;i++) {
        const controller = new AbortController();
        const timeout = setTimeout(()=>controller.abort(), PROBE_TIMEOUT_MS);
        try {
            const test_address = (i % 2) ? address_http : address_https;
            await fetch(test_address + 'version_info.json?probe=' + Date.now(), {mode: 'no-cors', cache: 'no-store', signal: controller.signal});
            clearTimeout(timeout);
            const status = $id('setup-probe-status');
            const openDiv = $id('setup-open-main-page');
            if (status) status.textContent = 'The driver is available at ' + test_address;
            if (openDiv) {
                openDiv.button.onclick = () => { window.location = test_address + 'index.html'; };
                openDiv.style.display = '';
            }
            return;
        } catch {
            clearTimeout(timeout);
        }
        await sleep(PROBE_INTERVAL_MS);
    }
}


async function saveAndRestart() {
    await stopCommunication();
    try {
        await saveConfiguration(finalConfiguration());
    } catch (error) {
        setStatus('Saving failed: ' + error.message);
        stopping = false;
        return;
    }
    S.finished = true;
    S.started = false;
    render();
    clearState();
    /* the driver may restart before it answers - do not wait for the response */
    fetch('/restart').catch(()=>{});
    probeNewAddress();
}


/* ---------- start ---------- */

async function dismiss() {
    const configuration = clone(S.original);
    configuration.setup = {pending: false};
    try {
        await saveConfiguration(configuration);
    } catch (error) {
        setStatus('Saving failed: ' + error.message);
        return;
    }
    window.location = '/index.html';
}


async function start() {
    S.token = randomToken();
    try {
        const knobs = await getKnobs(true);
        S.knobs.available = [0, 1, 2, 3].filter((pot)=>knobs.enabled[pot]);
    } catch {
        return;
    }
    S.started = true;
    next();
}


function initialHostname(configuration, mac) {
    const hostname = configuration.wifi.hostname;
    if (hostname !== 'led-driver' || !mac)
        return hostname;
    /* several drivers in one network should not have the same name */
    return hostname + '-' + mac.split(':').slice(-2).join('');
}


function newState(configuration, mac, networks) {
    const hardware = configuration.hardware;
    const state = {
        started: false,
        finished: false,
        token: null,
        step: 'intro',
        original: clone(configuration),
        config: clone(configuration),
        stripType: hardware.enableColorKnob ? (hardware.enableWhiteKnob ? 'rgbw' : 'rgb') : 'white',
        invert: hardware.invertOutputs,
        outputsSkipped: false,
        polarityPhase: 'high',
        mapping: [0, 1, 2, 3].map((i)=>hardware.transistorConfiguration['output ' + i]),
        mappingResult: [CHANNEL_OFF, CHANNEL_OFF, CHANNEL_OFF, CHANNEL_OFF],
        mappingIndex: 0,
        mappingPhase: 'test',
        gate: newGateState(),
        calibration: null,
        knobs: {available: [], calibrated: [], phase: 'left', left: null, pending: null},
        knobsVisited: false,
        knobOption: null,
        defaultColor: {
            mode: configuration.channels.defaultColorEnabled ? 'color' : 'knobs',
            color: configuration.channels.defaultColor,
            animation: configuration.channels.defaultAnimationScaling.colorRandomness.some((r)=>r > 0)
        },
        hostname: initialHostname(configuration, mac),
        networks: networks,
        wifi: {ssid: '', password: ''},
        wifiSelected: null
    };
    return state;
}


async function fetchJson(url, fallback) {
    try {
        return await (await fetch(url)).json();
    } catch {
        return fallback;
    }
}


async function init() {
    S = loadState();
    if (S === null) {
        /* one request at a time */
        const configuration = await fetchJson('/config.json', null);
        const version = await fetchJson('/version_info.json', {});
        const networks = await fetchJson('/networks.json', []);
        if (configuration === null) {
            setStatus('Cannot read the configuration. Refresh the page.');
            return;
        }
        const uniqueNetworks = [...new Set((Array.isArray(networks) ? networks : []).filter((ssid)=>typeof ssid === 'string' && ssid.length > 0))];
        S = newState(configuration, version.mac, uniqueNetworks);
        S.calibration = newCalibrationState();
    }
    render();
    /* the schema (validation of the hostname and the Wi-Fi network) right after the first step is shown,
       queued with the output requests - one request at a time (on an error the validation downloads it again) */
    const schemaLoaded = outputChain.then(()=>prefetchJsonSchema());
    outputChain = schemaLoaded;
    await schemaLoaded;
}


/* only when nothing else has been sent recently (the knob poller keeps the session alive by itself);
   queued with the output requests, so that they are never sent in parallel */
setInterval(()=>{
    if (S && S.started && !busy && !stopping && knobPoller === null && pendingRequests === 0 && Date.now() - lastRequestAt > KEEPALIVE_INTERVAL_MS / 2)
        outputChain = outputChain.then(()=>getKnobs(false)).catch(()=>false);
}, KEEPALIVE_INTERVAL_MS);


/* The device restores the normal mode after 90 s without requests (e.g. a dimmed phone) - continue where it was.
   The buttons wait until the driver shows the output of the step again. */
document.addEventListener('visibilitychange', ()=>{
    if (document.hidden || !S || !S.started || busy || stopping)
        return;
    if (knobPoller !== null) {
        /* the knob step has no inputs to lose - render it again (stops the poller first) */
        lastOutput = null;
        render();
    } else {
        lockButtonsUntil(applyOutput(true));
    }
});


/* the version check only once, after the initial requests (no parallel requests in the wizard) */
init().then(()=>initUpdateChecker(false));
