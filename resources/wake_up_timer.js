"use strict";

/* Wake-up light of the main page: a round button with the time and a dialog with the settings.
   The device does not know the current time: it gets and returns the number of seconds until the beginning of
   the brightening, the page converts it with the clock of the browser. */

const WAKE_UP_MIN_BRIGHTNESS = 0.1;


/* "HH:MM" - the format of <input type="time">. Rounded to minutes: the responses of the device are delayed */
function timeToClock(timestamp) {
    const date = new Date(60000 * Math.round(timestamp / 60000));
    return String(date.getHours()).padStart(2, '0') + ':' + String(date.getMinutes()).padStart(2, '0');
}


/* The nearest future moment with this local time (also on the days when the clocks are changed) */
function nextClockTime(clock) {
    const [hours, minutes] = clock.split(':').map(Number);
    const date = new Date();
    date.setHours(hours, minutes, 0, 0);
    if (date.getTime() <= Date.now()) {
        date.setDate(date.getDate() + 1);
        date.setHours(hours, minutes, 0, 0);
    }
    return date.getTime();
}


function createWakeUpTimer(colorVisible, whiteVisible) {
    const root = $id('wake-up-timer');
    const button = $id('wake-up-timer-button');
    const dialog = $id('wake-up-timer-dialog');
    const content = $id('wake-up-timer-content');
    const enabled = $id('wake-up-timer-enabled');
    const time = $id('wake-up-timer-time');
    const status = $id('wake-up-timer-status');
    const duration = $id('wake-up-timer-duration');
    const color = $id('wake-up-timer-color');
    const white = $id('wake-up-timer-white');
    const error = $id('wake-up-timer-error');

    /* without any virtual knob the color can be still used */
    if (!whiteVisible) colorVisible = true;
    $id('wake-up-timer-color-row').hidden = !colorVisible;
    $id('wake-up-timer-white-row').hidden = !whiteVisible;

    let state = null;      /* the last settings from the device */
    let startTime = 0;     /* Date.now() at the beginning of the brightening */
    let saving = false;

    const isRunning = ()=>state !== null && state.enabled && Date.now() >= startTime;

    const setState = (newState)=>{
        state = newState;
        startTime = Date.now() + 1000 * state.time;
        $id('wake-up-timer-value').textContent = state.enabled ? timeToClock(startTime) : '';
        button.classList.toggle('corner-button-active', state.enabled);
    };

    const showStatus = ()=>{
        let text = 'The wake-up light is off.';
        if (enabled.checked && time.value) {
            const minutes = Math.ceil((nextClockTime(time.value) - Date.now()) / 60000);
            text = 'Starts in ' + Math.floor(minutes / 60) + ' h ' + minutes % 60 + ' min.';
            if (isRunning())
                text = 'The light is brightening up now, saving stops it. ' + text;
        }
        if (status.textContent !== text)
            status.textContent = text;
    };

    const showValues = ()=>{
        $id('wake-up-timer-duration-value').textContent = duration.value + ' min';
        $id('wake-up-timer-color-value').textContent = Math.round(100 * color.value) + '%';
        $id('wake-up-timer-white-value').textContent = Math.round(100 * white.value) + '%';
        showStatus();
    };

    const fillDialog = ()=>{
        enabled.checked = state.enabled;
        time.value = timeToClock(startTime);
        duration.value = state.duration / 60;
        color.value = state.value;
        white.value = state.white;
        error.textContent = '';
        showValues();
    };

    const checkSettings = ()=>{
        if (!time.value)
            return 'Select the time.';
        if (enabled.checked && Math.max(colorVisible ? color.value : 0, whiteVisible ? white.value : 0) < WAKE_UP_MIN_BRIGHTNESS)
            return 'The brightness' + (colorVisible && whiteVisible ? ' of at least one channel' : '') + ' has to be 10% or more.';
        return '';
    };

    const save = async ()=>{
        error.textContent = checkSettings();
        if (error.textContent || saving) return;
        saving = true;
        try {
            /* the overlay has to be inside the dialog, because a modal dialog covers the whole page */
            setState(await withInterfaceLock(content, 'Saving...', ()=>postJson('/wake_up_timer.json', {
                enabled: enabled.checked,
                time: Math.round((nextClockTime(time.value) - Date.now()) / 1000),
                duration: 60 * Number(duration.value),
                value: colorVisible ? Number(color.value) : 0,
                white: whiteVisible ? Number(white.value) : 0
            })));
            dialog.close();
        } catch (exception) {
            console.warn('Setting the wake-up light failed: ' + exception);
            error.textContent = 'The device did not confirm the settings. Check the connection and try again.';
        } finally {
            saving = false;
        }
    };

    button.addEventListener('click', ()=>{
        if (!saving) fillDialog();
    });
    setupActionDialog(dialog, button);
    for (const input of [enabled, time, duration, color, white])
        input.addEventListener('input', ()=>{
            error.textContent = '';
            showValues();
        });
    $id('wake-up-timer-save').addEventListener('click', save);
    setInterval(()=>{
        if (dialog.open) showStatus();
    }, 1000);

    return {
        /* the settings from the device; an open dialog is not changed */
        set: (newState)=>{
            setState(newState);
            root.hidden = false;
        },
        /* true from the beginning of the brightening until the device reports that it has finished */
        isRunning: isRunning
    };
}
