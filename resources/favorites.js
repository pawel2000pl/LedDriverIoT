"use strict";

/* Loading blocks only the list (the menu still works), saving blocks the whole page: leaving it would cancel the request */
const favoritesDiv = $id('favorites-div');
setInterfaceLock(favoritesDiv, 'Loading the favorites...');


function favoriteColorFactory(paramColor=null, white=false) {
    var getFunction = ()=>{return "000000000";};
    const div = $new('div');
    div.textContent = 'Please wait...';
    div.getValue = ()=>{return getFunction();};

    const setColor = async (colorData)=>{
        /* always HSVW, regardless of the web color space */
        const [h, s, v] = colorData.color;
        const rgb = hsvToRgb(h, s, v);

        div.textContent = '';
        const colorBar = $new('div');
        colorBar.className = 'color-bar';
        colorBar.style.backgroundColor = `rgb(${255*rgb[0]},${255*rgb[1]},${255*rgb[2]})`;
        colorBar.style.color = (rgb[0] * 0.2989 + 0.5870 * rgb[1] + 0.1140 * rgb[2] > 0.5) ? 'black' : 'white';
        div.appendChild(colorBar);
        const applyBtn = $new('button');
        applyBtn.textContent = 'Apply';
        applyBtn.onclick = ()=>fetch('/apply_favorite?code='+colorData.code);
        div.appendChild(applyBtn);
        const bookmarkBtn = $new('button');
        bookmarkBtn.textContent = 'Fast URL';
        bookmarkBtn.onclick = ()=>{
            const params = new URLSearchParams();
            params.append('code', colorData.code);
            window.open('/favorite_color.html?'+params.toString(), '_blank').focus();
        };
        div.appendChild(bookmarkBtn);
        getFunction = ()=>{return colorData.code;};
    };

    if (paramColor !== null)
        setColor(paramColor);
    else
        /* blocked until the color is known - Save would store a black color instead */
        withInterfaceLock(favoritesDiv, 'Reading the current color...', ()=>fetchJson('/new_favorite?white='+(white?'1':'0'))).then(setColor).catch((error)=>{
            console.warn('Reading the current color failed: ' + error);
            div.closest('tr').remove();
            alert('The current color could not be read from the device. Please try again later.');
        });

    return div;
}


/* after the configuration - one request at a time */
const favoritePromise = configPromise.then(()=>loadUntilReachable(()=>fetchJsonArray('/get_favorites')));


function showFavorites(favorites) {
    componentList(favoritesDiv, favoriteColorFactory);
    favorites.forEach((colorData)=>favoritesDiv.addElement(colorData));
    const addWhiteBtn = $new('button');
    addWhiteBtn.textContent = 'Add with white';
    addWhiteBtn.onclick = ()=>{
        favoritesDiv.addElement(null, true);
    };
    var savedFavorites = favoritesDiv.getValues();
    const saveBtn = $new('button');
    saveBtn.textContent = 'Save changes';
    saveBtn.onclick = async ()=>{
        const dump = favoritesDiv.getValues();
        const error = await withInterfaceLock(document.body, 'Saving the favorites...', ()=>trySaveJson(dump, '/save_favorites'));
        if (error !== null)
            return alert(error);
        savedFavorites = dump;
    };
    if (config.hardware.enableWhiteKnob)
        favoritesDiv.appendChild(addWhiteBtn);
    favoritesDiv.appendChild(saveBtn);
    window.onbeforeunload = (event)=>{
        if (config !== null && !deepEqual(favoritesDiv.getValues(), savedFavorites)) {
            event.preventDefault();
            event.returnValue = true;
        }
    };
}


favoritePromise.then((favorites)=>fillAndUnlock(favoritesDiv, ()=>showFavorites(favorites)));


/* after the initial requests - one request at a time */
favoritePromise.then(()=>initUpdateChecker());
