/* The firmware is sent in parts, the next one after the device has confirmed that the previous one is in the flash,
   so the progress bar shows the real progress. (The progress events of a single upload do not: the browser counts
   the data put into its own network buffers, which hold a large part of the file.) */
const UPDATE_PART_SIZE = 64 * 1024;
/* only to end the lock of the page when the device disappears; the device itself gives up after 15 s without data */
const UPDATE_PART_TIMEOUT_MS = 60 * 1000;
const UPDATE_RESTART_TIMEOUT_MS = 60 * 1000;


/* Resolves to null or to the error message of the device, rejects when it is not known whether the part has been written.
   409 for the last part: the browser repeated the request on its own (a broken connection) after the device had restarted. */
async function sendFirmwarePart(fileData, offset) {
    const response = await fetch('/update?offset=' + offset + '&total=' + fileData.length, {
        method: 'POST',
        headers: {'Accept': 'application/json'},
        body: fileData.subarray(offset, offset + UPDATE_PART_SIZE),
        signal: AbortSignal.timeout(UPDATE_PART_TIMEOUT_MS)
    });
    const result = await response.json();
    if (response.status === 409 && offset + UPDATE_PART_SIZE >= fileData.length)
        throw new Error(result.message);
    return result.status === 'ok' ? null : (result.message || 'HTTP ' + response.status);
}


/* Not fetchVersion(): it has no time limit, and a restarting device may not answer at all */
async function fetchFirmwareVersion(timeout) {
    const response = await fetch('/version_info.json', {signal: AbortSignal.timeout(timeout)});
    const data = await response.json();
    return [data.version, data.date, data.time].join(' ');
}


/* The version after the restart, null - the device has not answered (e.g. it got another address) */
async function waitForFirmwareVersion() {
    const start = Date.now();
    while (Date.now() - start < UPDATE_RESTART_TIMEOUT_MS) {
        await new Promise((resolve)=>setTimeout(resolve, 2000));
        try {
            return await fetchFirmwareVersion(5000);
        } catch {}
    }
    return null;
}


/* Returns the message for the user */
async function updateFirmware(fileData) {
    const successMessage = 'Success! Wait until the controller connects to your network again and then refresh this page.';

    let currentVersion;
    try {
        currentVersion = await fetchFirmwareVersion(REQUEST_TIMEOUT_MS);
    } catch {
        return 'The device is not responding. The update has not been started.';
    }

    setInterfaceLock(document.body, 'Updating the firmware. Do not turn off the device.');
    for (let offset = 0; offset < fileData.length; offset += UPDATE_PART_SIZE) {
        setInterfaceLockProgress(document.body, offset / fileData.length);
        try {
            const error = await sendFirmwarePart(fileData, offset);
            if (error !== null)
                return 'Update error: ' + error + '. The firmware has not been changed.';
        } catch (error) {
            console.warn('Sending the firmware failed: ' + error);
            /* the device never activates an incomplete file */
            if (offset + UPDATE_PART_SIZE < fileData.length)
                return 'The connection with the device was interrupted. The firmware has not been changed.';
            break;
        }
        if (offset + UPDATE_PART_SIZE >= fileData.length)
            return successMessage;
    }

    /* the device may have restarted before its response was delivered */
    setInterfaceLock(document.body, 'Waiting for the device to restart...');
    const newVersion = await waitForFirmwareVersion();
    if (newVersion !== null && newVersion !== currentVersion)
        return successMessage;
    return 'There was a problem with the network connection. But it is possible that the device just restarted before it sent a response that everything is ok, so refresh this page and check if the version has changed.';
}


$id('update-btn').addEventListener('click', async function(e) {
    e.preventDefault();
    const fileInput = $id('update-file');
    const file = fileInput.files[0];
    if (!file || file.size === 0) {
        alert('Select the firmware file first.');
        return;
    }

    let fileData;
    try {
        fileData = await file.bytes();
    } catch (error) {
        console.error(error);
        alert('The browser cannot read the selected file (' + error.name + '). Check that the file still exists, has not been changed since it was selected and that you have permission to read it, then select it again.');
        return;
    }

    alert(await withInterfaceLock(document.body, 'Preparing the update...', ()=>updateFirmware(fileData)));
});


fetchVersion().then(([version, hardware, resources])=>{
    $id('version-span').textContent = "Current version: " + version;
    $id('hardware-span').textContent = "Hardware: " + hardware;
    $id('resources-span').textContent = "Resources: " + resources;
});
