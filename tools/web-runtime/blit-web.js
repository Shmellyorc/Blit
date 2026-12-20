const canvas = document.getElementById("blit-canvas");
const display = document.getElementById("display");
const fullscreen = document.getElementById("fullscreen");
const play = document.getElementById("play");
const status = document.getElementById("status");
const name = document.getElementById("game-name");

let player;
let storageMessage = "";
let lastError = "";

function stop(message) {
    status.textContent = message;
    play.disabled = true;
    fullscreen.hidden = true;
}

async function fetchFile(url) {
    const response = await fetch(url);
    if (!response.ok) {
        throw new Error(`Could not load ${url} (HTTP ${response.status}).`);
    }
    return response;
}

async function loadUnicode() {
    const response = await fetchFile("./blit-unicode.dat.gz");
    const bytes = new Uint8Array(await response.arrayBuffer());
    if (bytes[0] !== 0x1f || bytes[1] !== 0x8b) {
        return bytes;
    }
    const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream("gzip"));
    return new Uint8Array(await new Response(stream).arrayBuffer());
}

async function lockStorage(id) {
    if (!navigator.locks) {
        return () => {};
    }
    return new Promise((resolve, reject) => {
        navigator.locks.request(`blit-save-${id}`, {ifAvailable: true}, lock => {
            if (lock) {
                return new Promise(release => resolve(release));
            }
            resolve(null);
        }).catch(reject);
    });
}

async function openStorage(player, game) {
    const id = game.id;
    if (typeof id !== "string" || !/^[a-z0-9.-]{1,96}$/.test(id) || id === "." || id === "..") {
        throw new Error("The game has an invalid project identifier.");
    }
    const directory = `/saves/${id}`;
    const fs = player.FS;
    fs.mkdirTree(directory);
    let mounted = false;
    let release;
    try {
        release = await lockStorage(id);
        if (release) {
            fs.mount(player.IDBFS, {autoPersist: true}, directory);
            mounted = true;
            await new Promise((resolve, reject) => fs.syncfs(true, error => error ? reject(error) : resolve()));
            window.addEventListener("pagehide", event => {
                if (!event.persisted) {
                    release();
                }
            });
        } else {
            storageMessage = "Another tab is using this game's saves. Saves in this tab are temporary.";
        }
    } catch (error) {
        if (mounted) {
            fs.unmount(directory);
        }
        release?.();
        storageMessage = "Saves are available for this session only.";
        console.warn("Persistent browser storage is unavailable.", error);
    }
    fs.chdir(directory);
}

fullscreen.addEventListener("click", async () => {
    try {
        if (document.fullscreenElement === display) {
            await document.exitFullscreen();
        } else {
            await display.requestFullscreen();
        }
        canvas.focus();
    } catch (error) {
        status.textContent = `Fullscreen is unavailable. ${error.message}`;
    }
});

document.addEventListener("fullscreenchange", () => {
    fullscreen.textContent = document.fullscreenElement === display ? "Exit fullscreen" : "Fullscreen";
    window.dispatchEvent(new Event("resize"));
});

play.addEventListener("click", () => {
    play.hidden = true;
    canvas.hidden = false;
    canvas.focus({preventScroll: true});
    fullscreen.hidden = !document.fullscreenEnabled;
    status.textContent = storageMessage;
    try {
        player.callMain(["--package"]);
    } catch (error) {
        stop(lastError || error.message);
    }
}, {once: true});

try {
    if (!window.isSecureContext || !navigator.gpu) {
        throw new Error("This game needs WebGPU in a secure browser context. Open it over HTTPS or localhost.");
    }
    if (!await navigator.gpu.requestAdapter()) {
        throw new Error("The browser could not find a WebGPU adapter for this game.");
    }
    const [loadedPlayer, config, pack, unicode] = await Promise.all([
        import("./blit-player.js").then(({default: createPlayer}) => createPlayer({
            canvas,
            noInitialRun: true,
            print: text => console.log(text),
            printErr: text => {
                if (text.includes("error[BL")) {
                    lastError = text;
                }
                console.error(text);
            },
            onAbort: reason => stop(lastError || `The game stopped unexpectedly. ${reason}`),
            onExit: code => stop(lastError || (code ? `The game exited with status ${code}.` : "Game ended.")),
        })),
        fetchFile("./game.json").then(response => response.json()),
        fetchFile("./game.blpk").then(response => response.arrayBuffer()),
        loadUnicode(),
    ]);
    player = loadedPlayer;
    name.textContent = config.name;
    document.title = config.name;
    player.FS.writeFile("/game.blpk", new Uint8Array(pack), {canOwn: true});
    player.FS.writeFile("/blit-unicode.dat", unicode, {canOwn: true});
    await openStorage(player, config);
    status.textContent = storageMessage;
    play.disabled = false;
} catch (error) {
    stop(error.message);
}
