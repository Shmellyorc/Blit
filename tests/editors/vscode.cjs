"use strict";

const assert = require("node:assert/strict");
const path = require("node:path");
const vscode = require("vscode");

async function until(predicate, description, milliseconds = 15000) {
    const until = Date.now() + milliseconds;
    while (Date.now() < until) {
        const result = await predicate();
        if (result) {
            return result;
        }
        await new Promise(resolve => setTimeout(resolve, 60));
    }
    throw new Error(`Timed out waiting for ${description}`);
}

async function run() {
    const sdk = process.env.BLIT_EDITOR_SDK;
    const folder = vscode.workspace.workspaceFolders?.[0];
    assert.ok(sdk && folder);
    const configuration = vscode.workspace.getConfiguration("blit", folder.uri);
    const suffix = process.platform === "win32" ? ".exe" : "";
    await configuration.update("languageServer.path", path.join(sdk, `blitls${suffix}`), vscode.ConfigurationTarget.Global);
    await configuration.update("debugger.path", path.join(sdk, `blitdbg${suffix}`), vscode.ConfigurationTarget.Global);
    const document = await vscode.workspace.openTextDocument(vscode.Uri.joinPath(folder.uri, "main.bl"));
    assert.equal(document.languageId, "blit");
    await vscode.window.showTextDocument(document);
    const extension = vscode.extensions.getExtension("blit-language.blit");
    assert.ok(extension);
    await extension.activate();

    const position = new vscode.Position(1, 16);
    const definitions = await until(async () => {
        const found = await vscode.commands.executeCommand("vscode.executeDefinitionProvider", document.uri, position);
        return found?.length ? found : undefined;
    }, "Blit definition");
    assert.ok(definitions.some(found => (found.uri ?? found.targetUri).path.endsWith("/library.bl")));
    const hovers = await vscode.commands.executeCommand("vscode.executeHoverProvider", document.uri, position);
    const hoverText = hovers.flatMap(hover => hover.contents).map(contents =>
        (typeof contents === "string" ? contents : contents.value).replace(/\u00a0|&nbsp;/g, " "));
    assert.ok(hoverText.some(text => text.includes("fn score")), JSON.stringify(hoverText));

    const outputs = [];
    let stopped;
    let terminated;
    const tracker = vscode.debug.registerDebugAdapterTrackerFactory("blit", {
        createDebugAdapterTracker() {
            return {
                onDidSendMessage(message) {
                    if (message.event === "stopped") {
                        stopped = message.body;
                    }
                    if (message.event === "output" && message.body.category === "stdout") {
                        outputs.push(message.body.output);
                    }
                    if (message.event === "terminated") {
                        terminated = true;
                    }
                },
            };
        },
    });
    try {
        const started = await vscode.debug.startDebugging(folder, {
            type: "blit", request: "launch", name: "Blit editor test",
            program: document.uri.fsPath, cwd: folder.uri.fsPath, stopOnEntry: true,
        });
        assert.ok(started);
        const event = await until(() => stopped, "adapter entry stop");
        assert.equal(event.reason, "entry");
        const session = vscode.debug.activeDebugSession;
        const trace = await session.customRequest("stackTrace", { threadId: event.threadId });
        assert.ok(trace.stackFrames.length);
        await session.customRequest("continue", { threadId: event.threadId });
        await until(() => terminated, "adapter termination");
        assert.equal(outputs.join(""), "10\n");
    } finally {
        tracker.dispose();
        const active = vscode.debug.activeDebugSession;
        if (active && !terminated) {
            await vscode.debug.stopDebugging(active).then(undefined, () => {});
        }
    }
    console.log("Blit VS Code language and debugger integration verified");
}

module.exports = { run };
