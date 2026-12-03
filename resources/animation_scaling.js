"use strict";

// Sliders for the animation modifiers (speed, transition speed, color randomness scale).
// The speed sliders use a logarithmic scale, so 1 is not squeezed to the left edge.

const ANIMATION_SPEED_MIN = 0.1;
const ANIMATION_SPEED_MAX = 5;
const ANIMATION_RANDOMNESS_MAX = 5;

const ANIMATION_SCALING_DEFAULT = {speed: 1, transitionSpeed: 1, colorRandomness: [1, 1, 1, 1]};
const ANIMATION_SCALING_ZERO = {speed: 1, transitionSpeed: 1, colorRandomness: [0, 0, 0, 0]};

const ANIMATION_SCALING_SLIDERS = [
    {name: 'speed', label: 'Animation speed', group: 'time', logarithmic: true},
    {name: 'transitionSpeed', label: 'Transition speed', group: 'time', logarithmic: true},
    {name: 'hue', label: 'Hue randomness', group: 'color', channel: 0},
    {name: 'saturation', label: 'Saturation randomness', group: 'color', channel: 1},
    {name: 'value', label: 'Value randomness', group: 'color', channel: 2},
    {name: 'white', label: 'White randomness', group: 'white', channel: 3}
];


function roundScaling(value, min, max) {
    value = Math.round(value * 1000) / 1000;
    return Math.min(Math.max(value, min), max);
}


function createScalingSlider(description, onInput) {
    const input = $new('input');
    input.type = 'range';
    input.className = 'animation-scaling-input';
    const valueSpan = $new('span');
    valueSpan.className = 'animation-scaling-value';
    const min = description.logarithmic ? ANIMATION_SPEED_MIN : 0;
    const max = description.logarithmic ? ANIMATION_SPEED_MAX : ANIMATION_RANDOMNESS_MAX;
    if (description.logarithmic) {
        input.min = Math.log(min);
        input.max = Math.log(max);
        input.step = 'any';
    } else {
        input.min = min;
        input.max = max;
        input.step = '0.01';
    }
    // the exact value is kept separately, so set() followed by get() returns the same number
    let value = 1;
    const showValue = ()=>{ valueSpan.textContent = '×' + value.toFixed(2); };
    const slider = {
        description: description,
        input: input,
        valueSpan: valueSpan,
        get: ()=>value,
        set: (newValue)=>{
            value = roundScaling(Number(newValue), min, max);
            input.value = description.logarithmic ? Math.log(value) : value;
            showValue();
        }
    };
    input.addEventListener('input', ()=>{
        const position = Number(input.value);
        value = roundScaling(description.logarithmic ? Math.exp(position) : position, min, max);
        showValue();
        onInput();
    });
    slider.set(1);
    return slider;
}


/* layout "rows" - one horizontal slider per row (main page);
   layout "groups" - raw-color-picker like inputs, time settings in the first row, colors in the second */
function createAnimationScalingPanel(parent, layout = 'rows', onInput = ()=>{}) {
    const sliders = ANIMATION_SCALING_SLIDERS.map((description)=>createScalingSlider(description, ()=>onInput()));
    const elements = [];

    if (layout === 'rows') {
        const table = $new('table');
        table.className = 'animation-scaling-rows';
        for (const slider of sliders) {
            const tr = $new('tr');
            let td = $new('td');
            td.textContent = slider.description.label;
            tr.appendChild(td);
            td = $new('td');
            td.appendChild(slider.input);
            tr.appendChild(td);
            td = $new('td');
            td.appendChild(slider.valueSpan);
            tr.appendChild(td);
            table.appendChild(tr);
            elements.push(tr);
        }
        parent.appendChild(table);
    } else {
        const rows = {time: $new('div'), color: $new('div')};
        for (const slider of sliders) {
            const table = $new('table');
            let tr = $new('tr');
            let td = $new('td');
            td.textContent = slider.description.label + ' ';
            td.appendChild(slider.valueSpan);
            tr.appendChild(td);
            table.appendChild(tr);
            tr = $new('tr');
            td = $new('td');
            td.appendChild(slider.input);
            tr.appendChild(td);
            table.appendChild(tr);
            rows[slider.description.group === 'time' ? 'time' : 'color'].appendChild(table);
            elements.push(table);
        }
        parent.appendChild(rows.time);
        parent.appendChild(rows.color);
    }
    parent.classList.add('like-color-picker');

    const byName = {};
    sliders.forEach((slider)=>{ byName[slider.description.name] = slider; });

    const panel = {
        get: ()=>({
            speed: byName.speed.get(),
            transitionSpeed: byName.transitionSpeed.get(),
            colorRandomness: sliders.filter((slider)=>slider.description.channel !== undefined).map((slider)=>slider.get())
        }),
        set: (scaling)=>{
            byName.speed.set(scaling.speed);
            byName.transitionSpeed.set(scaling.transitionSpeed);
            for (const slider of sliders)
                if (slider.description.channel !== undefined)
                    slider.set(scaling.colorRandomness[slider.description.channel]);
        },
        // hide the randomness of channels that are disabled (like the virtual knobs)
        setChannelsVisibility: (colorEnabled, whiteEnabled)=>{
            sliders.forEach((slider, i)=>{
                const group = slider.description.group;
                const visible = group === 'time' || (group === 'color' && colorEnabled) || (group === 'white' && whiteEnabled);
                elements[i].style.display = visible ? '' : 'none';
            });
        }
    };
    parent.scaling = panel;
    return panel;
}


async function getAnimationScaling() {
    const response = await fetch('/animation_scaling.json');
    return await response.json();
}


async function setAnimationScaling(scaling) {
    const response = await fetch('/animation_scaling.json', {
        method: 'POST',
        headers: {"Content-Type": "application/json"},
        body: JSON.stringify(scaling)
    });
    return await response.json();
}
