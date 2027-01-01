"use strict";

var prevSendData = '';
var colorFunctions = {set:()=>{}, get:()=>{return [0,0,0,0]}};


/* The device validates the color (schema "color-channels": 4 values 0..1) - rounding errors of the conversions are clamped here */
async function setColors(c1, c2, c3, w) {
    const data = JSON.stringify([c1, c2, c3, w].map((x)=>Math.min(1, Math.max(0, x))));
    if (data === prevSendData) return;
    prevSendData = data;
    const response = await fetch('/color.json', {
        method: 'POST',
        headers: {"Content-Type": "application/json"},
        body: data
    });
    return await response.json();
}


/* Everything the page shows comes from one request (color, animation modifiers, timers, SHA of the resources),
   at most one in flight and at most one per second - see singleFlight() in utils.js */
const fetchMainPageState = singleFlight(async ()=>{
    const response = await fetch('/main_page.json');
    return await response.json();
});

const mainPageStateListeners = [];
var dispatchedStatePromise = null;


function onMainPageState(listener) {
    mainPageStateListeners.push(listener);
}


function refreshMainPageState() {
    const promise = fetchMainPageState();
    /* a call within the minimal interval returns the previous promise - its result was already applied */
    if (promise === dispatchedStatePromise)
        return promise;
    dispatchedStatePromise = promise;
    return promise.then(async (state)=>{
        if (await checkResourcesVersion(state.resources_sha))
            return;
        for (const listener of mainPageStateListeners)
            listener(state);
    }).catch(()=>{});
}


/* Changing the color while a timer is changing the brightness turns the timer off on the device, so its state is loaded
   again (after a while without other changes, because the response also contains the color) */
var sleepTimer = null;
var wakeUpTimer = null;
var timersRefresh = null;

/* The device brightens the light up by itself, so the page reloads the state from time to time - otherwise changing
   e.g. the hue would send an outdated brightness */
const WAKE_UP_REFRESH_MS = 15000;


function refreshTimersAfterAction() {
    clearTimeout(timersRefresh);
    if (sleepTimer?.isFadingOut() || wakeUpTimer?.isRunning())
        timersRefresh = setTimeout(refreshMainPageState, 1500);
}


configPromise.then(()=>{
    /* the round buttons in the upper corners are as big as the handles of the knobs */
    const resize = ()=>{
        const radius = Math.max(22, defaultResizeFunction($id('color-knob')) / 4);
        document.body.style.setProperty('--corner-button-size', 2 * radius + 'px');
    };
    resize();
    window.addEventListener('resize', resize);

    sleepTimer = createSleepTimer(config.channels.sleepTimer.fadeOutTime);
    wakeUpTimer = createWakeUpTimer(config.hardware.enableColorKnob, config.hardware.enableWhiteKnob);
    onMainPageState((state)=>{
        sleepTimer.set(state.sleepTimer);
        wakeUpTimer.set(state.wakeUpTimer);
    });
    setInterval(()=>{
        if (!document.hidden && wakeUpTimer.isRunning())
            refreshMainPageState();
    }, WAKE_UP_REFRESH_MS);
});


configPromise.then(()=>{
    const colorKnob = $id('color-knob');
    var modified = false;
    var ready = true;
    var loaded = false;
    const colors = createTriColorPanel(
        colorKnob,
        config.hardware.enableColorKnob,
        converters[config.channels.webMode],
        [1, 1, 1],
        12,
        ()=>{modified = true;},
        [0, 0, 0]
    );

    const white = createWhiteKnob(
        colorKnob,
        config.hardware.enableWhiteKnob,
        ()=>{modified = true;}
    );

    colorFunctions = {
        set: (c1, c2, c3, w)=>{
            colors.set([c1, c2, c3]);
            white.set(w);
        },
        setRGB: (r, g, b, w)=>{
            colors.set(convertersInverted[config.channels.webMode](r, g, b));
            white.set(w);
        },
        get: ()=>{
            const [c1, c2, c3] = colors.get();
            const w = white.get();
            return [c1, c2, c3, w];
        },
        getRGB: ()=>{
            const [r, g, b] = converters[config.channels.webMode](...colors.get());
            const w = white.get();
            return [r, g, b, w];
        }
    };

    const updateFunction = ()=>{
        if (modified && ready) {
            modified = false;
            ready = false;
            const [c1, c2, c3] = colors.get();
            const w = white.get();
            setColors(c1, c2, c3, w).finally(()=>{
                ready = true;
                refreshTimersAfterAction();
            });
        }
    };

    onMainPageState((state)=>{
        /* do not overwrite a change of the user that has not been sent / confirmed yet */
        if (loaded && (modified || !ready))
            return;
        colorFunctions.set(...state.color.map(x=>Math.round(x*1e4)*1e-4));
        modified = false;
        /* the device state may differ from the last sent color (knobs, favorites, other clients) */
        prevSendData = '';
        if (!loaded) {
            /* sending starts only after the current color has been loaded */
            loaded = true;
            setInterval(updateFunction, 50);
        }
    });
});


configPromise.then(()=>{
    var modified = false;
    var ready = true;
    const scaling = createAnimationScalingPanel($id('animation-scaling'), 'rows', ()=>{modified = true;});
    scaling.setChannelsVisibility(config.hardware.enableColorKnob, config.hardware.enableWhiteKnob);

    setInterval(()=>{
        if (modified && ready) {
            modified = false;
            ready = false;
            setAnimationScaling(scaling.get()).finally(()=>{ready = true;});
        }
    }, 50);

    onMainPageState((state)=>{
        if (!modified && ready)
            scaling.set(state.animationScaling);
    });
});


/* First configuration - the setup wizard (unless it was skipped recently in this tab);
   otherwise the state is loaded after the configuration (one request at a time) */
configPromise.then(()=>{
    if (config?.setup?.pending && !setupWizardSkipped()) {
        window.location.replace('/setup.html');
        return;
    }
    refreshMainPageState();
    /* "pageshow" also fires on the first load - only a page restored from the back/forward cache needs a refresh */
    window.addEventListener('pageshow', (event)=>{
        if (event.persisted) refreshMainPageState();
    });
    document.addEventListener('visibilitychange', ()=>{
        if (!document.hidden) refreshMainPageState();
    });
});


/* The page has two positions: the knobs (top) and the animation modifiers (bottom).
   A small scroll in either direction finishes the move to the other position.
   CSS scroll snapping is not used, because it returns to the nearest position after a small scroll. */
(function() {
    let settled = 0;
    const finishScroll = ()=>{
        const y = window.scrollY;
        const max = document.documentElement.scrollHeight - window.innerHeight;
        if (max <= 0) return;
        let target = y;
        if (y > settled + 2) target = max;
        else if (y < settled - 2) target = 0;
        if (Math.abs(target - y) > 1) {
            window.scrollTo({top: target, behavior: 'smooth'});
            return;
        }
        settled = y;
    };
    if ('onscrollend' in window) {
        window.addEventListener('scrollend', finishScroll);
    } else {
        let timer = null;
        window.addEventListener('scroll', ()=>{
            clearTimeout(timer);
            timer = setTimeout(finishScroll, 150);
        });
    }
})();

