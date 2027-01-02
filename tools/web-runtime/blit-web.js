const canvas = document.getElementById("blit-canvas");
const startup = document.getElementById("startup");
const play = document.getElementById("play");
const status = document.getElementById("status");

let player;
let storageMessage = "";
let storageClosed;
let lastError = "";

function stop(message) {
    status.textContent = message;
    play.hidden = true;
    startup.hidden = false;
}

async function fetchFile(url, decode = response => response.arrayBuffer()) {
    try {
        const response = await fetch(url);
        if (!response.ok) {
            throw new Error(`HTTP ${response.status}`);
        }
        return await decode(response);
    } catch (error) {
        throw new Error(`Could not load ${url} (${error.message}).`, {cause: error});
    }
}

async function decodeUnicode(response) {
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

// Emscripten calls IDBFS.quit before onExit. Keep the connection open
// through the last queued write, including a second batch during a sync.
function monitorStorage(idbfs, mount) {
    // Auto-persist consumes the sync callback without reporting its error.
    // Forward it unchanged so the existing queue still drains on shutdown.
    const sync = idbfs.syncfs.bind(idbfs);
    idbfs.syncfs = (target, populate, complete) => {
        const finish = error => {
            if (error && !populate && target === mount && !storageMessage) {
                storageMessage = "Browser storage failed. Recent changes may be lost.";
                console.error(storageMessage, error);
            }
            complete(error);
        };
        try {
            if (populate || target !== mount) {
                return sync(target, populate, finish);
            }
            // A game can replace a temporary file during the async IndexedDB read.
            // Take the local snapshot immediately before reconcile reads those files.
            idbfs.getRemoteSet(target, (error, remote) => {
                if (error) {
                    return finish(error);
                }
                try {
                    idbfs.getLocalSet(target, (error, local) => {
                        if (error) {
                            return finish(error);
                        }
                        idbfs.reconcile(local, remote, finish);
                    });
                } catch (error) {
                    finish(error);
                }
            });
        } catch (error) {
            finish(error);
        }
    };

    const quit = idbfs.quit.bind(idbfs);
    idbfs.quit = () => {
        if (!mount.idbPersistState) {
            quit();
            return;
        }
        storageClosed = new Promise(resolve => {
            idbfs.onAutoPersistStateChanged = active => {
                if (!active) {
                    idbfs.onAutoPersistStateChanged = null;
                    quit();
                    resolve();
                }
            };
        });
    };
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
            const root = fs.mount(player.IDBFS, {autoPersist: true}, directory);
            mounted = true;
            // Restoring entries creates local files. Auto-saving a partial
            // restore would delete the entries we have not read yet.
            const queuePersist = player.IDBFS.queuePersist;
            player.IDBFS.queuePersist = () => {};
            await new Promise((resolve, reject) => fs.syncfs(true, error => error ? reject(error) : resolve()));
            player.IDBFS.queuePersist = queuePersist;
            monitorStorage(player.IDBFS, root.mount);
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

play.addEventListener("click", () => {
    startup.hidden = true;
    canvas.hidden = false;
    canvas.focus({preventScroll: true});
    try {
        player.callMain(["--package"]);
    } catch (error) {
        stop(lastError || error.message);
    }
}, {once: true});

try {
    if (!window.isSecureContext) {
        throw new Error("This page is not secure. Open the game over HTTPS or localhost.");
    }
    let adapter;
    try {
        adapter = await navigator.gpu?.requestAdapter();
    } catch (error) {
        console.warn("WebGPU adapter check failed. Trying WebGL 2.", error);
    }
    const gameConfig = fetchFile("./game.json", response => response.json());
    const [loadedPlayer, config, pack, unicode] = await Promise.all([
        import("./blit-player.js").then(({default: createPlayer}) => createPlayer({
            canvas,
            blitWebGL: !adapter,
            noInitialRun: true,
            print: text => console.log(text),
            printErr: text => {
                if (text.includes("error[BL")) {
                    lastError = text;
                }
                console.error(text);
            },
            onAbort: reason => stop(lastError || `The game stopped unexpectedly. ${reason}`),
            onExit: async code => {
                await storageClosed;
                const result = lastError || (code ? `The game exited with status ${code}.` : "Game ended.");
                stop(storageMessage ? `${result} ${storageMessage}` : result);
            },
        })).catch(async error => {
            const config = await gameConfig.catch(() => null);
            // A minimal module with one i64 memory, minimum one page.
            const memory64 = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 5, 3, 1, 4, 1]);
            if (config?.target === "web-wasm64" && !WebAssembly.validate(memory64)) {
                throw new Error("This browser does not support WebAssembly Memory64. A WASM32 build is required.");
            }
            throw error;
        }),
        gameConfig,
        fetchFile("./game.blpk"),
        fetchFile("./blit-unicode.dat.gz", decodeUnicode),
    ]);
    player = loadedPlayer;
    document.title = config.name;
    player.FS.writeFile("/game.blpk", new Uint8Array(pack), {canOwn: true});
    player.FS.writeFile("/blit-unicode.dat", unicode, {canOwn: true});
    await openStorage(player, config);
    status.textContent = storageMessage;
    play.disabled = false;
} catch (error) {
    stop(error.message);
}
