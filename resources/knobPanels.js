"use strict";

/* Radius of the knobs, so that all visible knobs fit into the width of the parent and into the height
   of the viewport below the top of the parent. The viewport height is used instead of the parent height,
   because the parent grows with its content (no feedback loop between the size of the knobs and the parent).
   The canvas of a knob is 2.5 * radius wide and high; the white knob is always in its own row. */
function defaultResizeFunction(parent) {
    const colorKnobs = config.hardware.enableColorKnob ? 3 : 0;
    const whiteKnobs = config.hardware.enableWhiteKnob ? 1 : 0;
    const bodyMarginBottom = 8;
    const width = parent.clientWidth;
    const top = parent.getBoundingClientRect().top + window.scrollY;
    /* html has height: 100vh - unlike window.innerHeight it does not change when a mobile browser hides its toolbar */
    const viewportHeight = document.documentElement.getBoundingClientRect().height;
    const height = Math.max(viewportHeight - top - bodyMarginBottom, 64);
    let size = 0;
    for (let columns = 1; columns <= Math.max(colorKnobs, 1); columns++) {
        const rows = Math.max(Math.ceil(colorKnobs / columns) + whiteKnobs, 1);
        size = Math.max(size, Math.min(width / columns, height / rows));
    }
    return Math.max(Math.floor(0.98 * size / 2.5) - 1, 8);
}


function createTriColorPanel(parent, visible, converter, ranges=[1, 1, 1], gradientParts=12, setEvent=()=>{}, defaults=[0, 0, 0], resizeFunction=defaultResizeFunction) {

    const mainDiv = document.createElement('div');
    mainDiv.className = 'knob-div';
    if (!visible) mainDiv.style.display = 'none';

    const knobs = [null, null, null];

    let lastRay = null;
    const resize = ()=>{
        const ray = resizeFunction(parent);
        if (ray === lastRay) return;
        lastRay = ray;
        for (let i=0;i<3;i++)
            knobs[i].setSize(ray, ray / 4, ray / 3);
    };

    for (let i=0;i<3;i++) {
        const knob = new Knob();
        knob.minValue = 0;
        knob.maxValue = ranges[i];
        knob.value = defaults[i];
        knobs[i] = knob;
    }
    resize();
    window.addEventListener('resize', resize);

    const setGradients = async function() {
        const channels = knobs.map((knob)=>knob.value);
        for (let i=0;i<3;i++) {
            let gradient = [];
            let channelsCopy = channels.slice();
            for (let j=0;j<gradientParts;j++) {
                channelsCopy[i] = j * ranges[i] / (gradientParts - 1);
                gradient.push(converter(...channelsCopy));
            }
            for (let j=0;j<gradientParts;j++)
                if (gradient[j] instanceof Promise)
                    gradient[j] = await gradient[j];
            knobs[i].gradient = gradient.map((color)=>color.map((x)=>255*x));
        }
        setEvent(channels);
    };

    setGradients();

    for (let i=0;i<3;i++) {
        knobs[i].onChangeValue = setGradients;
        mainDiv.appendChild(knobs[i]);
    }

    parent.appendChild(mainDiv);
    const functions = {
        set: function(channels) {
            for (let i=0;i<3;i++)
                knobs[i].value = channels[i];
        },
        get: ()=>knobs.map((knob)=>knob.value)
    };
    mainDiv.state = functions;
    return functions;
}


function createWhiteKnob(parent, visible=true, changeEvent=()=>{}, resizeFunction=defaultResizeFunction) {
    const wDiv = document.createElement('div');
    if (!visible) wDiv.style.display = 'none';
    wDiv.className = 'knob-div';
    const whiteKnob = new Knob();
    whiteKnob.onChangeValue = changeEvent;
    let lastRay = null;
    const resize = ()=>{
        const ray = resizeFunction(parent);
        if (ray === lastRay) return;
        lastRay = ray;
        whiteKnob.setSize(ray, ray / 4, ray / 3);
    };
    resize();
    window.addEventListener('resize', resize);
    whiteKnob.maxValue = 1;
    whiteKnob.gradient = [[0,0,0], [255,255,255]];
    whiteKnob.value = 0;
    wDiv.appendChild(whiteKnob);
    parent.appendChild(wDiv);

    const functions = {
        set: (value)=>{
            whiteKnob.value = value;
        },
        get: ()=>whiteKnob.value
    };
    wDiv.state = functions;
    return functions;
}
