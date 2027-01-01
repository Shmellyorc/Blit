"use strict";

const path = require("node:path");
const vscode = require("vscode");
const { LanguageClient, TransportKind } = require("vscode-languageclient/node");

const fs = require("node:fs");
const execFile = require("node:util").promisify(require("node:child_process").execFile);
const { discover, verify, changed, names } = require("./sdk");

let sdk;
let pending = Promise.resolve();
const sessions = [];

function settings() {
    return vscode.workspace.getConfiguration("blit");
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

function resolveSdk() {
    const config = settings();
    return verify(discover(Object.fromEntries(Object.keys(names).map(key => [key, config.get(key + ".path")]))));
}

function executable(key) {
    if (changed(sdk)) throw new Error("SDK files changed. Run Blit: Restart Language Server before launching tools.");
    const tool = sdk.tools[key];
    if (tool.error) throw new Error(tool.file + " — " + tool.error + ". Run Blit: Doctor.");
    return tool.file;
}

function profileTask(document, report) {
    const folder = vscode.workspace.getWorkspaceFolder(document.uri);
    const root = folder?.uri.fsPath ?? path.dirname(document.uri.fsPath);
    const config = settings();
    const args = ["--root", root, "--output", report.fsPath, "--samples", String(config.get("profiler.samples", 4096))];
    if (config.get("profiler.gpu", false)) args.push("--gpu");
    args.push("--", document.uri.fsPath);
    return new vscode.Task({ type: "blit", task: "profile" },
        folder ?? vscode.TaskScope.Global, "Profile current script", "Blit",
        new vscode.ProcessExecution(executable("profiler"), args, { cwd: root }));
}

async function profileScript() {
    const document = vscode.window.activeTextEditor?.document;
    if (!document || document.uri.scheme !== "file" || document.languageId !== "blit") return;
    await pending;
    executable("profiler");
    const folder = vscode.workspace.getWorkspaceFolder(document.uri);
    const root = folder?.uri.fsPath ?? path.dirname(document.uri.fsPath);
    const report = await vscode.window.showSaveDialog({
        defaultUri: vscode.Uri.file(path.join(root, "blit-profile.json")),
        filters: { "JSON reports": ["json"] },
    });
    if (!report || report.scheme !== "file" || (document.isDirty && !(await document.save()))) return;
    await vscode.tasks.executeTask(profileTask(document, report));
}

async function doctor(context, output) {
    const current = await resolveSdk();
    const report = [
        vscode.env.appName + " " + vscode.version + " / Blit extension " + context.extension.packageJSON.version,
        "SDK directory — " + (current.bin ?? "not found"),
        ...current.notes,
    ];
    if (current.revision) report.push("SDK revision — " + current.revision);
    if (current.bin !== sdk?.bin || current.version !== sdk?.version || (sdk && changed(sdk))) {
        report.push("SDK changed. Run Blit: Restart Language Server.");
    }
    for (const [key, tool] of Object.entries(current.tools)) {
        let status = tool.error;
        if (!status) {
            try {
                const result = await execFile(tool.file, ["--help"], { timeout: 3000, windowsHide: true });
                status = result.stdout.includes("Usage: " + names[key] + " ") ? "ready" : "unexpected executable";
            } catch (e) {
                status = "Cannot launch. Check required libraries and architecture. " + e.message;
            }
        }
        report.push(names[key] + (tool.override ? " (override)" : "") + " — " + tool.file +
            " / SDK " + (current.version || "unverified") + " / " + status);
    }
    const schema = "schemas/blit.project.schema.json";
    for (const [name, file] of [["Extension", context.asAbsolutePath(schema)],
        ["SDK", current.bin && path.join(current.bin, "../share/blit", schema)]]) {
        report.push(name + " schema — " + (file && fs.existsSync(file) ? file : "missing"));
    }
    for (const folder of vscode.workspace.workspaceFolders ?? []) {
        const file = path.join(folder.uri.fsPath, "blit.project");
        let project = "no blit.project (standalone scripts supported)";
        if (fs.existsSync(file)) {
            try {
                const manifest = JSON.parse(fs.readFileSync(file, "utf8"));
                const entry = manifest.entry ?? "main.bl";
                project = file + " / " + entry;
                if (!fs.existsSync(path.join(folder.uri.fsPath, entry))) project += " (entry missing)";
            } catch (e) {
                project = file + " — " + e.message;
            }
        }
        report.push(folder.name + " — " + project);
    }
    for (const session of sessions) {
        report.push("BlitLS " + (session.folder?.name ?? "standalone") + " — " +
            (session.client.isRunning() ? "running" : session.error ?? "stopped. Run Blit: Restart Language Server"));
    }
    if (!sessions.length) report.push("BlitLS not started. Check the tool paths above.");
    const text = report.join("\n");
    output.clear();
    output.appendLine(text);
    output.show(true);
    return text;
}

async function stop() {
    await Promise.all(sessions.splice(0).map(async ({ client, watcher }) => {
        watcher?.dispose();
        await client.dispose().catch(error => console.warn("BlitLS shutdown", error.message));
    }));
}

async function start(folder, output) {
    const selector = { scheme: "file", language: "blit" };
    if (folder) selector.pattern = new vscode.RelativePattern(folder, "**/*");
    const watcher = folder && vscode.workspace.createFileSystemWatcher(
        new vscode.RelativePattern(folder, "**/{*.bl,blit.project}"));
    const client = new LanguageClient(
        "blit", "Blit Language Server",
        { command: executable("languageServer"), transport: TransportKind.stdio },
        {
            documentSelector: [selector],
            workspaceFolder: folder,
            outputChannel: output,
            synchronize: { configurationSection: "blit.completion", fileEvents: watcher },
            initializationOptions: {
                builtinDocuments: true,
                assetPathCompletionCommand: "editor.action.triggerSuggest",
                functionArgumentPlaceholders: settings().get("completion.functionArguments", false),
            },
        });
    const session = { folder, client, watcher };
    sessions.push(session);
    try {
        await client.start();
    } catch (error) {
        session.error = "Initialization failed. " + error.message;
        output.appendLine(session.error);
        vscode.window.showErrorMessage("BlitLS failed to initialize. Run Blit: Doctor for details.");
    }
}

async function activate(context) {
    const output = vscode.window.createOutputChannel("Blit");
    const health = vscode.window.createOutputChannel("Blit Doctor");
    function restart() {
        pending = pending.then(async () => {
            await stop();
            sdk = await resolveSdk();
            executable("languageServer");
            const folders = vscode.workspace.workspaceFolders?.filter(f => f.uri.scheme === "file");
            await Promise.all((folders?.length ? folders : [undefined]).map(folder => start(folder, output)));
        }).catch(error => {
            output.appendLine(error.message);
            vscode.window.showErrorMessage(error.message);
        });
        return pending;
    }
    context.subscriptions.push(output, health,
        vscode.commands.registerCommand("blit.doctor", () => doctor(context, health)),
        vscode.commands.registerCommand("blit.restartServer", restart),
        vscode.commands.registerCommand("blit.profileScript", profileScript),
        vscode.workspace.onDidChangeWorkspaceFolders(restart),
        vscode.workspace.onDidChangeConfiguration(event => {
            if (Object.keys(names).some(key => event.affectsConfiguration("blit." + key + ".path"))) restart();
        }),
        vscode.debug.registerDebugConfigurationProvider("blit", {
            resolveDebugConfiguration: defaultDebugConfiguration,
        }),
        vscode.debug.registerDebugAdapterDescriptorFactory("blit", {
            async createDebugAdapterDescriptor() {
                await pending;
                return new vscode.DebugAdapterExecutable(executable("debugger"), ["--stdio"]);
            },
        }),
        vscode.workspace.registerTextDocumentContentProvider("blit-builtin", {
            async provideTextDocumentContent(uri, token) {
                await pending;
                const type = uri.path.replace(/^\//, "").replace(/\.md$/, "");
                return sessions.find(s => s.client.isRunning())?.client.sendRequest("blit/builtinReference", { type }, token);
            },
        }));
    await restart();
}

async function deactivate() {
    await pending;
    await stop();
}

module.exports = { activate, deactivate, profileTask };
