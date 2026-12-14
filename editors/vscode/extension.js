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

async function activate(context) {
    const output = vscode.window.createOutputChannel("Blit");
    context.subscriptions.push(output);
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
    client = new LanguageClient(
        "blit",
        "Blit Language Server",
        { command, transport: TransportKind.stdio },
        {
            documentSelector: [{ scheme: "file", language: "blit" }],
            workspaceFolder: folder,
            outputChannel: output,
        },
    );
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
