"use strict";

const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const crypto = require("node:crypto");
const { test } = require("node:test");
const { discover, changed, names, searchPaths, verify } = require("../../editors/vscode/sdk");

test("search only absolute directories on each platform", () => {
    assert.deepEqual(searchPaths("win32", {
        Path: ';"C:\\With Spaces\\bin";.;C:\\Tools;', LOCALAPPDATA: "C:\\Local", ProgramFiles: "C:\\Programs",
    }, "C:\\Home"), ["C:\\With Spaces\\bin", "C:\\Tools", "C:\\Local\\Blit\\bin", "C:\\Programs\\Blit\\bin"]);
    assert.deepEqual(searchPaths("linux", { PATH: ":.:relative:/sdk/bin:/sdk/bin" }, "/home/dev"),
        ["/sdk/bin", "/home/dev/.local/blit/bin", "/opt/blit/bin", "/usr/local/blit/bin", "/usr/local/bin"]);
    assert(searchPaths("darwin", {}, "/Users/dev").includes("/opt/homebrew/bin"));
});

test("SDK choice, missing files, overrides, upgrades and integrity", async t => {
    const root = fs.realpathSync(fs.mkdtempSync(path.join(os.tmpdir(), "blit sdk ")));
    t.after(() => fs.rmSync(root, { recursive: true, force: true }));
    const suffix = process.platform === "win32" ? ".exe" : "";
    const file = (dir, name) => path.join(dir, name + suffix);
    function install(directory, version) {
        const bin = path.join(root, directory, "bin");
        const share = path.join(root, directory, "share/blit");
        fs.mkdirSync(bin, { recursive: true });
        fs.mkdirSync(share, { recursive: true });
        if (version) fs.writeFileSync(path.join(share, "sdk-version.txt"), version + "\n");
        for (const name of Object.values(names)) fs.writeFileSync(file(bin, name), name, { mode: 0o755 });
        return bin;
    }
    const old = install("old", "0.3.1");
    const main = install("main", "0.4.0");
    const next = install("next", "0.4.1");
    const dev = install("build");
    const paths = [old, dev, main, next];
    assert.equal(discover({}, paths).bin, main);
    assert.equal(discover({}, [dev]).version, undefined);
    assert.match(discover({}, []).tools.languageServer.error, /not found/);
    assert.match(discover({}, [old]).tools.languageServer.error, /Incompatible/);
    assert.match(discover({ compiler: file(old, "blit") }, paths).tools.languageServer.error, /Incompatible/);
    assert.match(discover({ languageServer: file(main, "missing") }, paths).tools.languageServer.error, /Missing/);
    assert.match(discover({ compiler: "./blit" }, paths).tools.compiler.error, /absolute/);
    for (const [key, name] of Object.entries(names)) {
        const choice = discover({ [key]: file(next, name) }, paths);
        assert.equal(choice.bin, next);
        assert.equal(choice.tools[key].override, true);
    }
    assert.match(discover({ compiler: file(main, "blit"), debugger: file(next, "blitdbg") }, paths)
        .tools.debugger.error, /Different SDK/);
    fs.unlinkSync(file(main, "blitprof"));
    assert.equal(discover({}, paths).bin, next);
    assert.match(discover({ languageServer: file(main, "blitls") }, paths).tools.profiler.error, /Missing/);
    if (process.platform !== "win32") {
        fs.symlinkSync(file(old, "blitprof"), file(main, "blitprof"));
        assert.match(discover({}, [main]).tools.profiler.error, /Different SDK/);
        fs.chmodSync(file(main, "blitdbg"), 0o644);
        assert.match(discover({}, [main]).tools.debugger.error, /Permission denied/);
        fs.symlinkSync(file(next, "blit"), path.join(root, "blit"));
        assert.equal(discover({}, [root]).bin, next);
    }
    const manifest = Object.values(names).map(name => crypto.createHash("sha256").update(name).digest("hex") +
        "  bin/" + name + suffix).join("\n");
    fs.writeFileSync(path.join(next, "../share/blit/sdk-tools.sha256"), manifest);
    const before = await verify(discover({}, [next]));
    assert(Object.values(before.tools).every(tool => !tool.error));
    assert(!changed(before));
    fs.appendFileSync(file(next, "blitprof"), "old");
    assert(changed(before));
    const after = await verify(discover({}, [next]));
    assert.match(after.tools.profiler.error, /checksum mismatch/);
    assert(!after.tools.languageServer.error);
});
