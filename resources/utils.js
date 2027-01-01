"use strict";


const MENU_ITEMS = {
    'Main page': '/index.html',
    'Animations': '/animations.html',
    'Favorites': '/favorites.html',
    'Configure': '/config.html'
};


function addLinkToButton(button, link) {
    button.addEventListener('click', _ => {
        window.location = link;
    });
    button.addEventListener('mousedown', e => {
        if (e.button === 1) {
            e.preventDefault();
            window.open(link, '_blank');
        }
    });
    button.touchTimer = -1;
    button.addEventListener('touchstart', e => {
        e.preventDefault();
        button.touchTimer = setTimeout(() => {
            button.touchTimer = -1;
            window.open(link, '_blank');
        }, 500);
    });
    button.addEventListener('touchend', e => {
        if (button.touchTimer < 0) return;
        clearTimeout(button.touchTimer);
        button.touchTimer = -1;
        window.location = link;
    });
}


/* Wraps an async function (without arguments), so that it never runs more than once at a time
   and a new call starts at least minIntervalMs after the previous one has started.
   A call made during that time gets the promise of the previous call instead of a new request
   (e.g. "pageshow" and "visibilitychange" fired together cause only one request). */
function singleFlight(fn, minIntervalMs = 1000) {
    let promise = null;
    let running = false;
    let startedAt = 0;
    return ()=>{
        if (promise !== null && (running || Date.now() - startedAt < minIntervalMs))
            return promise;
        running = true;
        startedAt = Date.now();
        promise = (async ()=>await fn())().finally(()=>{running = false;});
        return promise;
    };
}


const fetchVersionInfo = singleFlight(async ()=>{
    const response = await fetch('/version_info.json');
    return await response.json();
});


async function fetchVersion() {
    const data = await fetchVersionInfo();
    return [data.version + " [" + data.date + " " + data.time + "]", data.hardware, data.resources_sha];
}


function sessionGet(key) {
    try {
        return sessionStorage.getItem(key);
    } catch {
        return null;
    }
}


/* true only when the value has really been stored (the guards below must not be skipped silently) */
function sessionSet(key, value) {
    try {
        sessionStorage.setItem(key, value);
        return sessionStorage.getItem(key) === value;
    } catch {
        return false;
    }
}


/* Filled in by compile_resources.py (in a source file used as a local override they stay as they are):
   the SHA of all resources (the version of this code) and the ETags of the resources without the version in the URL
   (scripts and styles are loaded as /name.js?v=<ETag>, so a page always gets the versions it was built with). */
const CLIENT_RESOURCES_SHA = '__RESOURCES_SHA1__';
const CLIENT_RESOURCE_ETAGS = '__RESOURCE_ETAGS__';


function clientCodeVersionKnown() {
    return /^[0-9a-f]{40}$/.test(CLIENT_RESOURCES_SHA);
}


function clientResourceEtags() {
    try {
        return JSON.parse(CLIENT_RESOURCE_ETAGS);
    } catch {
        return {};
    }
}


/* ETag of the response kept in the browser cache: undefined - not cached (the browser downloads the current version
   when it needs the file), null - no ETag (a local override in the developer tools), otherwise the ETag.
   The same function is in the /invalidate_cache page (endpoints/configuration.cpp). */
async function cachedEtag(name) {
    try {
        const response = await fetch(name, {cache: 'only-if-cached', mode: 'same-origin'});
        if (response.body)
            response.body.cancel().catch(()=>{});
        return response.ok ? response.headers.get('ETag') : undefined;
    } catch {
        return undefined;
    }
}


/* Resources (without scripts and styles, see above) whose cached version differs from the one this code was built with
   (files expire in the cache separately).
   Only the browser cache is read, nothing is sent to the device. */
async function outdatedCachedResources() {
    const etags = clientResourceEtags();
    const results = await Promise.all(Object.entries(etags).map(async ([name, etag])=>{
        const cached = await cachedEtag(name);
        return (typeof cached === 'string' && cached !== '"' + etag + '"') ? name : null;
    }));
    return results.filter((name)=>name !== null);
}


/* The guards of the client app upgrade (sessionStorage, per tab) expire after this time, so that a tab kept open
   for a long time (e.g. on a phone) tries again later: a failed upgrade (e.g. the device restarted during
   the downloads) must not block the upgrade in this tab for good. Values: "<SHA of the device resources> <Date.now()>". */
const CLIENT_UPGRADE_GUARD_MS = 5 * 60 * 1000;


/* true when the guard `key` was set for the device version `sha` less than CLIENT_UPGRADE_GUARD_MS ago
   (an old value without the time counts as expired) */
function upgradeGuardActive(key, sha) {
    const [storedSha, storedTime] = (sessionGet(key) || '').split(' ');
    const age = Date.now() - Number(storedTime);
    return storedSha === sha && age >= 0 && age < CLIENT_UPGRADE_GUARD_MS;
}


/* true only when the guard has really been stored (an automatic step without a stored guard could loop) */
function setUpgradeGuard(key, sha) {
    return sessionSet(key, sha + ' ' + Date.now());
}


/* Returns true when the page is being redirected to /invalidate_cache or reloaded.
   - this code (utils.js) comes from another version than the device has -> /invalidate_cache
     (it knows the current ETags of the files without the version in the URL and downloads the outdated ones,
     then the scripts and styles used by the cached HTML files that are not in the cache yet);
   - the code is current, but some cached files without the version in the URL are not -> /invalidate_cache as well.
   Automatic steps, each at most once per CLIENT_UPGRADE_GUARD_MS and device version in this tab - never a loop:
   1. /invalidate_cache, 2. reload (for a page restored from the back/forward cache after the upgrade:
   old code in memory, fresh cache). If the files are still outdated, the user is asked:
   OK - /invalidate_cache?all=1 (all files revalidated), Cancel - the outdated version is used,
   the question comes back after CLIENT_UPGRADE_GUARD_MS. */
async function checkResourcesVersion(deviceSha) {
    if (typeof deviceSha !== 'string' || deviceSha.length === 0)
        return false;
    let outdated = [];
    if (clientCodeVersionKnown() && CLIENT_RESOURCES_SHA !== deviceSha)
        outdated = ['/utils.js'];
    else
        outdated = await outdatedCachedResources();
    if (outdated.length === 0)
        return false;
    console.warn('Outdated files after the upgrade of the client app: ' + outdated.join(', '));
    if (upgradeGuardActive('outdatedAcceptedForVersion', deviceSha))
        return false;
    if (!upgradeGuardActive('invalidatedForVersion', deviceSha) && setUpgradeGuard('invalidatedForVersion', deviceSha)) {
        window.location = '/invalidate_cache';
        return true;
    }
    if (!upgradeGuardActive('reloadedForVersion', deviceSha) && setUpgradeGuard('reloadedForVersion', deviceSha)) {
        location.reload();
        return true;
    }
    /* a dialog in a hidden tab may be closed without the user - the check runs again when the tab is shown */
    if (document.hidden)
        return false;
    const upgrade = confirm(
        'The files of this panel in the browser are older than the software of the device ('
        + outdated.join(', ') + '), so the panel may not work correctly.\n\n'
        + 'OK - download the current files again.\n'
        + 'Cancel - keep using the outdated files for now (you will be asked again later).'
    );
    if (upgrade) {
        setUpgradeGuard('invalidatedForVersion', deviceSha);
        setUpgradeGuard('reloadedForVersion', deviceSha);
        window.location = '/invalidate_cache?all=1';
        return true;
    }
    setUpgradeGuard('outdatedAcceptedForVersion', deviceSha);
    return false;
}


async function updateClientApp() {
    return await checkResourcesVersion((await fetchVersion())[2]);
}


/* The main page does not use it - the SHA of the resources comes there with /main_page.json.
   listen = false: only one check now (the setup wizard sends its requests strictly one at a time) */
async function initUpdateChecker(listen = true) {
    const check = ()=>updateClientApp().catch(()=>false);
    await check();
    if (!listen)
        return;
    /* "pageshow" also fires on the first load - only a page restored from the back/forward cache needs a check */
    window.addEventListener('pageshow', (event)=>{
        if (event.persisted) check();
    });
    document.addEventListener('visibilitychange', ()=>{
        if (!document.hidden) check();
    });
}


function deepEqual(a, b) {
    if (a === b) return true;
    if (typeof a !== typeof b) return false;
    if (typeof a === 'number') return Math.abs(a - b) < 1e-4;
    if (typeof a !== 'object') return false;
    if (a === null || b === null) return false;
    const keysA = Array.from(Object.keys(a)).sort();
    const keysB = Array.from(Object.keys(b)).sort();
    if (keysA.length !== keysB.length) return false;
    for (let i = 0; i < keysA.length; i++)
        if (keysA[i] !== keysB[i]) return false;
    for (const key of keysA)
        if (!deepEqual(a[key], b[key])) return false;
    return true;
}


function downloadJsonData(data, filename='download.json') {
    const jsonConfig = JSON.stringify(data, null, 4);
    const blob = new Blob([jsonConfig], { type: 'application/json' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    URL.revokeObjectURL(url);
}


/* A device that was turned off during a request may never answer - without the limit a page could wait for minutes */
const REQUEST_TIMEOUT_MS = 30000;


/* Never rejects. Resolves to null when the device has confirmed saving, otherwise to a message for the user. */
async function trySaveJson(data, path) {
    try {
        const response = await fetch(path, {
            method: 'POST',
            headers: {"Content-Type": "application/json"},
            body: JSON.stringify(data),
            signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS)
        });
        const result = await response.json();
        return result.status === 'ok' ? null : (result.message || 'Unknown error');
    } catch (error) {
        console.warn('Saving ' + path + ' failed: ' + error);
        return 'The device did not confirm that the changes have been saved. Check the connection and try again.';
    }
}


/* POST for endpoints that respond with the values really set. Rejects when the device did not confirm them. */
async function postJson(path, data) {
    const response = await fetch(path, {
        method: 'POST',
        headers: {"Content-Type": "application/json"},
        body: JSON.stringify(data),
        signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS)
    });
    if (!response.ok)
        throw new Error(path + ': HTTP ' + response.status);
    return await response.json();
}


function preventLeaving(event) {
    event.preventDefault();
    event.returnValue = true;
}


/* Blocks `area` with a blurred overlay and a message, or unblocks it (message = null). The other children of the area
   become inert: no mouse, touch, keyboard or focus. The whole state is kept in the DOM, so a page may contain
   the overlay already in its HTML (blocked before the scripts are downloaded).
   - document.body: the whole page with the menu; the browser also asks before leaving or refreshing the page;
   - another element (with the class "lock-area"): only that element, the menu still works.
   busy = false: no spinner (a message about an error). */
function setInterfaceLock(area, message, busy = true) {
    const wholePage = area === document.body;
    let overlay = area.querySelector(':scope > .interface-lock');
    if (message === null) {
        if (overlay) overlay.remove();
    } else {
        if (!overlay) {
            overlay = $new('div');
            overlay.setAttribute('role', 'status');
            overlay.appendChild($new('div'));
            area.prepend(overlay);
        }
        overlay.className = 'interface-lock' + (wholePage ? ' interface-lock-page' : '');
        overlay.firstElementChild.className = 'interface-lock-message' + (busy ? ' interface-lock-busy' : '');
        overlay.firstElementChild.textContent = message;
    }
    for (const child of area.children)
        if (child !== overlay)
            child.inert = message !== null;
    if (wholePage) {
        if (message === null)
            window.removeEventListener('beforeunload', preventLeaving);
        else
            window.addEventListener('beforeunload', preventLeaving);
    }
}


/* A progress bar in the message of a blocked area, value: 0..1. The next setInterfaceLock() removes it. */
function setInterfaceLockProgress(area, value) {
    const message = area.querySelector(':scope > .interface-lock > .interface-lock-message');
    if (!message) return;
    let div = message.querySelector('.interface-lock-progress');
    if (!div) {
        div = $new('div');
        div.className = 'interface-lock-progress';
        /* the message is a live region - screen readers would read every change of the percentage */
        div.setAttribute('aria-hidden', 'true');
        div.appendChild($new('progress'));
        div.appendChild($new('span'));
        message.appendChild(div);
    }
    div.firstElementChild.value = value;
    div.lastElementChild.textContent = Math.floor(100 * value) + '%';
}


/* The end of loading a page: `fill` shows the loaded data, then the area is unblocked. If it fails, the area stays
   blocked - saving partially shown data would overwrite the data of the device. */
function fillAndUnlock(area, fill) {
    try {
        fill();
    } catch (error) {
        console.error(error);
        setInterfaceLock(area, 'The data from the device could not be displayed. Please refresh the page.', false);
        return;
    }
    setInterfaceLock(area, null);
}


/* Runs an async function with the area blocked; it is always unblocked at the end, also after an error.
   Show alerts after it, not inside: the page behind them is then no longer blocked. */
async function withInterfaceLock(area, message, action) {
    setInterfaceLock(area, message);
    try {
        return await action();
    } finally {
        setInterfaceLock(area, null);
    }
}


/* Dialogs (<dialog class="action-dialog">): closed by the Close button, the Escape key or a click outside the dialog */
function setupActionDialog(dialog, openButton) {
    openButton.addEventListener('click', ()=>dialog.showModal());
    for (const btn of dialog.querySelectorAll('.action-dialog-close-btn'))
        btn.addEventListener('click', ()=>dialog.close());
    dialog.addEventListener('click', (event)=>{
        /* the dialog has no padding, so a click on the dialog element itself is a click on the backdrop */
        if (event.target === dialog)
            dialog.close();
    });
}


/* With schemaName the file is validated with assertJson() - the page has to include validate_json.js */
function uploadJsonData(schemaName=null, defaultData=null) {
    return new Promise((resolve, reject)=>{
        const input = document.createElement('input');
        input.type = 'file';
        input.accept = 'application/json';
        input.addEventListener('change', function(event) {
            const file = event.target.files[0];
            if (!file) {
                resolve(null);
                return;
            }
            const reader = new FileReader();
            reader.onload = function(event) {
                try {
                    const parsed = JSON.parse(event.target.result);
                    if (!schemaName) {
                        resolve(parsed);
                        return;
                    }
                    assertJson(parsed, schemaName, defaultData).then((result)=>{
                        if (result.status === "ok")
                            resolve(result.data);
                        else
                            reject(result.message);
                    }).catch(reject);
                } catch (error) {
                    reject(error);
                }
            };
            reader.readAsText(file);
        });
        input.click();
    });
}


/* The setup wizard (setup.html) can be skipped for an hour (in this browser tab) */
const SETUP_WIZARD_SKIP_KEY = 'setupWizardSkippedAt';
const SETUP_WIZARD_SKIP_TIME_MS = 3600 * 1000;


function setupWizardSkipped() {
    try {
        const skippedAt = Number(sessionStorage.getItem(SETUP_WIZARD_SKIP_KEY));
        return skippedAt > 0 && Date.now() - skippedAt < SETUP_WIZARD_SKIP_TIME_MS;
    } catch {
        return false;
    }
}


function skipSetupWizard() {
    try {
        sessionStorage.setItem(SETUP_WIZARD_SKIP_KEY, String(Date.now()));
    } catch {}
}


function clearSetupWizardSkip() {
    try {
        sessionStorage.removeItem(SETUP_WIZARD_SKIP_KEY);
    } catch {}
}


/* navigator.clipboard works only in a secure context (HTTPS) - over HTTP the old execCommand is used */
async function copyTextToClipboard(text) {
    try {
        if (navigator.clipboard && window.isSecureContext) {
            await navigator.clipboard.writeText(text);
            return true;
        }
    } catch {}
    const area = document.createElement('textarea');
    area.value = text;
    area.setAttribute('readonly', '');
    area.style.position = 'fixed';
    area.style.opacity = '0';
    document.body.appendChild(area);
    area.select();
    let result = false;
    try {
        result = document.execCommand('copy');
    } catch {}
    area.remove();
    return result;
}


/* Reading the clipboard is not possible over HTTP - the user pastes the text into a prompt instead */
async function readTextFromClipboard(promptText='Paste the text here:') {
    try {
        if (navigator.clipboard && navigator.clipboard.readText && window.isSecureContext)
            return await navigator.clipboard.readText();
    } catch {}
    return prompt(promptText);
}


async function copyJsonToClipboard(data) {
    const text = JSON.stringify(data, null, 4);
    if (await copyTextToClipboard(text))
        alert('Copied to the clipboard.');
    else
        prompt('Copying failed. Copy the text manually:', text);
}


const $id = (id)=>document.getElementById(id);
const $new = (...args)=>document.createElement(...args);


function renderMenuOnElement(element) {
    element.innerHTML = '';
    for(let [label, link] of Object.entries(MENU_ITEMS)) {
        if (location.pathname.startsWith(link))
            continue;
        const btn = $new('button');
        btn.classList = ['main-page-button', 'link-button'];
        btn.textContent = label;
        addLinkToButton(btn, link);
        element.appendChild(btn);
    }
}


Array.from(document.getElementsByClassName('main-menu')).forEach(renderMenuOnElement);
