"use strict";

/* Sleep timer of the main page: a round button with the countdown and a vertical slider shown below it.
   The time includes the fade-out. The countdown runs on the device, the page only shows a local copy of it. */

const SLEEP_TIMER_MIN = 10 * 60;
const SLEEP_TIMER_MAX = 2 * 3600;
/* Slider positions: 0 - off, 1 .. SLEEP_TIMER_STEPS - from the minimum to the maximum (exponential scale).
   The times are rounded to 30 s; with this number of steps every position gives a different time. */
const SLEEP_TIMER_STEPS = 48;


function formatCountdown(seconds) {
    const pad = (x)=>String(x).padStart(2, '0');
    const hours = Math.floor(seconds / 3600);
    const minutes = Math.floor(seconds / 60) % 60;
    return (hours ? hours + ':' + pad(minutes) : minutes) + ':' + pad(seconds % 60);
}


/* The response is the time that has really been set */
async function postSleepTimer(seconds) {
    const response = await fetch('/sleep_timer.json', {
        method: 'POST',
        headers: {"Content-Type": "application/json"},
        body: JSON.stringify(seconds),
        signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS)
    });
    if (!response.ok)
        throw new Error('HTTP ' + response.status);
    return await response.json();
}


function createSleepTimer(fadeOutTime, getButtonRadius) {
    const root = $id('sleep-timer');
    const button = $id('sleep-timer-button');
    const value = $id('sleep-timer-value');
    const popup = $id('sleep-timer-popup');
    const slider = $id('sleep-timer-slider');
    const minTime = Math.max(SLEEP_TIMER_MIN, fadeOutTime);
    const scale = SLEEP_TIMER_MAX / minTime;

    let offTime = 0;       /* Date.now() at which the light will be off */
    let selected = null;   /* seconds selected with the slider, until the device confirms them */
    let sendTimer = null;
    let sending = false;

    const remaining = ()=>Math.max(0, Math.ceil((offTime - Date.now()) / 1000));

    const positionToTime = (position)=>{
        if (position <= 0) return 0;
        const time = minTime * Math.pow(scale, (position - 1) / (SLEEP_TIMER_STEPS - 1));
        return Math.max(minTime, 30 * Math.round(time / 30));
    };

    const timeToPosition = (time)=>{
        if (time <= 0) return 0;
        const position = 1 + (SLEEP_TIMER_STEPS - 1) * Math.log(time / minTime) / Math.log(scale);
        return Math.max(1, Math.round(position));
    };

    const render = ()=>{
        const time = selected ?? remaining();
        const text = time > 0 ? formatCountdown(time) : '';
        if (value.textContent !== text)
            value.textContent = text;
        button.classList.toggle('sleep-timer-active', time > 0);
        button.classList.toggle('sleep-timer-long', time >= 3600);
        /* the slider follows the countdown, unless the user is just moving it */
        if (selected === null)
            slider.value = timeToPosition(time);
    };

    const setRemaining = (seconds)=>{
        offTime = Date.now() + 1000 * seconds;
        render();
    };

    /* One request at a time, only the latest selected time is sent */
    const send = async ()=>{
        sendTimer = null;
        if (sending) return;
        sending = true;
        const sent = selected;
        try {
            setRemaining(await postSleepTimer(sent));
        } catch (error) {
            console.warn('Setting the sleep timer failed: ' + error);
        }
        sending = false;
        if (sendTimer !== null) return;
        if (selected !== sent) {
            send();
            return;
        }
        /* after an error the previous countdown is shown again */
        selected = null;
        render();
    };

    slider.min = 0;
    slider.max = SLEEP_TIMER_STEPS;
    slider.step = 1;
    slider.addEventListener('input', ()=>{
        selected = positionToTime(Number(slider.value));
        render();
        clearTimeout(sendTimer);
        sendTimer = setTimeout(send, 300);
    });

    const showPopup = (visible)=>{popup.hidden = !visible;};
    button.addEventListener('click', ()=>showPopup(popup.hidden));
    /* a transparent layer below the slider covers the whole screen, "click" does not reach the components under it */
    $id('sleep-timer-backdrop').addEventListener('click', ()=>showPopup(false));

    const resize = ()=>root.style.setProperty('--sleep-timer-size', 2 * Math.max(22, getButtonRadius()) + 'px');
    resize();
    window.addEventListener('resize', resize);

    setInterval(render, 250);

    return {
        /* the time from the device */
        set: (seconds)=>{
            setRemaining(seconds);
            root.hidden = false;
        },
        /* true if an action of the user can turn the timer off (the margin covers a slow response of the device) */
        isFadingOut: ()=>remaining() > 0 && remaining() <= fadeOutTime + 5
    };
}
