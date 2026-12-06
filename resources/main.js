"use strict";

var prevSendData = '';
var colorFunctions = {set:()=>{}, get:()=>{return [0,0,0,0]}};


async function setColors(c1, c2, c3, w) {
    const data = JSON.stringify([c1, c2, c3, w]);
    if (data === prevSendData) return;
    prevSendData = data;
    const response = await fetch('/color.json', {
        method: 'POST',
        headers: {"Content-Type": "application/json"},
        body: data
    });
    return await response.json();
}


async function getColors() {
    const response = await fetch('/color.json');
    return (await response.json()).map(x=>Math.round(x*1e4)*1e-4);
}

const colorPromise = getColors();


/* First configuration - the setup wizard (unless it was skipped recently in this tab) */
configPromise.then(()=>{
    if (config?.setup?.pending && !setupWizardSkipped())
        window.location.replace('/setup.html');
});


configPromise.then(()=>{
    const colorKnob = $id('color-knob');
    var modified = false;
    var ready = true;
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
            setColors(c1, c2, c3, w).finally(()=>{ready = true;});
        }
    };

    const onColorResponse = (values)=>{
        colorFunctions.set(...values);
        modified = false;
        setInterval(updateFunction, 50);
    };
    colorPromise.then(onColorResponse);
    window.addEventListener('pageshow', ()=>{getColors().then(onColorResponse);});
    document.addEventListener('visibilitychange', ()=>{
        if (!document.hidden)
            getColors().then(onColorResponse);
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

    const refresh = ()=>{
        getAnimationScaling().then((values)=>{
            if (!modified) scaling.set(values);
        });
    };
    refresh();
    window.addEventListener('pageshow', refresh);
    document.addEventListener('visibilitychange', ()=>{
        if (!document.hidden) refresh();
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

initUpdateChecker();
