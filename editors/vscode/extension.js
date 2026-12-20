"use strict";

const path = require("node:path");
const vscode = require("vscode");
const { LanguageClient, TransportKind } = require("vscode-languageclient/node");

let client;

function settings(uri) {
    return vscode.workspace.getConfiguration("blit", uri);
}

function defaultDebugConfiguration(folder, configuration) {
    const active = vscode.window.activeTextEditor?.document;
    if (!configuration.type && !configuration.request && !configuration.name) {
        if (!active || active.languageId !== "blit" || active.uri.scheme !== "file") {
            return undefined;
        }
        return {
            type: "blit",
            request: "launch",
            name: "Debug current Blit script",
            program: active.uri.fsPath,
            cwd: folder?.uri.fsPath ?? path.dirname(active.uri.fsPath),
        };
    }
    if (configuration.request === "launch" && configuration.program && !configuration.cwd) {
        return { ...configuration, cwd: folder?.uri.fsPath };
    }
    return configuration;
}

async function profileScript() {
    const document = vscode.window.activeTextEditor?.document;
    if (!document || document.uri.scheme !== "file" || document.languageId !== "blit") {
        return;
    }
    const folder = vscode.workspace.getWorkspaceFolder(document.uri);
    const root = folder?.uri.fsPath ?? path.dirname(document.uri.fsPath);
    const report = await vscode.window.showSaveDialog({
        defaultUri: vscode.Uri.file(path.join(root, "blit-profile.json")),
        filters: { "JSON reports": ["json"] },
    });
    if (!report || (document.isDirty && !(await document.save()))) {
        return;
    }
    const command = settings(document.uri).get("profiler.path", "blitprof");
    const args = ["--root", root, "--output", report.fsPath, "--", document.uri.fsPath];
    await vscode.tasks.executeTask(new vscode.Task({ type: "blit", task: "profile" },
        folder ?? vscode.TaskScope.Global, "Profile current script", "Blit",
        new vscode.ProcessExecution(command, args, { cwd: root })));
}

async function activate(context) {
    const output = vscode.window.createOutputChannel("Blit");
    context.subscriptions.push(output);
    context.subscriptions.push(vscode.commands.registerCommand("blit.profileScript", profileScript));
    context.subscriptions.push(vscode.debug.registerDebugConfigurationProvider("blit", {
        resolveDebugConfiguration: defaultDebugConfiguration,
    }));
    context.subscriptions.push(vscode.debug.registerDebugAdapterDescriptorFactory("blit", {
        createDebugAdapterDescriptor(session) {
            const command = settings(session.workspaceFolder?.uri).get("debugger.path", "blitdbg");
            return new vscode.DebugAdapterExecutable(command, ["--stdio"]);
        },
    }));

    const folder = vscode.workspace.workspaceFolders?.[0];
    const command = settings(folder?.uri).get("languageServer.path", "blitls");
    const blueprintFiles = vscode.workspace.createFileSystemWatcher("**/*.ui");
    client = new LanguageClient(
        "blit",
        "Blit Language Server",
        { command, transport: TransportKind.stdio },
        {
            documentSelector: [{ scheme: "file", language: "blit" }],
            workspaceFolder: folder,
            outputChannel: output,
            initializationOptions: {
                blueprintDocuments: true,
                builtinDocuments: true,
                assetPathCompletionCommand: "editor.action.triggerSuggest",
            },
            synchronize: { fileEvents: blueprintFiles },
        },
    );
    const blueprintChanges = new vscode.EventEmitter();
    const blueprintUri = (file) => file.with({ scheme: "blit-blueprint" });
    context.subscriptions.push(blueprintChanges, blueprintFiles,
        blueprintFiles.onDidChange((file) => blueprintChanges.fire(blueprintUri(file))),
        blueprintFiles.onDidDelete((file) => blueprintChanges.fire(blueprintUri(file))),
        vscode.workspace.registerTextDocumentContentProvider("blit-blueprint", {
            onDidChange: blueprintChanges.event,
            provideTextDocumentContent(uri, token) {
                return client.sendRequest("blit/blueprintContents", { uri: uri.toString() }, token);
            },
        }),
        vscode.workspace.registerTextDocumentContentProvider("blit-builtin", {
            provideTextDocumentContent(uri, token) {
                const type = uri.path.replace(/^\//, "").replace(/\.md$/, "");
                return client.sendRequest("blit/builtinReference", { type }, token);
            },
        }));
    try {
        await client.start();
    } catch (error) {
        output.appendLine(String(error));
    }
}

async function deactivate() {
    if (client) {
        await client.dispose();
        client = undefined;
    }
}

module.exports = { activate, deactivate };
