"use strict";

// Run in a disposable two-folder workspace with an SDK on PATH.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vscode = require("vscode");
const command = (...args) => vscode.commands.executeCommand(...args);

async function until(test, reason) {
    for (let i = 0; i < 150; ++i) {
        if (await test()) return;
        await new Promise(resolve => setTimeout(resolve, 100));
    }
    throw new Error("Timed out waiting for " + reason);
}

exports.run = async () => {
    const [first, second] = vscode.workspace.workspaceFolders;
    const extension = vscode.extensions.getExtension("Shmellyorc.blit");
    const original = await vscode.workspace.openTextDocument(vscode.Uri.joinPath(first.uri, "main.bl"));
    await vscode.window.showTextDocument(original);
    await extension.activate();
    const uri = vscode.Uri.joinPath(second.uri, "check.bl");
    const library = vscode.Uri.joinPath(second.uri, "library.bl");
    const text = 'import "/library.bl" as api\nprint(api.score(1))\n';
    fs.writeFileSync(library.fsPath, "export fn score(n : number) -> number\n    return n + 10\nend\n");
    fs.writeFileSync(uri.fsPath, text);
    const doc = await vscode.workspace.openTextDocument(uri);
    const editor = await vscode.window.showTextDocument(doc);
    const location = async () => {
        const refs = await command("vscode.executeDefinitionProvider", uri, new vscode.Position(1, 12));
        return refs?.some(ref => (ref.uri ?? ref.targetUri).fsPath === library.fsPath);
    };
    await until(location, "second project's own library");
    console.log("Independent project roots verified");
    const doctor = () => command("blit.doctor");
    let report = await doctor();
    console.log(report);
    assert.equal(report.match(/\/ ready/g)?.length, 4);
    assert.equal(report.match(/— running/g)?.length, 2);
    assert.match(report, /Extension schema — .*blit\.project\.schema\.json/);
    assert.match(report, /blit\.project \/ main\.bl/);
    const change = value => editor.edit(edit => edit.replace(new vscode.Range(
        doc.positionAt(0), doc.positionAt(doc.getText().length)), value));
    const problems = () => vscode.languages.getDiagnostics(uri).filter(d => d.source === "blit");
    const errors = Array.from({ length: 250 }, (_, i) => 'import "./missing' + i + '.bl"\n').join("");
    assert(await change(errors + text));
    await until(() => problems().length === 250, "250 import errors");
    assert(problems().every(d => d.code === "BL3001"));
    const refs = await command("vscode.executeDefinitionProvider", uri, new vscode.Position(251, 12));
    assert(refs.some(ref => (ref.uri ?? ref.targetUri).fsPath === library.fsPath));
    assert(await change(text));
    await until(() => !problems().length, "cleared diagnostics");
    console.log("250 simultaneous diagnostics, definition and recovery passed");

    const config = vscode.workspace.getConfiguration("blit");
    const global = vscode.ConfigurationTarget.Global;
    await config.update("languageServer.path", path.join(second.uri.fsPath, "absent"), global);
    await command("blit.restartServer");
    report = await doctor();
    assert.match(report, /Missing executable/);
    assert.match(report, /not started/);
    await config.update("languageServer.path", undefined, global);
    await command("blit.restartServer");
    await until(location, "navigation after repair");
    console.log("Missing server, Doctor and restart recovery passed");

    if (process.env.BLIT_PREVIOUS_SDK) {
        const previous = process.env.BLIT_PREVIOUS_SDK;
        const suffix = process.platform === "win32" ? ".exe" : "";
        await config.update("compiler.path", path.join(previous, "blit" + suffix), global);
        await command("blit.restartServer");
        assert((await doctor()).includes("SDK directory — " + previous));
        await config.update("debugger.path", path.join(process.env.BLIT_EDITOR_SDK, "blitdbg" + suffix), global);
        await command("blit.restartServer");
        assert.match(await doctor(), /Different SDK directory/);
        await config.update("debugger.path", undefined, global);
        await config.update("compiler.path", undefined, global);
        await command("blit.restartServer");
        assert((await doctor()).includes("SDK directory — " + process.env.BLIT_EDITOR_SDK));
        await until(location, "navigation after upgrading SDK");
        console.log("SDK upgrade, mismatch detection and automatic recovery passed");
    }

    const reportFile = vscode.Uri.joinPath(second.uri, "report.json");
    await config.update("profiler.samples", 7, global);
    const task = require(path.join(extension.extensionPath, "extension.js")).profileTask(doc, reportFile);
    assert.equal(task.execution.process, path.join(process.env.BLIT_EDITOR_SDK,
        process.platform === "win32" ? "blitprof.exe" : "blitprof"));
    assert(task.execution.args.includes("7"));
    assert(await doc.save());
    await vscode.tasks.executeTask(task);
    await until(() => fs.existsSync(reportFile.fsPath), "profile report");
    const result = JSON.parse(fs.readFileSync(reportFile.fsPath, "utf8"));
    assert(result.complete && result.exitCode === 0);
    console.log("Profile task, root, sample setting and JSON verified");
    assert(vscode.workspace.updateWorkspaceFolders(1, 1));
    await until(async () => (await doctor()).match(/— running/g)?.length === 1, "folder removal");
    assert(vscode.workspace.updateWorkspaceFolders(1, 0, { uri: second.uri }));
    await until(location, "navigation after folder add");
    console.log("Workspace remove and add passed");
};
