"use strict";

const fs = require("node:fs");
const path = require("node:path");
const os = require("node:os");
const crypto = require("node:crypto");

const names = { compiler: "blit", languageServer: "blitls", debugger: "blitdbg", profiler: "blitprof" };

function searchPaths(platform, env, home) {
    const windows = platform === "win32";
    const p = windows ? path.win32 : path.posix;
    const paths = (env.PATH ?? env.Path ?? "").split(p.delimiter).map(s => s.replace(/^"(.*)"$/, "$1"));
    if (windows) {
        for (const base of [env.LOCALAPPDATA, env.ProgramFiles]) {
            if (base) paths.push(p.join(base, "Blit", "bin"));
        }
    } else {
        paths.push(p.join(home, ".local/blit/bin"), "/opt/blit/bin", "/usr/local/blit/bin", "/usr/local/bin");
        if (platform === "darwin") paths.push("/opt/homebrew/bin");
    }
    // Never search a workspace via an empty or relative PATH entry.
    return [...new Set(paths.filter(p.isAbsolute))];
}

function inspect(file) {
    try {
        const real = fs.realpathSync(file);
        const stat = fs.statSync(real);
        if (!stat.isFile()) return { file, error: "Expected an executable file" };
        fs.accessSync(real, fs.constants.X_OK);
        return { file: real, stamp: [stat.ino, stat.size, stat.mtimeMs, stat.ctimeMs].join("/") };
    } catch (e) {
        const error = e.code === "ENOENT" ? "Missing executable" :
            e.code === "EACCES" ? "Permission denied. Check execute permissions" : e.message;
        return { file, error };
    }
}

function metadata(bin, name) {
    try {
        return fs.readFileSync(path.join(bin, "../share/blit", name), "utf8").trim();
    } catch (e) {
        return e.code === "ENOENT" ? undefined : "Unreadable " + name + " (" + e.code + ")";
    }
}

function discover(overrides = {}, dirs = searchPaths(process.platform, process.env, os.homedir())) {
    const suffix = process.platform === "win32" ? ".exe" : "";
    const explicit = {};
    const candidates = new Set();
    const notes = [];
    for (const key of Object.keys(names)) {
        const value = overrides[key];
        if (!value) continue;
        if (typeof value !== "string") {
            explicit[key] = { file: names[key], error: "Set a string executable path" };
            continue;
        }
        if (path.isAbsolute(value)) {
            explicit[key] = inspect(value);
        } else if (path.basename(value) === value) {
            const exe = suffix && !/\.exe$/i.test(value) ? value + suffix : value;
            const found = dirs.map(dir => inspect(path.join(dir, exe))).find(t => !t.error);
            explicit[key] = found ?? { file: value, error: "Command not found. Set an absolute path" };
        } else {
            explicit[key] = { file: value, error: "Set an absolute executable path" };
        }
        if (!explicit[key].error) candidates.add(path.dirname(explicit[key].file));
    }
    const pinned = candidates.size > 0;
    if (!pinned) {
        for (const dir of dirs) {
            for (const name of ["blit", "blitls"]) {
                const tool = inspect(path.join(dir, name + suffix));
                if (!tool.error) candidates.add(path.dirname(tool.file));
                else if (tool.error !== "Missing executable") notes.push(tool.file + " — " + tool.error);
            }
        }
    }
    let best;
    for (const bin of [...candidates, undefined]) {
        const version = bin && metadata(bin, "sdk-version.txt");
        const incompatible = version !== undefined && !/^0\.4\.\d+$/.test(version);
        const tools = {};
        for (const [key, name] of Object.entries(names)) {
            const tool = { ...(explicit[key] ?? (bin ? inspect(path.join(bin, name + suffix)) :
                { file: name, error: "SDK not found. Add its bin directory to PATH" })) };
            tool.override = !!explicit[key];
            if (!tool.error && path.dirname(tool.file) !== bin) {
                tool.error = "Different SDK directory (" + (metadata(path.dirname(tool.file), "sdk-version.txt") ??
                    "unknown version") + "). Select tools from one SDK";
            }
            if (incompatible) tool.error ??= "Incompatible SDK " + version + ". Select Blit 0.4.x";
            tools[key] = tool;
        }
        // Prefer a working versioned pair, then a development build, then partial installations.
        const score = incompatible ? -1 : !bin ? -2 :
            (tools.languageServer.error ? 0 : 8) + (tools.compiler.error ? 0 : 4) +
            (version ? 2 : 0) + (!tools.debugger.error && !tools.profiler.error ? 1 : 0);
        if (!best || score > best.score) best = { bin, version, tools, score, notes };
        if (pinned) break;
        if (incompatible) notes.push("Skipped incompatible SDK " + version + " in " + bin);
    }
    if (best.bin) best.revision = metadata(best.bin, "sdk-revision.txt");
    return best;
}

async function verify(sdk) {
    const manifest = sdk.bin && metadata(sdk.bin, "sdk-tools.sha256");
    if (manifest === undefined) {
        sdk.notes.push("No tool checksums. Version is based on SDK metadata only.");
        return sdk;
    }
    sdk.notes.push("Checking installed binaries against sdk-tools.sha256.");
    await Promise.all(Object.entries(sdk.tools).map(async ([key, tool]) => {
        if (tool.error) return;
        const name = names[key] + (process.platform === "win32" ? ".exe" : "");
        const digest = manifest.split(/\r?\n/).find(line => line.endsWith("  bin/" + name))?.slice(0, 64);
        try {
            const hash = crypto.createHash("sha256");
            for await (const block of fs.createReadStream(tool.file)) hash.update(block);
            if (hash.digest("hex") !== digest) {
                tool.error = "SDK checksum mismatch. Restore " + name + " from the same SDK";
            }
        } catch (e) {
            tool.error = e.message;
        }
    }));
    return sdk;
}

function changed(sdk) {
    return Object.values(sdk.tools).some(tool => !tool.error && inspect(tool.file).stamp !== tool.stamp);
}

module.exports = { discover, verify, changed, searchPaths, names };
