"use strict";

const assert = require("node:assert/strict");
const { execFileSync } = require("node:child_process");
const fs = require("node:fs");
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

async function checkSnippets(extension, folder, sdk, suffix) {
    const contribution = extension.packageJSON.contributes.snippets.find(item => item.language === "blit");
    assert.ok(contribution, "Blit snippet contribution");
    const definitions = JSON.parse(fs.readFileSync(path.join(extension.extensionPath, contribution.path), "utf8"));
    const nameFor = new Map(Object.entries(definitions).map(([name, item]) => [item.prefix, name]));
    const common = "value := 5\ncollection := [1, 2]\ndictionary := { item := 8 }\ncondition := false\n";
    const player = "Player := dict { health := 100 }\n";
    const entries = {
        for: "for value in collection then",
        forrev: "for value in reverse collection then",
        fordict: "for key, value in dictionary then",
        fordictrev: "for key, value in reverse dictionary then",
        forrange: "for i in 0..10 then",
        forcond: "for condition then",
        array: "items := []",
        arrayval: "items := [value]",
        arraytype: "items : array[number] = []",
        arraytypeval: "items : array[number] = [value]",
        dict: "items := {}",
        dictval: "items := { key := value }",
        dicttype: "items : dict[string, number] = {}",
        dicttypeval: "items : dict[string, number] = { key := value }",
        dictdef: "Player := dict {",
        fn: "fn name()",
        fnexport: "export fn name()",
        fnmethod: "(self : Player) fn update()",
        fnmethodexport: "export (self : Player) fn update()",
        if: "if condition then",
        ifelse: "if condition then",
        switch: "switch value",
        try: "try",
        defer: "defer function()",
        enum: "VALUE := enum {",
        region: 'region "Name" then',
        print: "print(value)",
        enter: "fn enter()",
        exit: "fn exit()",
        update: "fn update(delta : number)",
        draw: "fn draw()",
    };
    assert.deepEqual([...nameFor.keys()].sort(), Object.keys(entries).sort());
    const fixture = vscode.Uri.joinPath(folder.uri, "snippets.bl");
    fs.writeFileSync(fixture.fsPath, "");
    const document = await vscode.workspace.openTextDocument(fixture);
    const editor = await vscode.window.showTextDocument(document);
    editor.options = { insertSpaces: true, tabSize: 4 };
    for (const [prefix, expected] of Object.entries(entries)) {
        const setup = prefix === "fnmethod" ? player :
            prefix === "fnmethodexport" ? "export " + player :
            prefix === "defer" ? "fn function()\nend\n" : common;
        await editor.edit(edit => edit.replace(new vscode.Range(0, 0, document.lineCount, 0), setup));
        const start = document.lineCount - 1;
        editor.selection = new vscode.Selection(start, 0, start, 0);
        await vscode.commands.executeCommand("editor.action.insertSnippet", { langId: "blit", name: nameFor.get(prefix) });
        assert.equal(document.lineAt(start).text, expected, prefix);
        if (prefix === "enum") {
            assert.equal(document.lineAt(start + 1).text, "    CONDITION");
            assert.equal(document.lineAt(start + 2).text, "}");
        } else if (prefix === "dictdef") {
            assert.equal(document.lineAt(start + 1).text, "    health := 100");
            assert.equal(document.lineAt(start + 2).text, "}");
        }
        const body = definitions[nameFor.get(prefix)].body;
        const template = Array.isArray(body) ? body.join("\n") : body;
        const fields = new Set([...template.matchAll(/\$(?:\{)?([1-9]\d*)/g)].map(match => match[1]));
        if (prefix === "fordictrev") {
            assert.equal(document.getText(editor.selection), "key");
            await vscode.commands.executeCommand("jumpToNextSnippetPlaceholder");
            assert.equal(document.getText(editor.selection), "value");
            await vscode.commands.executeCommand("jumpToPrevSnippetPlaceholder");
            assert.equal(document.getText(editor.selection), "key");
        }
        for (const field of fields) await vscode.commands.executeCommand("jumpToNextSnippetPlaceholder");
        assert.equal(editor.selection.active.line, start + template.slice(0, template.indexOf("$0")).split("\n").length - 1,
                     prefix);
        if (typeof body === "string") {
            assert.equal(editor.selection.active.character, expected.length, prefix);
        }
        assert.ok(await document.save(), prefix);
        const compiler = path.join(sdk, `blit${suffix}`);
        const formatter = path.join(sdk, `blitfmt${suffix}`);
        execFileSync(compiler, ["--check", fixture.fsPath]);
        const formatted = execFileSync(formatter, [fixture.fsPath]);
        assert.deepEqual(execFileSync(formatter, ["-"], { input: formatted }), formatted, prefix);
    }
    const nested = "fn test()\n    if true then\n        print(1)\n    end\nend\n";
    const enclosed = 'fn test()\n    region "Name" then\n        if true then\n            print(1)\n        end\n    endregion\nend\n';
    for (const [line, character] of [[3, 7], [4, 0]]) {
        await editor.edit(edit => edit.replace(new vscode.Range(0, 0, document.lineCount, 0), nested));
        editor.selection = new vscode.Selection(1, 0, line, character);
        await vscode.commands.executeCommand("editor.action.insertSnippet", { langId: "blit", name: nameFor.get("region") });
        assert.equal(document.getText(), enclosed);
    }
    assert.ok(await document.save());
    execFileSync(path.join(sdk, `blit${suffix}`), ["--check", fixture.fsPath]);
    if (process.env.BLIT_EDITOR_UPGRADE_FIXTURES === "1") {
        for (const [name, expected] of [["Personal Blit check", 'print("personal")'],
                                        ["Project Blit check", 'print("project")']]) {
            await editor.edit(edit => edit.delete(new vscode.Range(0, 0, document.lineCount, 0)));
            await vscode.commands.executeCommand("editor.action.insertSnippet", { langId: "blit", name });
            assert.equal(document.getText(), expected, name);
        }
        assert.ok(await document.save());
    }
    console.log("Blit editor snippets verified with the installed compiler and formatter");
}

async function checkLanguageTools(folder, configuration) {
    const fixture = vscode.Uri.joinPath(folder.uri, "tooling.bl");
    const source = [
        'region "Gameplay" then',
        'fn award(points : int, bonus : int = 2) -> int',
        'return points + bonus',
        'end',
        'endregion',
        'fn test()',
        '    score := award(4, bonus = 3)',
        '    callback := award',
        '    draw.text("Start", vec2.ZERO)',
        'end',
        '',
    ].join("\n");
    fs.writeFileSync(fixture.fsPath, source);
    const document = await vscode.workspace.openTextDocument(fixture);
    const editor = await vscode.window.showTextDocument(document);
    async function awardCompletion() {
        const response = await vscode.commands.executeCommand(
            "vscode.executeCompletionItemProvider", document.uri, new vscode.Position(7, 18));
        return response?.items.find(item => (item.label.label ?? item.label) === "award");
    }
    const bare = await until(awardCompletion, "a plain function completion");
    assert.equal(bare.insertText, "award");
    try {
        await configuration.update("completion.functionArguments", true, vscode.ConfigurationTarget.Global);
        const templated = await until(async () => {
            const item = await awardCompletion();
            return item?.insertText instanceof vscode.SnippetString && item;
        }, "a function call snippet");
        assert.equal(templated.insertText.value, "award(${1:points})$0");
        assert.ok(await editor.insertSnippet(templated.insertText, templated.range.replacing ?? templated.range));
        assert.equal(document.lineAt(7).text, "    callback := award(points)");
        assert.equal(document.getText(editor.selection), "points");
        await vscode.commands.executeCommand("jumpToNextSnippetPlaceholder");
        assert.equal(editor.selection.active.character, document.lineAt(7).text.length);
        await vscode.commands.executeCommand("undo");
        assert.equal(document.getText(), source);
    } finally {
        await configuration.update("completion.functionArguments", false, vscode.ConfigurationTarget.Global);
    }
    const hint = await vscode.commands.executeCommand(
        "vscode.executeSignatureHelpProvider", document.uri, new vscode.Position(6, 28));
    assert.equal(hint.activeParameter, 1);
    assert.match(hint.signatures[0].label, /bonus : int = 2/);
    const namedItems = await vscode.commands.executeCommand(
        "vscode.executeCompletionItemProvider", document.uri, new vscode.Position(6, 25));
    const named = namedItems.items.find(item => (item.label.label ?? item.label) === "bonus =");
    assert.equal(named?.insertText, "bonus", "completion must preserve the existing argument value and equals sign");
    const missing = await until(() => vscode.languages.getDiagnostics(document.uri)
        .find(diagnostic => diagnostic.range.start.line === 8), "missing import diagnostic");
    const actions = await vscode.commands.executeCommand(
        "vscode.executeCodeActionProvider", document.uri, missing.range, vscode.CodeActionKind.QuickFix.value);
    const action = actions.find(action => action.title === "Import draw");
    assert.ok(action?.edit, actions);
    assert.ok(await vscode.workspace.applyEdit(action.edit));
    assert.match(document.getText(), /^import draw\n/);
    await until(() => !vscode.languages.getDiagnostics(document.uri).length, "diagnostics after applying Quick Fix");
    const format = await vscode.commands.executeCommand(
        "vscode.executeFormatDocumentProvider", document.uri, { insertSpaces: true, tabSize: 4 });
    assert.ok(format.length);
    assert.ok(await editor.edit(edit => {
        for (const change of format) edit.replace(change.range, change.newText);
    }));
    assert.match(document.getText(), /region "Gameplay" then\n    fn award[^\n]*\n        return points \+ bonus\n/);

    // Ctrl+. can request an empty range away from the parser diagnostic.
    const formatted = document.getText();
    const end = document.positionAt(formatted.length);
    for (const token of ["image", "animation.", "math.floor()"]) {
        const name = token.split(".")[0];
        const body = `fn location(pos : vec2) -> vec2\n    ${token}\nend\n`;
        assert.ok(await editor.edit(edit => edit.insert(end, body)));
        const cursor = document.positionAt(formatted.length + body.indexOf(token) + token.length);
        const fix = await until(async () => {
            const items = await vscode.commands.executeCommand("vscode.executeCodeActionProvider",
                document.uri, new vscode.Range(cursor, cursor), vscode.CodeActionKind.QuickFix.value);
            return items.find(item => item.title === "Import " + name);
        }, "Quick Fix for " + token);
        assert.ok(await vscode.workspace.applyEdit(fix.edit));
        const imports = ["draw", name].sort().map(module => `import ${module}\n`).join("");
        assert.equal(document.getText(), formatted.replace(/^import draw\n/, imports) + body);
        const all = new vscode.Range(new vscode.Position(0, 0), document.positionAt(document.getText().length));
        assert.ok(await editor.edit(edit => edit.replace(all, formatted)));
    }
}

async function checkModuleRegions(folder) {
    const fixture = vscode.Uri.joinPath(folder.uri, "window_settings.bl");
    const expected = fs.readFileSync(fixture.fsPath, "utf8").replaceAll("\r\n", "\n");
    const unindented = expected.split("\n").map(line => line.trimStart()).join("\n");
    const declaration = "export const viewport_w := 320\n";
    const duplicated = unindented.replace(declaration, declaration.repeat(2));
    fs.writeFileSync(fixture.fsPath, duplicated);
    const document = await vscode.workspace.openTextDocument(fixture);
    const editor = await vscode.window.showTextDocument(document);
    const fullRange = new vscode.Range(new vscode.Position(0, 0), document.positionAt(duplicated.length));
    const duplicate = await until(() => vscode.languages.getDiagnostics(document.uri)
        .find(item => item.code === "BL2002"), "the duplicate viewport constant diagnostic");
    assert.match(duplicate.message, /duplicate declaration of 'viewport_w'/);
    assert.ok(await editor.edit(edit => edit.replace(fullRange, unindented)));
    await until(() => !vscode.languages.getDiagnostics(document.uri).length, "valid module region diagnostics");
    const changes = await vscode.commands.executeCommand(
        "vscode.executeFormatDocumentProvider", document.uri, { insertSpaces: true, tabSize: 4 });
    assert.ok(changes.length);
    assert.ok(await editor.edit(edit => {
        for (const change of changes) edit.replace(change.range, change.newText);
    }));
    assert.equal(document.getText(), expected);
    assert.ok(await document.save());

    const lines = expected.split("\n");
    const inner = lines.findIndex(line => line.trimStart() === 'region "Viewport" then');
    const outer = lines.indexOf('region "Window Settings" then');
    for (const line of [inner, outer]) {
        const closer = lines.indexOf(line === inner ? "    endregion" : "endregion", line + 1);
        await until(async () => {
            await vscode.commands.executeCommand("editor.unfoldAll");
            editor.selection = new vscode.Selection(line, 0, line, 0);
            await vscode.commands.executeCommand("editor.fold", { selectionLines: [line] });
            await vscode.commands.executeCommand("cursorDown");
            return editor.selection.active.line === closer + 1;
        }, `module region folding at line ${line + 1}`);
    }
    assert.deepEqual(vscode.languages.getDiagnostics(document.uri), []);
    console.log("Blit module region diagnostics, formatting and folding verified");
}

async function checkFolding(folder) {
    const fixture = vscode.Uri.joinPath(folder.uri, "folding.bl");
    fs.writeFileSync(fixture.fsPath, [
        'region "Outer" then',
        'region "Inner" then',
        'print(1)',
        'endregion',
        'endregion',
        'Player := dict {',
        '    health := 100',
        '}',
        'fn game()',
        '    for i in 0..10 then',
        '        if true then',
        '            switch i',
        '                case 0 then',
        '                    print(',
        '            end',
        '        end',
        '    end',
        'end',
        '',
    ].join("\n"));
    const document = await vscode.workspace.openTextDocument(fixture);
    const editor = await vscode.window.showTextDocument(document);
    for (const line of [1, 0, 5, 8, 9, 10, 11]) {
        await until(async () => {
            await vscode.commands.executeCommand("editor.unfoldAll");
            editor.selection = new vscode.Selection(line, 0, line, 0);
            await vscode.commands.executeCommand("editor.fold", { selectionLines: [line] });
            await vscode.commands.executeCommand("cursorDown");
            return editor.selection.active.line > line + 1;
        }, `folding at line ${line + 1}`);
    }
    console.log("Blit region and block folding verified on incomplete source");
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
    const extension = vscode.extensions.getExtension("Shmellyorc.blit");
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
    await checkSnippets(extension, folder, sdk, suffix);
    await checkLanguageTools(folder, configuration);
    await checkModuleRegions(folder);
    await checkFolding(folder);
    await vscode.window.showTextDocument(document);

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
