"use strict";


const maxStageCount = 16;
const maxNextStagesCount = 16;


/* Loading blocks only the list of animations (the menu and the buttons Stop / Default animation still work),
   saving blocks the whole page: leaving it would cancel the request */
const animationsArea = $id('animations-area');
const LOADING_MESSAGE = 'Loading the animations...';
setInterfaceLock(animationsArea, LOADING_MESSAGE);


/* No fallback to /default_animations.json: Save would replace the animations of the device with the defaults */
function fetchAnimations() {
    return fetchJsonArray('/animations.json');
}


/* after the configuration - one request at a time */
const animationsPromise = configPromise.then(()=>loadUntilReachable(fetchAnimations));
/* the schema (import of animations and stages) right after the data of the page, then the version check */
prefetchJsonSchema(animationsPromise).then(()=>initUpdateChecker());


function saveStage(stageDiv) {
    const inputs = stageDiv.getInputs();
    return {
        fade_in_ms: Number(inputs.fade_in_ms.value),
        fade_in_randomness: Number(inputs.fade_in_randomness.value),
        period_ms: Number(inputs.period_ms.value),
        period_randomness: Number(inputs.period_randomness.value),
        use_white: inputs.use_white.checked,
        base_color: [
            Number(inputs.base_color_hue_input.value),
            Number(inputs.base_color_saturation_input.value),
            Number(inputs.base_color_value_input.value),
            Number(inputs.base_color_white_input.value)
        ],
        color_randomness: [
            Number(inputs.color_randomness_hue.value),
            Number(inputs.color_randomness_saturation.value),
            Number(inputs.color_randomness_value.value),
            Number(inputs.color_randomness_white.value)
        ],
        next_stages: stageDiv.nextStagesDiv.getValues()
    };
}


function loadStage(stageDiv, data) {
    const inputs = stageDiv.getInputs();
    inputs.fade_in_ms.value = data.fade_in_ms;
    inputs.fade_in_randomness.value = data.fade_in_randomness;
    inputs.period_ms.value = data.period_ms;
    inputs.period_randomness.value = data.period_randomness;
    inputs.use_white.checked = data.use_white;
    inputs.base_color_hue_input.value = data.base_color[0];
    inputs.base_color_saturation_input.value = data.base_color[1];
    inputs.base_color_value_input.value = data.base_color[2];
    inputs.base_color_white_input.value = data.base_color[3];
    inputs.base_color_white_input.update();
    inputs.color_randomness_hue.value = data.color_randomness[0];
    inputs.color_randomness_saturation.value = data.color_randomness[1];
    inputs.color_randomness_value.value = data.color_randomness[2];
    inputs.color_randomness_white.value = data.color_randomness[3];
    stageDiv.nextStagesDiv.setValues(data.next_stages);
}


function generateColorRandomSample(targetStage) {
    while (!targetStage.classList.contains('animation-stage'))
        targetStage = targetStage.parentNode;

    const base_color = targetStage.querySelector('[name="base_color"]').color;
    const randomness = {
        hue: Number(targetStage.querySelector('[name="color_randomness_hue"]').value),
        saturation: Number(targetStage.querySelector('[name="color_randomness_saturation"]').value),
        value: Number(targetStage.querySelector('[name="color_randomness_value"]').value),
        white: Number(targetStage.querySelector('[name="color_randomness_white"]').value)
    };

    Array.from(targetStage.querySelectorAll('.div-color-sample')).forEach(div => {

        const color = [
            base_color.hue + randomness.hue * (Math.random() - 0.5),
            base_color.saturation + randomness.saturation * (Math.random() - 0.5),
            base_color.value + randomness.value * (Math.random() - 0.5)
        ];

        const cc = x => (x <= 0) ? 0 : (x >= 1) ? 1 : x;
        const rgb = hsvToRgb((color[0] + 1) % 1, cc(color[1]), cc(color[2]));

        div.style.backgroundColor = '#' + rgb.map(channel => Math.round(255*channel).toString(16).padStart(2, '0')).join('');

    });

}


function switchRandomInputs(event) {
    Array.from(event.target.parentNode.parentNode.querySelectorAll('.like-color-picker .switchable-input')).forEach(element => {
        element.type = (element.type == 'number') ? 'range' : 'number';
    });
}


function regenerateSamples(target) {
    Array.from(target.getElementsByClassName('color-random-sample')).forEach(element => {
        element.innerHTML = '';
        for (let row=0;row<4;row++) {
            const row_div = $new('div');
            row_div.style.display = 'block';
            element.appendChild(row_div);
            const col_count = Math.floor(row_div.clientWidth / 18); // 16px width + 2 x 1px border
            for (let col=0;col<col_count;col++) {
                const div = $new('div');
                div.classList = ['div-color-sample'];
                row_div.appendChild(div);
            }
        }
        generateColorRandomSample(element);
    });
}

regenerateSamples(document.body);
window.addEventListener('resize', ()=>regenerateSamples(document.body));

function attachSampleEvents(target) {
    Array.from(target.getElementsByClassName('animation-stage')).forEach(element => {
        if (element.attachedUpdatingSamples) return;
        element.attachedUpdatingSamples = true;
        element.addEventListener('change', event => generateColorRandomSample(event.target));
        element.addEventListener('input', event => generateColorRandomSample(event.target));
        Array.from(element.getElementsByTagName('raw-color-picker')).forEach(picker => {
            picker.onbuttonset = () => generateColorRandomSample(element);
        });
    });
}


function updateAnimationName(target) {
    const value = target.value;
    while (!target.classList.contains('animation-sequence'))
        target = target.parentNode;
    Array.from(target.getElementsByClassName('sequence-name')).forEach(element => {
        element.textContent = value;
    });
}


function checkNumberRanges(target) {
    Array.from(target.querySelectorAll('input[type="number"]')).forEach(element=>{
        if (element.min == undefined || element.max == undefined || element.value == undefined) return;
        const org_val = Number(element.value);
        let val = org_val;
        const max = Number(element.max);
        const min = Number(element.min);
        if (val > max) val = max;
        if (val < min) val = min;
        if (val !== org_val) element.value = val;
    })
}


var stageInputCounter = 0;

function nextStageInputFactory(mainDiv, value=0) {
    const input = $new('input');
    input.type = 'number';
    input.min = 0;
    const maxv = mainDiv.getElementsByClassName('animation-stage').length-1;
    input.max = maxv;
    input.value = (value > maxv) ? maxv : value;
    input.name = `stage_input[${stageInputCounter++}]`;
    input.classList = ['stage-input'];
    input.setValue = (value)=>input.value = value;
    input.getValue = ()=>Number(input.value);
    return input;
}


function attachStageOptionsEvents(target) {
    Array.from(target.getElementsByClassName('options-panel')).forEach(panel => {
        Array.from(panel.getElementsByClassName('copy-btn')).forEach(btn => {
            if (navigator.clipboard === undefined)
                btn.style.display = 'none';
            btn.addEventListener('click', async ()=>{
                await navigator.clipboard.writeText(JSON.stringify(target.saveData()));
            });
        });
        Array.from(panel.getElementsByClassName('paste-btn')).forEach(btn => {
            if (navigator.clipboard === undefined)
                btn.style.display = 'none';
            btn.addEventListener('click', async ()=>{
                try {
                    const text = await navigator.clipboard.readText();
                    const result = await assertJson(JSON.parse(text), 'animation-stage');
                    if (result.status !== 'ok')
                        return alert(result.message);
                    target.loadData(result.data);
                    checkNumberRanges(target);
                } catch (error) {
                    alert(error);
                }
            });
        });
        Array.from(panel.getElementsByClassName('export-btn')).forEach(btn => {
            btn.addEventListener('click', async ()=>{
                downloadJsonData(target.saveData());
            });
        });
        Array.from(panel.getElementsByClassName('import-btn')).forEach(btn => {
            btn.addEventListener('click', async ()=>{
                try {
                    const data = await uploadJsonData('animation-stage');
                    if (data !== null)
                        target.loadData(data);
                } catch (error) {
                    alert(error);
                }
            });
        });
        Array.from(panel.getElementsByClassName('delete-btn')).forEach(btn => {
            btn.addEventListener('click', async ()=>{
                let element = target;
                while (!element.classList.contains('animation-sequence'))
                    element = element.parentNode;

                Array.from(element.getElementsByClassName('stage-input')).forEach(input=>{
                    if (input.value == target.stageNumber)
                        input.parentNode.parentNode.querySelector('.component-list-del-btn').click();
                    else if (input.value > target.stageNumber)
                        input.value = input.value - 1;
                });
                target.remove();
                let stages = element.getElementsByClassName('animation-stage');
                for (let i=0;i<stages.length;i++)
                    stages[i].parentElement.setStageNumber(i);
            });
        });
    });
}


function addStage(target) {
    let targetSequence = target;
    while (!targetSequence.classList.contains('animation-sequence'))
        targetSequence = targetSequence.parentNode;
    const targetDiv = targetSequence.querySelector('.animation-sequence-list');
    const currentStagesCount = targetSequence.getElementsByClassName('animation-stage').length;
    if (currentStagesCount >= maxStageCount) {
        alert('Maximum count of stages has been reached.');
        return null;
    }
    const template = $id('animation-stage-template');
    const div = $new('div');
    div.appendChild(template.content.cloneNode(true));
    div.setStageNumber = (number, count_inc=0) => {
        number = Number(number);
        div.stageNumber = number;
        const currentStagesCount = targetSequence.getElementsByClassName('animation-stage').length;
        Array.from(div.getElementsByClassName('stage-number-value')).forEach(element => element.textContent = number.toString());
        Array.from(targetSequence.getElementsByClassName('stages-count-span')).forEach(element => element.textContent = `Stages ${currentStagesCount+count_inc} / ${maxStageCount}`);
        Array.from(targetSequence.getElementsByClassName('stage-input')).forEach(element => element.max = currentStagesCount);
    };
    div.setStageNumber(currentStagesCount, 1);
    const nextStagesDiv = div.querySelector('.next-stage-div');
    componentList(nextStagesDiv, (...params)=>nextStageInputFactory(targetSequence, ...params), maxNextStagesCount);
    div.nextStagesDiv = nextStagesDiv;
    div.getInputs = () => {
        return Object.fromEntries(Array.from(div.getElementsByTagName('input')).map(element => [element.name, element]));
    };
    div.saveData = () => saveStage(div);
    div.loadData = (data) => {loadStage(div, data); generateColorRandomSample(nextStagesDiv);};
    targetDiv.appendChild(div);
    attachStageOptionsEvents(div);
    attachSampleEvents(div);
    regenerateSamples(div);
    return div;
}


function addAnimation() {
    const template = $id('animation-sequence-template');
    const div = $new('div');
    div.appendChild(template.content.cloneNode(true));
    const nameInput = div.querySelector('.sequence-name-input');
    nameInput.value = 'Unnamed animation';
    updateAnimationName(nameInput);
    $id('animations-div').appendChild(div);
    div.saveData = () => {
        return {
            'name': nameInput.value,
            'data': Array.from(div.querySelector('.animation-sequence-list').childNodes).map(element=>element.saveData())
        };
    };
    const sequencePlace = div.querySelector('.animation-sequence');
    div.loadData = (data) => {
        nameInput.value = data.name;
        Array.from(div.getElementsByClassName('animation-sequence-list')).forEach(element=>element.innerHTML='');
        updateAnimationName(nameInput);
        data.data.forEach(sequence => addStage(sequencePlace).loadData(sequence));
    };
    Array.from(div.getElementsByClassName('play-btn')).forEach(btn=>{
        btn.addEventListener('click', ()=>fetch('/test_animation', {
            method: 'POST',
            headers: {"Content-Type": "application/json"},
            body: JSON.stringify(div.saveData())
        }));
    });
    div.querySelector('.animation-sequence-options .delete-btn').addEventListener('click', ()=>div.remove());
    div.querySelector('.animation-sequence-options .export-btn').addEventListener('click', ()=>downloadJsonData([div.saveData()], 'animation.json'));
    return div;
}


function dumpAnimations() {
    return Array.from($id('animations-div').childNodes).map(div=>div.saveData());
}


function loadAnimations(data) {
    data.forEach(item=>addAnimation().loadData(item));
}


function exportAnimationsToFile() {
    downloadJsonData(dumpAnimations(), 'animations.json');
}


function importAnimationsFromFile() {
    uploadJsonData('animations-list', 'default_animations.json').then(loadAnimations).catch(alert);
}


async function saveAnimations() {
    const data = dumpAnimations();
    const error = await withInterfaceLock(document.body, 'Saving the animations...', ()=>trySaveJson(data, '/animations.json'));
    if (error !== null)
        alert(error);
}


async function revertAnimations() {
    let animations;
    try {
        animations = await withInterfaceLock(animationsArea, LOADING_MESSAGE, fetchAnimations);
    } catch (error) {
        console.warn('Reloading the animations failed: ' + error);
        return alert('The animations could not be loaded from the device. Please try again later.');
    }
    $id('animations-div').innerHTML = '';
    loadAnimations(animations);
}


function moveAnimations(event, direction) {
    let div = event.target;
    while (div.parentElement.id != 'animations-div')
        div = div.parentElement;
    if (direction < 0) {
        const prev = div.previousSibling;
        if (prev) {
            div.remove();
            prev.before(div);
        }
    } else if (direction > 0) {
        const next = div.nextSibling;
        if (next) {
            div.remove();
            next.after(div);
        }
    }
}


animationsPromise.then((animations)=>fillAndUnlock(animationsArea, ()=>loadAnimations(animations)));



