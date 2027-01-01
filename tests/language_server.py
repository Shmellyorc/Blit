import json
from pathlib import Path
import subprocess
import sys
import tempfile

from framed_process import FramedProcess


BINARY = Path(sys.argv[1]).resolve()
BLIT = Path(sys.argv[2]).resolve()
ENUM_TYPE_METHODS = {"names", "values", "contains"}


class Client(FramedProcess):
    def __init__(self):
        super().__init__(BINARY, "--stdio")
        self.next_id = 0
        self.sources = {}

    def send(self, method, params=None, request_id=None):
        if method == "textDocument/didOpen":
            doc = params["textDocument"]
            self.sources[doc["uri"]] = doc["text"]
        elif method == "textDocument/didChange":
            self.sources[params["textDocument"]["uri"]] = params["contentChanges"][-1]["text"]
        elif method == "textDocument/didClose":
            self.sources.pop(params["textDocument"]["uri"], None)
        message = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            message["params"] = params
        if request_id is not None:
            message["id"] = request_id
        self.raw(json.dumps(message, ensure_ascii=False).encode("utf-8"))

    def query(self, method, params=None, error=None):
        self.next_id += 1
        request_id = f"request-{self.next_id}" if self.next_id % 2 else self.next_id
        self.send(method, params, request_id)
        response = self.receive(lambda event: event.get("id") == request_id)
        if error is not None:
            assert response["error"]["code"] == error, response
            return response["error"]
        assert "result" in response, response
        if method == "textDocument/completion" and response["result"]:
            source = self.sources[params["textDocument"]["uri"]]
            check_ranges(source, params["position"], response["result"])
        return response["result"]

    def diagnostics(self, uri, version=None):
        return self.receive(lambda event: event.get("method") == "textDocument/publishDiagnostics"
                            and event["params"]["uri"] == uri
                            and event["params"].get("version") == version)["params"]["diagnostics"]


def position(source, line, substring, after=False):
    text = source.splitlines()[line]
    start = text.index(substring) + (len(substring) if after else 0)
    return {"line": line, "character": len(text[:start].encode("utf-16-le")) // 2}


def check_ranges(source, cursor, items):
    # Every candidate must replace a single line around the request, even when
    # the caller only checks the label of one suggestion.
    line = source.split("\n")[cursor["line"]].rstrip("\r").encode("utf-16-le")
    for item in items:
        edit = item["textEdit"]
        start, end = (edit["range"][key] for key in ("start", "end"))
        assert start["line"] == end["line"] == cursor["line"], (cursor, item)
        left, right = start["character"], end["character"]
        assert 0 <= left <= cursor["character"] <= right <= len(line) // 2, (line, cursor, item)
        # Decode each side separately to catch edits that split a surrogate pair.
        line[:2 * left].decode("utf-16-le")
        line[2 * right:].decode("utf-16-le")


def check_edit(source, item, before, after, insertion):
    edit = item["textEdit"]
    raw = source.encode("utf-16-le")

    def index(point):
        lines = source.split("\n")
        line = point["line"]
        col = point["character"] * 2
        assert 0 <= line < len(lines) and 0 <= col <= len(lines[line].encode("utf-16-le")), point
        return sum(len(part.encode("utf-16-le")) + 2 for part in lines[:line]) + col

    start, end = (index(edit["range"][key]) for key in ("start", "end"))
    assert raw[:start].decode("utf-16-le") == before and raw[end:].decode("utf-16-le") == after, (source, item)
    applied = raw[:start] + edit["newText"].encode("utf-16-le") + raw[end:]
    assert applied.decode("utf-16-le") == before + insertion + after, (source, item)


def document(uri):
    return {"uri": uri}


def choose(uri, source, line, word, after=False):
    return {"textDocument": document(uri), "position": position(source, line, word, after)}


with tempfile.TemporaryDirectory(prefix="blit imports ") as temporary, Client() as client:
    root = Path(temporary).resolve()
    entry = root / "main.bl"
    lib = root / "entities"
    lib.mkdir()
    pipe = lib / "pipe.bl"
    pipe.write_text('import math\n    import "./gone.bl" as lost\nimport absent\n', encoding="utf-8")
    source = ('\n' * 8 + 'import "entities/pipee.bl"\n  import "entites/pipe.bl" as second\n'
              'import "entities/pipe.bl" as valid\nimport "/missing.bl" as root_file\n')
    entry.write_text(source, encoding="utf-8")
    client.query("initialize", {"rootUri": root.as_uri(), "capabilities": {}})
    client.send("initialized")
    client.send("textDocument/didOpen", {"textDocument": dict(document(entry.as_uri()), version=1, text=source)})
    direct = client.diagnostics(entry.as_uri(), 1)
    nested = client.diagnostics(pipe.as_uri())
    assert len(direct) == 3 and len(nested) == 2, (direct, nested)
    result = subprocess.run([BLIT, "--check", "--diagnostics=json", entry], capture_output=True,
                            encoding="utf-8", timeout=8)
    assert result.returncode == 1 and not result.stdout, result
    events = [json.loads(line) for line in result.stderr.splitlines()]
    expected = [(entry, 9, 1, "entities/pipee.bl", "file not found"),
                (entry, 10, 3, "entites/pipe.bl", "directory not found in relative path"),
                (pipe, 2, 5, "./gone.bl", "file not found"),
                (pipe, 3, 1, "absent", "module not found"),
                (entry, 12, 1, "/missing.bl", "file not found")]
    assert len(events) == len(expected), events
    for event, (file, line, column, name, reason) in zip(events, expected):
        location = event["location"]
        assert Path(location["file"]) == file and event["code"] == "BL3001", event
        assert (location["start"]["line"], location["start"]["column"]) == (line, column)
        assert f"cannot resolve import '{name}': {reason}" in event["message"], event
        issues = nested if file == pipe else direct
        issue = issues.pop(0)
        assert issue["severity"] == 1 and issue["code"] == "BL3001"
        assert issue["message"].splitlines()[0] == event["message"]
        assert issue["range"]["start"] == {"line": line - 1, "character": column - 1}
        assert issue["range"]["end"] == {"line": line - 1, "character": len(file.read_text().splitlines()[line - 1])}
    log = client.receive(lambda e: e.get("method") == "window/logMessage" and "pipe.bl:2:5:" in e["params"]["message"])
    assert "cannot resolve import './gone.bl'" in log["params"]["message"]
    # Dropping the dependency clears its unopened file. Restore a valid aliased import and check completion.
    client.send("textDocument/didChange", {"textDocument": dict(document(entry.as_uri()), version=2),
                                           "contentChanges": [{"text": "import math\n"}]})
    assert client.diagnostics(entry.as_uri(), 2) == []
    assert client.diagnostics(pipe.as_uri()) == []
    pipe.write_text("export const amount := 42\n", encoding="utf-8")
    fixed = 'import "entities/pipe.bl" as api\nprint(api.amount)\n'
    entry.write_text(fixed, encoding="utf-8")
    valid = subprocess.run([BLIT, "--check", entry], capture_output=True, timeout=8)
    assert valid.returncode == 0 and not valid.stderr, valid
    client.send("textDocument/didChange", {"textDocument": dict(document(entry.as_uri()), version=3),
                                           "contentChanges": [{"text": fixed}]})
    assert client.diagnostics(entry.as_uri(), 3) == []
    choices = client.query("textDocument/completion", choose(entry.as_uri(), fixed, 1, "api.", True))
    assert any(item["label"] == "amount" for item in choices), choices
    client.query("shutdown")
    client.send("exit")
    assert client.proc.wait(timeout=8) == 0


with tempfile.TemporaryDirectory(prefix="blit language server ζ ") as temporary, Client() as client:
    root = Path(temporary).resolve()
    library = root / "lib"
    library.mkdir()
    rules = library / "Rules.bl"
    rules.write_text("fn this_file_must_be_overlaid(\n", encoding="utf-8")
    other = root / "unopened.bl"
    other.write_text('import "/lib/Rules.bl" as api\nprint(api.score(5, 1))\n', encoding="utf-8")
    source_file = root / "Playing 🕹.bl"
    source_uri = source_file.as_uri()
    rules_uri = rules.as_uri()
    rule_text = """export state := enum { READY, DONE }
export totals := dict { amount : number = 0 }
export fn score(points : number, bonus : number) -> number
    return points + bonus
end
export fn update(points : number, bonus : number) -> number
    return points + bonus
end
export fn draw(points : number) -> number
    return points
end
"""
    source = """import "/lib/Rules.bl" as api
import fs
fn player() -> number
    points := 10
    print("😀") result := api.score(points, bonus = 2)
    token := api.state.READY
    total := api.totals { amount = 3 }
    total.amount += 1
    free(total)
    return result
end
print(player())
assert(api.update(1, 2) == 3)
"""
    client.query("textDocument/hover", {}, error=-32002)
    init = client.query("initialize", {"rootUri": root.as_uri(), "capabilities": {}})
    assert init["capabilities"]["positionEncoding"] == "utf-16", init
    assert "quickfix" in init["capabilities"]["codeActionProvider"]["codeActionKinds"]
    client.send("initialized")
    # Stored value methods keep their public signature and their own definition.
    callbacks_uri = (root / "callbacks.bl").as_uri()
    callbacks = """import window
route := enum { East West }
verify := "ticket".equals
alias := verify
print(alias("TICKET", ignore_case = true))
fn inspect()
    project := vec2(1, 2).dot
    print(project(vec2.ONE))
    rounded := vec2(1, 2).round
    print(rounded(2))
    hit := rect.EMPTY.contains
    print(hit(vec2.ONE))
    paint := #112233.with_alpha
    print(paint(11))
    title := route.East.name
    print(title())
    filter_name := window.filter.NEAREST.name
    print(filter_name())
    saved := paint
    saved = title
    print(saved())
end
"""
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": callbacks_uri, "languageId": "blit", "version": 1, "text": callbacks}})
    assert client.diagnostics(callbacks_uri, 1) == []
    for line, method, variable, signature in [
        (2, "equals", "verify", "(other : string, ignore_case : bool = optional) -> bool"),
        (6, "dot", "project", "(other : vec2) -> number"),
        (8, "round", "rounded", "(digits : number = optional) -> vec2"),
        (10, "contains", "hit", "(point : vec2) -> bool"),
        (12, "with_alpha", "paint", "(alpha : byte) -> color"),
        (14, "name", "title", "() -> string"),
        (16, "name", "filter_name", "() -> string"),
    ]:
        for token, word in [("." + method[0], method), (variable, variable)]:
            tip = client.query("textDocument/hover", choose(callbacks_uri, callbacks, line, token, True))
            assert tip["contents"]["value"] == f"fn {word}{signature}", tip
        call = "alias" if line == 2 else variable
        use = 4 if line == 2 else line + 1
        hint = client.query("textDocument/signatureHelp", choose(callbacks_uri, callbacks, use, call + "(", True))
        assert hint["signatures"][0]["label"] == f"fn {call}{signature}", hint
        items = client.query("textDocument/completion", choose(callbacks_uri, callbacks, use, "print(" + call[:2], True))
        item = next(i for i in items if i["label"] == call)
        assert item["detail"] == f"fn {call}{signature}", item
        start = callbacks.index("print(" + call + "(") + len("print(")
        check_edit(callbacks, item, callbacks[:start], callbacks[start + len(call):], call)
    hint = client.query("textDocument/signatureHelp", choose(callbacks_uri, callbacks, 4, "ignore_case = ", True))
    assert hint["activeParameter"] == 1, hint
    assert not client.query("textDocument/signatureHelp", choose(callbacks_uri, callbacks, 20, "saved(", True))
    definition = client.query("textDocument/definition", choose(callbacks_uri, callbacks, 4, "alias"))
    assert definition["range"]["start"] == position(callbacks, 3, "alias"), definition
    for version, (partial, parameter) in enumerate([
        ("matches(", 0), ('matches("gate", ', 1), ('matches(other = "gate", ', 1),
        ('matches("gate", )', 1), ('matches(ignore_case = true, ', 0),
    ], 2):
        unfinished = f'fn enter_gate()\n    matches := "Gate".equals\n    {partial}\nend\n'
        client.send("textDocument/didChange", {"textDocument": {"uri": callbacks_uri, "version": version},
                                               "contentChanges": [{"text": unfinished}]})
        assert client.diagnostics(callbacks_uri, version)
        at = choose(callbacks_uri, unfinished, 2, partial.rstrip(")"), True)
        hint = client.query("textDocument/signatureHelp", at)
        assert hint and hint["activeParameter"] == parameter, (partial, hint)
        assert hint["signatures"][0]["label"].startswith("fn matches(other : string"), hint
    client.send("textDocument/didClose", {"textDocument": document(callbacks_uri)})
    lists_uri = (root / "lists.bl").as_uri()
    lists = """state := enum { START STOP }
members := state.values()
labels := state.names()
item := members[0]
read := item.name
for label in labels then
    same := label.equals
end
free(members)
free(labels)
"""
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": lists_uri, "languageId": "blit", "version": 1, "text": lists}})
    assert client.diagnostics(lists_uri, 1) == []
    for line, method, element in [(1, "values", "state"), (2, "names", "string")]:
        signature = f"fn {method}() -> array[{element}]"
        hover = client.query("textDocument/hover", choose(lists_uri, lists, line, method))
        assert hover["contents"]["value"] == signature, hover
        hints = client.query("textDocument/signatureHelp", choose(lists_uri, lists, line, method + "(", True))
        assert hints["signatures"][0]["label"] == signature, hints
        choices = client.query("textDocument/completion", choose(lists_uri, lists, line, "state.", True))
        assert next(item["detail"] for item in choices if item["label"] == method) == signature, choices
    for line, word, expected in [(3, "item", "item : state"), (4, "read", "fn read() -> string"),
                                 (5, "label", "label : string")]:
        hover = client.query("textDocument/hover", choose(lists_uri, lists, line, word))
        assert hover["contents"]["value"] == expected, hover
    for side in ("east", "west"):
        (root / f"{side}.bl").write_text("export Mode := enum { START = 7 }\n", encoding="utf-8")
    for version, (target, value, actual) in enumerate([
        ("second.Mode", "members[0]", "first.Mode"),
        ("array[second.Mode]", "members", "array[first.Mode]"),
    ], 2):
        enum_source = ('import "east.bl" as first\nimport "west.bl" as second\n'
                       f'members := first.Mode.values()\nchoice : {target} = {value}\n')
        client.send("textDocument/didChange", {"textDocument": {"uri": lists_uri, "version": version},
                                               "contentChanges": [{"text": enum_source}]})
        [diagnostic] = client.diagnostics(lists_uri, version)
        assert diagnostic["code"] == "BL2001", diagnostic
        assert diagnostic["message"] == f"expected {target}, got {actual}", diagnostic
        assert diagnostic["range"]["start"] == position(enum_source, 3, value), diagnostic
    client.send("textDocument/didClose", {"textDocument": document(lists_uri)})

    reverse_uri = (root / "reverse.bl").as_uri()
    reverse_loops = """scenes : dict[string, int] = { first := 1, last := 2 }
for key, value in reverse scenes then
    key_copy : string = key
    value_copy : number = value
end
for value in reverse scenes then print(value) end
for key in reverse scenes.keys() then print(key) end
for value in reverse scenes.values() then print(value) end
for index, value in reverse [true, false] then print(index, value) end
for value in reverse -2..4 step 2 then print(value) end
free(scenes)
"""
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": reverse_uri, "languageId": "blit", "version": 1, "text": reverse_loops}})
    assert client.diagnostics(reverse_uri, 1) == []
    client.send("textDocument/didChange", {"textDocument": {"uri": reverse_uri, "version": 2},
                                          "contentChanges": [{"text": 'for i in reverse "text" then end\n'}]})
    [invalid_reverse] = client.diagnostics(reverse_uri, 2)
    assert invalid_reverse["code"] == "BL2001", invalid_reverse
    assert invalid_reverse["message"] == "iteration requires a collection or number", invalid_reverse
    client.send("textDocument/didClose", {"textDocument": document(reverse_uri)})
    client.raw(b"{broken json")
    assert client.receive(lambda event: event.get("error", {}).get("code") == -32700)["id"] is None
    client.query("unimplemented", {}, error=-32601)
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": rules_uri, "languageId": "blit", "version": 1, "text": rule_text}})
    assert client.diagnostics(rules_uri, 1) == []
    assert not source_file.exists()
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": source_uri, "languageId": "blit", "version": 1, "text": source}})
    assert client.diagnostics(source_uri, 1) == []

    nested = (Path(__file__).parent / "scripts/nested_control_flow.bl").read_text(encoding="utf-8")
    nested_uri = (root / "nested.bl").as_uri()
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": nested_uri, "languageId": "blit", "version": 1,
        "text": "\n".join(line.lstrip() for line in nested.split("\n"))}})
    assert client.diagnostics(nested_uri, 1) == []
    formatted = client.query("textDocument/formatting", {
        "textDocument": document(nested_uri), "options": {"tabSize": 4, "insertSpaces": True}})
    assert formatted[0]["newText"] == nested, formatted
    client.send("textDocument/didChange", {"textDocument": {"uri": nested_uri, "version": 2},
                                         "contentChanges": [{"text": nested + "end\n"}]})
    [extra_end] = client.diagnostics(nested_uri, 2)
    assert extra_end["code"] == "BL1003", extra_end
    assert extra_end["message"] == "expected 'end of file', found 'end'", extra_end
    assert extra_end["range"]["start"] == {"line": nested.count("\n"), "character": 0}, extra_end
    client.send("textDocument/didClose", {"textDocument": document(nested_uri)})

    api_defaults = """export actor := dict { health : int }
export (self : actor) fn heal(amount : int = 10)
    self.health += amount
end
export fn pick(base : int, amount : int = base + 2) -> int
    return amount
end
"""
    defaults_api_uri = (root / "defaults_api.bl").as_uri()
    defaults_uri = (root / "defaults.bl").as_uri()
    calls = """import "./defaults_api" as api
player := api.actor(health = 10)
player.heal()
print(api.pick(base = 4))
print(api.pick(4, amount = 8))
free(player)
"""
    for uri, code in ((defaults_api_uri, api_defaults), (defaults_uri, calls)):
        client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "blit", "version": 1, "text": code}})
        assert client.diagnostics(uri, 1) == []
    startup_uri = (root / "scene_data.bl").as_uri()
    startup = """import scene
import xpack
fn load(previous : scene_instance, mount : int, path : string)
    scene.replace(previous, path, data = [2])
    xpack.add_scene(mount, path, data = [3])
end
"""
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": startup_uri, "languageId": "blit", "version": 1, "text": startup}})
    assert client.diagnostics(startup_uri, 1) == []
    for line, name in ((3, "replace"), (4, "add_scene")):
        point = choose(startup_uri, startup, line, "data =", True)
        hint = client.query("textDocument/signatureHelp", point)
        assert hint["activeParameter"] == 6 and hint["signatures"][0]["parameters"][-1]["label"] == "data", hint
        assert "data : any" in client.query("textDocument/hover", choose(startup_uri, startup, line, name))["contents"]["value"]
        choices = client.query("textDocument/completion", choose(startup_uri, startup, line, ".", True))
        detail = next(i["detail"] for i in choices if i["label"] == name)
        assert "data : any" in detail, detail

    receiver = choose(defaults_uri, calls, 2, "heal(", True)
    hint = client.query("textDocument/signatureHelp", receiver)
    assert hint["signatures"][0]["label"] == "fn heal(amount : int = 10) -> any", hint
    assert hint["signatures"][0]["parameters"] == [{"label": "amount"}], hint
    hover = client.query("textDocument/hover", choose(defaults_uri, calls, 4, "pick"))
    assert hover["contents"]["value"] == "fn pick(base : int, amount : int = base + 2) -> int", hover
    hint = client.query("textDocument/signatureHelp", choose(defaults_uri, calls, 4, "amount =", True))
    assert hint["activeParameter"] == 1 and hint["signatures"][0]["label"] == hover["contents"]["value"], hint
    supplied = choose(defaults_uri, calls, 3, "base")
    parameter = choose(defaults_api_uri, api_defaults, 4, "base")
    definition = client.query("textDocument/definition", supplied)
    assert definition["uri"] == defaults_api_uri and definition["range"]["start"] == parameter["position"], definition
    used_in_default = choose(defaults_api_uri, api_defaults, 4, "base +")
    assert client.query("textDocument/definition", used_in_default) == definition
    renamed = client.query("textDocument/rename", dict(used_in_default, newName="starting"))["changes"]
    assert set(renamed) == {defaults_api_uri, defaults_uri}, renamed
    assert {edit["range"]["start"]["character"] for edit in renamed[defaults_api_uri]} == {
        parameter["position"]["character"], used_in_default["position"]["character"],
    }, renamed
    [named_edit] = renamed[defaults_uri]
    assert named_edit["range"]["start"] == supplied["position"], renamed
    incomplete = calls + "print(api.pi)\n"
    client.send("textDocument/didChange", {"textDocument": {"uri": defaults_uri, "version": 2},
                                         "contentChanges": [{"text": incomplete}]})
    assert client.diagnostics(defaults_uri, 2)
    candidates = client.query("textDocument/completion", choose(defaults_uri, incomplete, 6, "api.pi", True))
    [completed] = [item for item in candidates if item["label"] == "pick"]
    assert completed["detail"] == hover["contents"]["value"], candidates
    invalid = calls + "print(api.pick(amount = 8))\n"
    client.send("textDocument/didChange", {"textDocument": {"uri": defaults_uri, "version": 3},
                                         "contentChanges": [{"text": invalid}]})
    [missing] = client.diagnostics(defaults_uri, 3)
    assert missing["message"] == "missing argument 'base'" and missing["range"]["start"]["line"] == 6, missing
    for uri in (defaults_uri, defaults_api_uri):
        client.send("textDocument/didClose", {"textDocument": document(uri)})

    score = choose(source_uri, source, 4, "score")
    hello = client.query("textDocument/hover", score)
    assert hello["contents"]["value"] == "fn score(points : number, bonus : number) -> number", hello
    assert hello["range"]["start"] == score["position"], hello
    definition = client.query("textDocument/definition", score)
    assert definition["uri"] == rules_uri and definition["range"]["start"]["line"] == 2, definition
    update = choose(source_uri, source, len(source.splitlines()) - 1, "update")
    definition = client.query("textDocument/definition", update)
    assert definition["uri"] == rules_uri and definition["range"]["start"]["line"] == 5, definition
    import_start = choose(source_uri, source, 0, "Rules.bl")
    assert client.query("textDocument/definition", import_start)["uri"] == rules_uri
    enum = choose(source_uri, source, 5, "READY")
    assert client.query("textDocument/definition", enum)["range"]["start"]["line"] == 0
    record = choose(source_uri, source, 7, "amount")
    assert client.query("textDocument/definition", record)["range"]["start"]["line"] == 1

    signature = client.query("textDocument/signatureHelp", choose(source_uri, source, 4, "bonus"))
    assert signature["activeParameter"] == 1 and signature["signatures"][0]["parameters"] == [
        {"label": "points"}, {"label": "bonus"}], signature
    alias = choose(source_uri, source, 0, "api")
    changes = client.query("textDocument/rename", dict(alias, newName="rules"))["changes"]
    assert len(changes[source_uri]) == 5, changes
    assert client.query("textDocument/prepareRename", score)["start"] == score["position"]
    found = client.query("textDocument/references", dict(score, context={"includeDeclaration": True}))
    assert {entry["uri"] for entry in found} == {rules_uri, source_uri, other.as_uri()}, found
    changes = client.query("textDocument/rename", dict(score, newName="total_score"))["changes"]
    assert set(changes) == {rules_uri, source_uri, other.as_uri()}, changes
    assert all(len(edits) == 1 and edits[0]["newText"] == "total_score" for edits in changes.values())
    changes = client.query("textDocument/rename", dict(record, newName="balance"))["changes"]
    assert set(changes) == {rules_uri, source_uri} and len(changes[source_uri]) == 2, changes
    client.query("textDocument/rename", dict(score, newName="state"), error=-32602)
    client.query("textDocument/rename", dict(score, newName="if"), error=-32602)

    stale_type = source.replace("result := api.score(points, bonus = 2)",
                                "result : number = false")
    client.send("textDocument/didChange", {"textDocument": {"uri": source_uri, "version": 2},
                                         "contentChanges": [{"text": stale_type}]})
    [diagnostic] = client.diagnostics(source_uri, 2)
    assert diagnostic["code"] == "BL2001", diagnostic
    assert diagnostic["range"]["start"] == position(stale_type, 4, "false"), diagnostic

    def replace(text, version):
        client.send("textDocument/didChange", {"textDocument": {"uri": source_uri, "version": version},
                                             "contentChanges": [{"text": text}]})
        return client.diagnostics(source_uri, version)

    broken = 'import "/lib/Rules.bl" as api\nimport fs\nprint(api.state.)\n'
    assert replace(broken, 3)
    result = client.query("textDocument/completion", choose(source_uri, broken, 2, "state.", True))
    assert {item["label"] for item in result} == {"READY", "DONE"} | ENUM_TYPE_METHODS, result
    native = 'import fs\nprint(fs.mode.)\n'
    assert replace(native, 4)
    result = client.query("textDocument/completion", choose(source_uri, native, 1, "mode.", True))
    assert {item["label"] for item in result} >= {"READ", "WRITE", "APPEND"}, result
    imports = 'import "/lib/R\n'
    assert replace(imports, 5)
    result = client.query("textDocument/completion", choose(source_uri, imports, 0, "/lib/R", True))
    assert {item["label"] for item in result} == {"Rules.bl"}, result
    unsaved_uri = (library / "Unsaved.bl").as_uri()
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": unsaved_uri, "languageId": "blit", "version": 1, "text": "export data := 1\n"}})
    assert client.diagnostics(unsaved_uri, 1) == []
    unsaved = 'import "/lib/Unsaved.bl" as content\nprint(content.data)\n'
    assert replace(unsaved, 6) == []

    messy = "fn example()\n print( 1 )\nend\nexample()\n"
    assert replace(messy, 7) == []
    formatted = client.query("textDocument/formatting", {
        "textDocument": document(source_uri), "options": {"tabSize": 2, "insertSpaces": True}})
    assert formatted[0]["newText"] == "fn example()\n  print(1)\nend\nexample()\n", formatted
    incomplete_fn = "fn sample()\n    useful := 10\n    print(usef\nend\n"
    assert replace(incomplete_fn, 8)
    result = client.query("textDocument/completion", choose(source_uri, incomplete_fn, 2, "usef", True))
    assert {item["label"] for item in result} == {"useful"}, result
    closure = """fn outer() -> number
    total := 2
    fn nested() -> number
        return total + 1
    end
    return nested()
end
print(outer())
"""
    assert replace(closure, 9) == []
    captured = choose(source_uri, closure, 3, "total")
    definition = client.query("textDocument/definition", captured)
    assert definition["uri"] == source_uri and definition["range"]["start"]["line"] == 1, definition
    changes = client.query("textDocument/rename", dict(captured, newName="balance"))["changes"]
    assert set(changes) == {source_uri} and len(changes[source_uri]) == 2, changes
    [warning] = replace('import binary\nbinary.encode(4)\nbytes := binary.encode(5)\nfree(bytes)\n', 10)
    assert warning["code"] == "BL2004" and warning["severity"] == 2, warning
    assert warning["range"] == {"start": {"line": 1, "character": 0},
                                "end": {"line": 1, "character": 16}}, warning
    hsv = 'paint := #001122\npaint.to_hsv()\nheld := paint.to_hsv()\nfree(held)\n'
    hsv += 'track := enum { A B }\ntrack.values()\n'
    warnings = sorted(replace(hsv, 11), key=lambda w: w["range"]["start"]["line"])
    assert len(warnings) == 2, warnings
    for warning, row, call, kind in zip(warnings, (1, 5), ("paint.to_hsv()", "track.values()"), ("dictionary", "array")):
        assert warning["code"] == "BL2004" and warning["severity"] == 2 and kind in warning["message"], warning
        assert warning["range"] == {"start": position(hsv, row, call),
                                    "end": position(hsv, row, call, True)}, warning
    [warning] = replace('create("array")\n', 12)
    assert warning["code"] == "BL2003" and warning["severity"] == 2, warning

    (library / "Shapes.bl").write_text(
        "export location := vec2(2, 3)\nprivate_location := vec2(1, 2)\n"
        "export fn area() -> rect\n    return rect(1, 2, 3, 4)\nend\n",
        encoding="utf-8")
    vector_fields = {"x", "y", "length", "normalized", "angle", "dot", "rotated", "length_squared",
                     "distance", "distance_squared", "direction_to", "angle_to", "lerp", "move_toward", "cross", "reflect",
                     "abs", "floor", "ceil", "round", "trunc", "perpendicular"}
    cases = [
        ("player := vec2(240, 135)\nplayer.\n", "player.", vector_fields),
        ("player : vec2 = vec2(2, 3)\nprint(player.y)\n", "player.y", {"y"}),
        ("hero := rect(1, 2, 3, 4)\nhero.\n", "hero.",
         {"x", "y", "width", "height", "position", "size", "left", "right", "top", "bottom",
          "center", "contains", "intersects", "intersection", "merge", "grow"}),
        ("hero := rect(1, 2, 3, 4)\nhero.position.\n", "hero.position.", vector_fields),
        ("vec2(3, 4).normalized().\n", "normalized().", vector_fields),
        ("tint : color = #123456\ntint.\n", "tint.", {"r", "g", "b", "a", "lerp", "to_hsv", "lighten", "darken", "invert", "with_alpha"}),
        ("color.\n", "color.", {"from_hsv", "lerp", "to_hsv", "lighten", "darken", "invert", "with_alpha",
                              "WHITE", "BLACK", "TRANSPARENT", "RED", "GREEN", "BLUE", "YELLOW", "CYAN", "MAGENTA", "GRAY"}),
        ("import date\nnow := date.create(2026, 1, 2)\nnow.\n", "now.",
         {"year", "month", "day", "hour", "minute", "second", "offset_seconds", "timestamp"}),
        ("import time\nclock := time.timer(1)\nclock.\n", "clock.",
         {"finished", "running", "duration", "repeat", "unscaled"}),
        ("import time\ntime.timer(1).finished.\n", "time.timer(1).finished.",
         {"connect", "disconnect", "emit"}),
        ("import random\nrandom.create(42).\n", "random.create(42).",
         {"seed", "int", "float", "choose", "shuffle"}),
        ('import image\nimage.create(1, 1).\n', "image.create(1, 1).", set()),
        ('import "/lib/Shapes.bl" as shapes\nprint(shapes.location.)\n', "shapes.location.", vector_fields),
        ('import "/lib/Shapes.bl" as shapes\nshapes.area().size.\n', "shapes.area().size.", vector_fields),
        ("fn draw_player(point : vec2)\n    point.\nend\n", "point.", vector_fields),
        ("fn draw_player()\n    local_point := vec2(1, 2)\n    local_point.\nend\n",
         "local_point.", vector_fields),
        ("fn draw_player()\n    local_point := rect(1, 2, 3, 4)\n    local_point.position.x = 8\n"
         "    local_point.position.\nend\n", "local_point.position.", vector_fields),
    ]
    for version, (text, word, expected) in enumerate(cases, 13):
        replace(text, version)
        line = next(i for i, row in enumerate(text.splitlines()) if word in row)
        items = client.query("textDocument/completion", choose(source_uri, text, line, word, True))
        assert {item["label"] for item in items} == expected, (word, items)

    valid = "hero := rect(1, 2, 3, 4)\nprint(hero.position.x)\n"
    version += 1
    assert replace(valid, version) == []
    for word, expected in (("position", "position : vec2"), ("x", "x : number")):
        hover = client.query("textDocument/hover", choose(source_uri, valid, 1, word))
        assert hover["contents"]["value"] == expected, hover

    invalid = valid.replace("position.x", "position.width")
    [diagnostic] = replace(invalid, version + 1)
    assert diagnostic["code"] == "BL2002" and diagnostic["range"]["start"] == position(invalid, 1, "width"), diagnostic

    selection = """phase := enum { READY, DONE }
state := phase.READY
switch state
    case phase.READY then
        print(state)
end
"""
    assert replace(selection, version + 2) == []
    definition = client.query("textDocument/definition", choose(source_uri, selection, 3, "READY"))
    assert definition["uri"] == source_uri and definition["range"]["start"]["line"] == 0, definition
    incomplete = selection.replace("case phase.READY", "case phase.")
    replace(incomplete, version + 3)
    items = client.query("textDocument/completion", choose(source_uri, incomplete, 3, "phase.", True))
    assert {item["label"] for item in items} == {"READY", "DONE"} | ENUM_TYPE_METHODS, items

    defaults = "model := dict { position : vec2 }\nhero : model\nprint(hero.position.x)\nfree(hero)\n"
    assert replace(defaults, version + 4) == []
    hover = client.query("textDocument/hover", choose(source_uri, defaults, 2, "position"))
    assert hover["contents"]["value"] == "position : vec2", hover
    definition = client.query("textDocument/definition", choose(source_uri, defaults, 2, "position"))
    assert definition["uri"] == source_uri and definition["range"]["start"]["line"] == 0, definition

    factories = library / "Factories.bl"
    factories.write_text("""export model := dict { position : vec2 }
export fn model.create(x : number, y : number) -> model
    return model { position = vec2(x, y) }
end
fn model.hidden() -> model return model() end
spare := dict {}
fn spare.at_position() -> spare return spare() end
""", encoding="utf-8")
    factory_source = 'import "/lib/Factories.bl" as lib\nitem := lib.model.create(1, 2)\nfree(item)\n'
    assert replace(factory_source, version + 5) == []
    factory = choose(source_uri, factory_source, 1, "create")
    hover = client.query("textDocument/hover", factory)
    assert hover["contents"]["value"] == "fn create(x : number, y : number) -> model", hover
    definition = client.query("textDocument/definition", factory)
    assert definition["uri"] == factories.as_uri() and definition["range"]["start"]["line"] == 1, definition
    edited = client.query("textDocument/rename", dict(factory, newName="at_position"))["changes"]
    assert set(edited) == {factories.as_uri(), source_uri} and all(len(edits) == 1 for edits in edited.values()), edited

    unfinished = 'import "/lib/Factories.bl" as lib\nlib.model.\n'
    replace(unfinished, version + 6)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 1, "model.", True))
    assert {item["label"] for item in choices} == {"create"}, choices
    unfinished = unfinished.replace("lib.model.", "lib.model.create(")
    replace(unfinished, version + 7)
    signature = client.query("textDocument/signatureHelp", choose(source_uri, unfinished, 1, "create(", True))
    assert signature["signatures"][0]["label"] == "fn create(x : number, y : number) -> model", signature

    own = "model := dict { position : vec2 }\nfn model.create() -> model return model() end\n"
    unfinished = own + "model.\n"
    replace(unfinished, version + 8)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 2, "model.", True))
    assert {item["label"] for item in choices} == {"create"}, choices
    unfinished = own + "fn demo()\n    model : model\n    model.\nend\n"
    replace(unfinished, version + 9)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 4, "model.", True))
    assert {item["label"] for item in choices} == {"position", "keys", "values", "contains"}, choices

    options = """import blit
import window as screen
import image
scale : screen.scale = screen.scale.FIT
screen.create(640, 480, scale = scale)
"""
    assert replace(options, version + 10) == []
    hover = client.query("textDocument/hover", choose(source_uri, options, 3, "FIT"))
    assert "window_scale" in hover["contents"]["value"], hover
    signature = client.query("textDocument/signatureHelp", choose(source_uri, options, 4, "scale ="))
    assert "scale : window_scale" in signature["signatures"][0]["label"], signature
    unfinished = options + "screen.scale.\n"
    replace(unfinished, version + 11)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, "screen.scale.", True))
    assert {item["label"] for item in choices} == {"FIT", "STRETCH", "PIXEL_PERFECT", "NONE", "FILL"} | ENUM_TYPE_METHODS, choices
    unfinished = options + "image.format.\n"
    replace(unfinished, version + 12)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, "image.format.", True))
    assert {item["label"] for item in choices} == {"PNG", "JPEG", "BMP", "WEBP"} | ENUM_TYPE_METHODS, choices
    mistakes = options.replace("scale = scale", "scale = image.format.JPG")
    [diagnostic] = replace(mistakes, version + 13)
    assert "unknown" in diagnostic["message"] and "JPG" in diagnostic["message"], diagnostic
    [diagnostic] = replace(mistakes.replace("JPG", "JPEG"), version + 14)
    assert diagnostic["message"] == "expected window_scale, got image_format", diagnostic
    unfinished = options + "blit.blend_mode.\n"
    replace(unfinished, version + 15)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, "blit.blend_mode.", True))
    assert {item["label"] for item in choices} == {"ALPHA", "SCREEN", "ERASE", "REPLACE", "MULTIPLY", "ADD",
                                                  "SUBTRACT", "DARKEN", "LIGHTEN", "DIFFERENCE", "OVERLAY"} | ENUM_TYPE_METHODS, choices
    unfinished = options + "blit.mask_mode.\n"
    replace(unfinished, version + 16)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, "blit.mask_mode.", True))
    assert {item["label"] for item in choices} == {"ALPHA", "INVERSE", "STENCIL", "COLOR"} | ENUM_TYPE_METHODS, choices

    typography = """import font
direction : font.direction = font.direction.AUTO
font.measure("Blit", vec2(0, 0), direction = direction)
"""
    assert replace(typography, version + 17) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, typography, 2, "direction ="))
    label = signature["signatures"][0]["label"]
    assert "bounds : vec2 or rect" in label and "wrap" not in label, signature
    assert "align : font_align" in label, signature
    assert "direction : font_direction" in signature["signatures"][0]["label"], signature
    positions = {"TOP_LEFT", "TOP_CENTER", "TOP_RIGHT", "CENTER_LEFT", "CENTER", "CENTER_RIGHT",
                 "BOTTOM_LEFT", "BOTTOM_CENTER", "BOTTOM_RIGHT"}
    for index, (group, expected) in enumerate((("align", positions), ("direction", {"AUTO", "LTR", "RTL"}))):
        unfinished = typography + f"font.{group}.\n"
        replace(unfinished, version + 18 + index)
        params = choose(source_uri, unfinished, 3, f"font.{group}.", True)
        choices = client.query("textDocument/completion", params)
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    audio = 'import audio\naudio.bus_filter("Master", audio.filter.LOWPASS, 500)\n'
    assert replace(audio, version + 20) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, audio, 1, "audio.filter"))
    assert "kind : audio_filter" in signature["signatures"][0]["label"], signature
    for index, (group, expected) in enumerate((("filter", {"LOWPASS", "HIGHPASS", "BANDPASS"}),
                                               ("finish_reason", {"FINISHED", "STOPPED", "ERROR"}))):
        unfinished = audio + f"audio.{group}.\n"
        replace(unfinished, version + 21 + index)
        params = choose(source_uri, unfinished, 2, f"audio.{group}.", True)
        choices = client.query("textDocument/completion", params)
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices
    mismatched = audio.replace("audio.filter.LOWPASS", "audio.finish_reason.FINISHED")
    [diagnostic] = replace(mismatched, version + 23)
    assert diagnostic["message"] == "expected audio_filter, got audio_finish_reason", diagnostic

    controls = """import input as controls
controls.key_down("escape")
controls.mouse_down("left")
controls.gamepad_down(0, button = "south")
controls.gamepad_axis(0, "leftx")
controls.cursor(controls.cursor_shape.TEXT)
controls.key_pressed("left gui")
controls.key_released("right gui")
"""
    assert replace(controls, version + 24) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, controls, 5, "controls.cursor_shape"))
    assert "shape : cursor_shape" in signature["signatures"][0]["label"], signature
    for line, prefix, expected in ((1, '"es', "Escape"), (2, '"le', "left"),
                                   (3, '"sou', "south"), (4, '"leftx', "leftx"),
                                   (6, '"left g', "Left GUI"), (7, '"right g', "Right GUI")):
        choices = client.query("textDocument/completion", choose(source_uri, controls, line, prefix, True))
        assert expected in {item["label"] for item in choices}, choices
        edit = next(item["textEdit"] for item in choices if item["label"] == expected)
        assert edit["range"]["end"] == position(controls, line, '"' + expected.lower(), True), edit
    unfinished = controls + 'controls.key_down("esc'
    replace(unfinished, version + 25)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 8, '"esc', True))
    assert {item["label"] for item in choices} == {"Escape"}, choices
    for index, (group, expected) in enumerate((
        ("device_type", {"KEYBOARD_MOUSE", "GAMEPAD"}),
        ("touch_kind", {"DOWN", "MOVE", "UP", "CANCEL"}),
        ("cursor_shape", {"DEFAULT", "TEXT", "WAIT", "CROSSHAIR", "PROGRESS", "MOVE", "NOT_ALLOWED", "POINTER",
                          "NWSE_RESIZE", "NESW_RESIZE", "EW_RESIZE", "NS_RESIZE", "NW_RESIZE", "N_RESIZE",
                          "NE_RESIZE", "E_RESIZE", "SE_RESIZE", "S_RESIZE", "SW_RESIZE", "W_RESIZE"}),
    )):
        unfinished = controls + f"controls.{group}.\n"
        replace(unfinished, version + 26 + index)
        choices = client.query("textDocument/completion",
                               choose(source_uri, unfinished, 8, f"controls.{group}.", True))
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    timeline = """import animation
import easing
import tween
target := {x := 0.0}
motion := tween.property(target, "x", 1.0, 1, ease = easing.curve.IN_QUAD)
tween.play(motion)
reason : tween.state = await tween.play(tween = motion)
alpha := 0
await tween.value(alpha, 255, 0.5)
"""
    assert replace(timeline, version + 29) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, timeline, 4, "ease ="))
    assert "ease : easing_curve" in signature["signatures"][0]["label"], signature
    for line, result in ((5, "void"), (6, "tween_state")):
        label = f"fn play(tween : tween) -> {result}"
        hints = client.query("textDocument/signatureHelp", choose(source_uri, timeline, line, "play(", True))
        assert hints["signatures"][0]["label"] == label, hints
        info = client.query("textDocument/hover", choose(source_uri, timeline, line, "play"))
        assert label in info["contents"]["value"], info
    hints = client.query("textDocument/signatureHelp", choose(source_uri, timeline, 8, "255"))
    assert hints["activeParameter"] == 1 and "ease : easing_curve" in hints["signatures"][0]["label"], hints
    variable = choose(source_uri, timeline, 8, "alpha")
    edits = client.query("textDocument/rename", dict(variable, newName="opacity"))["changes"][source_uri]
    assert sorted(edit["range"]["start"]["line"] for edit in edits) == [7, 8], edits
    choices = client.query("textDocument/completion", variable)
    assert not any(item["label"] == "<sample>" for item in choices), choices
    easing_choices = {"LINEAR"} | {f"{direction}_{family}"
                                   for direction in ("IN", "OUT", "IN_OUT")
                                   for family in ("SINE", "QUAD", "CUBIC", "QUART", "QUINT", "EXPO", "CIRC",
                                                  "BACK", "BOUNCE", "ELASTIC")}
    for index, (group, expected) in enumerate((
        ("animation.direction", {"FORWARD", "REVERSE", "PING_PONG"}),
        ("easing.curve", easing_choices),
        ("tween.state", {"IDLE", "PLAYING", "PAUSED", "FINISHED", "CANCELED", "STOPPED"}),
    )):
        unfinished = timeline + f"{group}.\n"
        replace(unfinished, version + 30 + index)
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, timeline.count("\n"), f"{group}.", True))
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    map_source = """import tilemap
import pathfinding
map := tilemap.load("map.tmj", format = tilemap.format.TILED)
grid := pathfinding.grid(16, 12, corners = pathfinding.corners.STRICT)
"""
    assert replace(map_source, version + 33) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, map_source, 2, "format ="))
    assert "format : tilemap_format" in signature["signatures"][0]["label"], signature
    for index, (group, expected) in enumerate((
        ("tilemap.projection", {"ORTHOGONAL", "ISOMETRIC"}),
        ("tilemap.format", {"AUTO", "LDTK", "TILED"}),
        ("pathfinding.corners", {"STRICT", "ONE_OPEN", "ALLOW"}),
    )):
        unfinished = map_source + f"{group}.\n"
        replace(unfinished, version + 34 + index)
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, 4, f"{group}.", True))
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    emitter = """import particles
cloud := particles.create()
particles.style(cloud, primitive = particles.primitive.CIRCLE)
"""
    assert replace(emitter, version + 37) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, emitter, 2, "primitive ="))
    assert "primitive : particle_primitive" in signature["signatures"][0]["label"], signature
    [diagnostic] = replace(emitter.replace("particles.primitive.CIRCLE", "particles.shape_type.CIRCLE"), version + 38)
    assert diagnostic["message"] == "expected particle_primitive, got particle_shape", diagnostic
    for index, (group, expected) in enumerate((
        ("shape_type", {"POINT", "RECT", "CIRCLE", "POLYGON"}),
        ("primitive", {"RECT", "CIRCLE"}),
        ("collision_mode", {"OFF", "BOUNCE", "KILL"}),
    )):
        unfinished = emitter + f"particles.{group}.\n"
        replace(unfinished, version + 39 + index)
        choices = client.query("textDocument/completion",
                               choose(source_uri, unfinished, 3, f"particles.{group}.", True))
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    canvas_config = """import canvas
import window
surface := canvas.create(32, 24, resolution = canvas.resolution.FIXED, filter = window.filter.LINEAR)
print(canvas.pixel_size(surface))
free(surface)
"""
    assert replace(canvas_config, version + 42) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, canvas_config, 2, "resolution ="))
    assert "resolution : canvas_resolution" in hints["signatures"][0]["label"], hints
    partial_canvas = canvas_config.replace("canvas.resolution.FIXED", "canvas.resolution.")
    replace(partial_canvas, version + 43)
    choices = client.query("textDocument/completion", choose(source_uri, partial_canvas, 2, "canvas.resolution.", True))
    assert {"WINDOW_DENSITY", "FIXED"} | ENUM_TYPE_METHODS == {item["label"] for item in choices}, choices
    obsolete_filter = canvas_config.replace("filter = window.filter.LINEAR", "linear = true")
    [diagnostic] = replace(obsolete_filter, version + 44)
    assert "unknown argument 'linear'" in diagnostic["message"], diagnostic

    transition = """import canvas
import scene
before := canvas.create(16, 16)
after := canvas.create(16, 16)
scene.transition(before, after, 0.5, style = scene.transition_type.WIPE, direction = scene.direction.RIGHT)
"""
    assert replace(transition, version + 45) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, transition, 4, "style ="))
    label = signature["signatures"][0]["label"]
    assert "style : scene_transition_type" in label and "direction : scene_direction" in label, signature
    for index, (group, expected) in enumerate((
        ("transition_type", {"CROSSFADE", "FADE", "CIRCLE", "WIPE", "SLIDE", "PIXELATE", "DISSOLVE"}),
        ("direction", {"LEFT", "RIGHT", "UP", "DOWN"}),
    )):
        unfinished = transition + f"scene.{group}.\n"
        replace(unfinished, version + 46 + index)
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, f"scene.{group}.", True))
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    if "--without-locale" in sys.argv[2:]:
        prefix = "import lo"
        replace(prefix, version + 48)
        choices = client.query("textDocument/completion", choose(source_uri, prefix, 0, "lo", True))
        assert "locale" not in {item["label"] for item in choices}, choices
    else:
        localized = 'import locale\nform : locale.plural_form = locale.plural(3, "ar")\n'
        assert replace(localized, version + 48) == []
        hover = client.query("textDocument/hover", choose(source_uri, localized, 1, "plural("))
        assert "-> locale_plural_form" in hover["contents"]["value"], hover
        unfinished = localized + "locale.plural_form.\n"
        replace(unfinished, version + 49)
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, 2, "plural_form.", True))
        assert {item["label"] for item in choices} == {"ZERO", "ONE", "TWO", "FEW", "MANY", "OTHER"} | ENUM_TYPE_METHODS, choices

    transport = ('import http\nimport tcp\nimport ws\nimport net\n'
                 'request := http.start("http://127.0.0.1", method = http.method.GET)\n')
    assert replace(transport, version + 50) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, transport, 4, "method ="))
    assert "method : http_method" in hints["signatures"][0]["label"], hints
    for index, (group, expected) in enumerate((
        ("http.method", {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS"}),
        ("tcp.state", {"CONNECTING", "CONNECTED"}),
        ("ws.state", {"CONNECTING", "OPEN", "CLOSING", "CLOSED"}),
        ("ws.message_kind", {"TEXT", "BINARY", "CLOSE"}),
        ("net.state", {"CONNECTING", "CONNECTED", "DISCONNECTING", "DISCONNECTED"}),
    )):
        unfinished = transport + f"{group}.\n"
        replace(unfinished, version + 51 + index)
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, f"{group}.", True))
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    streams = 'import fs\nhandle := fs.open("data")\nfs.seek(handle, -1, origin = fs.origin.END)\n'
    assert replace(streams, version + 56) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, streams, 2, "origin ="))
    assert "origin : file_origin" in hints["signatures"][0]["label"], hints
    for index, (group, expected) in enumerate((
        ("fs.origin", {"START", "CURRENT", "END"}),
        ("fs.kind", {"FILE", "DIRECTORY", "OTHER"}),
    )):
        unfinished = streams + f"{group}.\n"
        replace(unfinished, version + 57 + index)
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, 3, f"{group}.", True))
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    byte_order = 'import binary\ndata := binary.create(4)\nbinary.write_u32(data, 0, 100, endian = binary.endian.BIG)\n'
    assert replace(byte_order, version + 59) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, byte_order, 2, "endian ="))
    assert "endian : binary_endian" in hints["signatures"][0]["label"], hints
    unfinished = (byte_order + "binary.endian.\n"
                  "saved := binary.load(plain_dicts = true, path = \"old.bls\")\n"
                  "decoded := binary.decode(data, plain_dicts = false)\n")
    replace(unfinished, version + 60)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 3, "binary.endian.", True))
    assert {item["label"] for item in choices} == {"LITTLE", "BIG"} | ENUM_TYPE_METHODS, choices
    for line, first in ((4, "path"), (5, "bytes")):
        hints = client.query("textDocument/signatureHelp", choose(source_uri, unfinished, line, "plain_dicts = ", True))
        assert hints["activeParameter"] == 1, hints
        assert [p["label"] for p in hints["signatures"][0]["parameters"]] == [first, "plain_dicts"], hints

    codecs = ('import archive\nimport compress\n'
              'builder := archive.create("data.pack", format = compress.format.GZIP)\n')
    assert replace(codecs, version + 61) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, codecs, 2, "format ="))
    assert "format : compression_format" in hints["signatures"][0]["label"], hints
    unfinished = codecs + "compress.format.\n"
    replace(unfinished, version + 62)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 3, "compress.format.", True))
    assert {item["label"] for item in choices} == {"AUTO", "ZSTD", "GZIP", "ZIP", "STORE"} | ENUM_TYPE_METHODS, choices

    noise_basis = 'import noise\nsample := noise.fractal(0.5, 0.5, kind = noise.kind.CELLULAR)\n'
    assert replace(noise_basis, version + 63) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, noise_basis, 1, "kind ="))
    assert "kind : noise_kind" in hints["signatures"][0]["label"], hints
    unfinished = noise_basis + "noise.kind.\n"
    replace(unfinished, version + 64)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 2, "noise.kind.", True))
    assert {item["label"] for item in choices} == {"PERLIN", "SIMPLEX", "CELLULAR", "VALUE"} | ENUM_TYPE_METHODS, choices

    controllers = 'import input\nfamily : input.gamepad_type = input.gamepad_info(1).type\n'
    assert replace(controllers, version + 65) == []
    unfinished = controllers + "input.gamepad_type.\n"
    replace(unfinished, version + 66)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 2, "input.gamepad_type.", True))
    assert {item["label"] for item in choices} == {
        "UNKNOWN", "STANDARD", "XBOX360", "XBOXONE", "PS3", "PS4", "PS5", "SWITCH_PRO",
        "JOYCON_LEFT", "JOYCON_RIGHT", "JOYCON_PAIR", "GAMECUBE", "STEAM",
    } | ENUM_TYPE_METHODS, choices

    displays = 'import monitor\nimport window\nsize := monitor.size(id = 1)\nwindow.set_monitor(id = 1)\n'
    assert replace(displays, version + 67) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, displays, 2, "id ="))
    assert "id : int" in hints["signatures"][0]["label"], hints
    unfinished = displays + "monitor.orientation.\n"
    replace(unfinished, version + 68)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 4, "monitor.orientation.", True))
    assert {item["label"] for item in choices} == {
        "UNKNOWN", "LANDSCAPE", "LANDSCAPE_FLIPPED", "PORTRAIT", "PORTRAIT_FLIPPED",
    } | ENUM_TYPE_METHODS, choices

    unfinished = displays + "monitor.event_kind.\n"
    replace(unfinished, version + 69)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 4, "monitor.event_kind.", True))
    assert {item["label"] for item in choices} == {
        "CONNECTED", "DISCONNECTED", "MOVED", "ORIENTATION_CHANGED", "DESKTOP_MODE_CHANGED",
        "MODE_CHANGED", "SCALE_CHANGED", "USABLE_BOUNDS_CHANGED", "WINDOW_CHANGED",
    } | ENUM_TYPE_METHODS, choices

    display_mode = 'import window\nwindow.set_mode(window.mode.FULLSCREEN, width = 1280, height = 720)\n'
    assert replace(display_mode, version + 70) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, display_mode, 1, "width ="))
    assert "mode : window_mode" in hints["signatures"][0]["label"], hints
    for index, (group, expected) in enumerate((
        ("mode", {"WINDOWED", "BORDERLESS", "FULLSCREEN"}),
        ("event_kind", {"FOCUS_GAINED", "FOCUS_LOST", "RESIZED", "PIXEL_SIZE_CHANGED", "MONITOR_CHANGED", "CLOSE_REQUESTED"}),
    )):
        unfinished = display_mode + f"window.{group}.\n"
        replace(unfinished, version + 71 + index)
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, 2, f"window.{group}.", True))
        assert {item["label"] for item in choices} == expected | ENUM_TYPE_METHODS, choices

    viewport = '''import window
window.set_viewport(320, 180, window.scale.FIT, filter = window.filter.NEAREST)
'''
    assert replace(viewport, version + 73) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, viewport, 1, "filter ="))
    assert "filter : window_filter" in hints["signatures"][0]["label"], hints
    unfinished = viewport + "window.filter.\n"
    replace(unfinished, version + 74)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 2, "window.filter.", True))
    assert {item["label"] for item in choices} == {"LINEAR", "NEAREST"} | ENUM_TYPE_METHODS, choices
    level = 'import tilemap\nmap := tilemap.load("demo.ldtk")\nmetadata := tilemap.info(map = map)\n'
    assert replace(level, version + 75) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, level, 2, "map ="))
    assert "map : tilemap" in hints["signatures"][0]["label"] and "-> dict" in hints["signatures"][0]["label"], hints
    unfinished = level + "tilemap.layer_type.\ntilemap.layer_kind.\ntilemap.lay\n"
    replace(unfinished, version + 76)
    layer_types = {"TILES", "AUTO_TILES", "INT_GRID", "ENTITIES", "IMAGE", "GROUP"} | ENUM_TYPE_METHODS
    for row, name in [(3, "layer_type"), (4, "layer_kind")]:
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, row, f"tilemap.{name}.", True))
        assert {item["label"] for item in choices} == layer_types, choices
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, "tilemap.lay", True))
    assert {"layer", "layer_index", "layer_type", "layer_kind"} <= {item["label"] for item in choices}, choices

    named_layers = (
        'import tilemap\nmap := tilemap.load("demo.ldtk")\n'
        'layer := tilemap.layer(map, name = "Terrain")\n'
        'legacy := tilemap.layer_index(map, name = "Terrain")\n'
        'info := tilemap.layer_info(map, layer)\n'
        'layer_type : tilemap.layer_type = info.type\n'
        'layer_kind : tilemap.layer_kind = info.kind\n'
    )
    named_layers += 'shapes := tilemap.collision_shapes(map, layer, cells = rect(0, 0, 3, 2))\nfree(shapes)\n'
    named_layers += 'art : int = tilemap.frame_tile(map, tile = 1)\n'
    named_layers += 'open_path : bool = tilemap.line_clear(map, vec2.ZERO, vec2(8, 5), layer = "Terrain")\n'
    assert replace(named_layers, version + 77) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, named_layers, 10, "layer ="))
    label = hints["signatures"][0]["label"]
    assert "line_clear(map : tilemap, start : vec2, finish : vec2" in label and "layer : any" in label and "-> bool" in label, hints
    choices = client.query("textDocument/completion", choose(source_uri, named_layers, 10, "tilemap.line", True))
    assert "line_clear" in {item["label"] for item in choices}, choices
    hints = client.query("textDocument/signatureHelp", choose(source_uri, named_layers, 9, "tile ="))
    assert "frame_tile(map : tilemap, tile : int) -> int" in hints["signatures"][0]["label"], hints
    choices = client.query("textDocument/completion", choose(source_uri, named_layers, 9, "tilemap.fra", True))
    assert "frame_tile" in {item["label"] for item in choices}, choices
    hints = client.query("textDocument/signatureHelp", choose(source_uri, named_layers, 7, "cells ="))
    label = hints["signatures"][0]["label"]
    assert "cells : rect" in label and "position : vec2" in label and "-> array" in label, hints
    choices = client.query("textDocument/completion", choose(source_uri, named_layers, 7, "tilemap.coll", True))
    assert "collision_shapes" in {item["label"] for item in choices}, choices
    hints = client.query("textDocument/signatureHelp", choose(source_uri, named_layers, 2, "name ="))
    assert "layer(map : tilemap, name : string)" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, named_layers, 3, "name ="))
    assert "name : string" in hints["signatures"][0]["label"], hints

    entities = 'import tilemap\nmap := tilemap.load("demo.ldtk")\nentities := tilemap.entities(map, "Actors", include_raw = true)\n'
    assert replace(entities, version + 78) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, entities, 2, "include_raw ="))
    assert "include_raw : bool" in hints["signatures"][0]["label"], hints
    unfinished = entities + "tilemap.entity_kind.\n"
    replace(unfinished, version + 79)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 3, "tilemap.entity_kind.", True))
    assert {item["label"] for item in choices} == {
        "ENTITY", "RECTANGLE", "ELLIPSE", "POINT", "POLYGON", "POLYLINE", "TILE", "TEXT",
    } | ENUM_TYPE_METHODS, choices

    factories = (entities + 'registry : dict[string, fn] = {}\n'
                 'tilemap.register_entity(registry, "Spawn", factory = fn(entity : dict, offset : vec2) '
                 'return entity.position + offset end, arguments = [vec2(0, 0)])\n'
                 'actor := tilemap.instantiate(registry, entity = entities[0])\n')
    assert replace(factories, version + 80) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, factories, 4, "factory ="))
    assert "factory : fn" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, factories, 4, "arguments ="))
    assert "arguments : array" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, factories, 5, "entity ="))
    assert "entity : dict" in hints["signatures"][0]["label"], hints
    unfinished = factories + "tilemap.instant\n"
    replace(unfinished, version + 81)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 6, "tilemap.instant", True))
    assert any(item["label"] == "instantiate" for item in choices), choices

    collision = ('import physics\nimport tilemap\nmap := tilemap.load("demo.ldtk")\nworld := physics.world()\n'
                 'terrain : tile_collision = tilemap.build_collision(map, "Solid", world = world)\n'
                 'tilemap.update_collision(terrain, cell = vec2(2, 3))\n')
    assert replace(collision, version + 82) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, collision, 4, "world ="))
    assert "world : physics_world" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, collision, 5, "cell ="))
    assert "collision : tile_collision" in hints["signatures"][0]["label"], hints

    navigation = ('import pathfinding\nimport tilemap\nmap := tilemap.load("demo.ldtk")\n'
                  'rules := [{layer := "Solid", block := tilemap.navigation_block.SOLID}]\n'
                  'grid : path_grid = tilemap.build_navigation(map, rules, diagonals = true)\n'
                  'tilemap.update_navigation(grid, map, rules, region = rect(1, 2, 3, 4), tile = 5)\n'
                  'origin := pathfinding.origin(grid)\n')
    assert replace(navigation, version + 83) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, navigation, 4, "diagonals ="))
    assert "diagonals : bool" in hints["signatures"][0]["label"] and "-> path_grid" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, navigation, 5, "region ="))
    assert "grid : path_grid" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, navigation, 5, "tile =", True))
    assert "tile : int" in hints["signatures"][0]["label"] and hints["activeParameter"] == 4, hints
    unfinished = navigation + "tilemap.navigation_block.\n"
    replace(unfinished, version + 84)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 7, "tilemap.navigation_block.", True))
    assert {item["label"] for item in choices} == {"NEVER", "OCCUPIED", "EMPTY", "SOLID"} | ENUM_TYPE_METHODS, choices

    background = ('import tilemap\nmap := tilemap.load("level.ldtk")\n'
                  'tilemap.draw(map, background = true)\n'
                  'tilemap.draw_background(map, position = vec2(10, 15))\n')
    assert replace(background, version + 85) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, background, 2, "background ="))
    assert "background : bool" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, background, 3, "position ="))
    assert "position : vec2" in hints["signatures"][0]["label"], hints

    world = ('import tilemap\nworld : tile_world = tilemap.load_world("rooms.world")\n'
             'levels := tilemap.world_levels(world)\n'
             'room := tilemap.load_level(world, level = levels[0].id)\n')
    assert replace(world, version + 86) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, world, 3, "level ="))
    assert "world : tile_world" in hints["signatures"][0]["label"], hints
    unfinished = world + "tilemap.world_\n"
    replace(unfinished, version + 87)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 4, "tilemap.world_", True))
    assert {"world_level", "world_levels", "world_neighbors"} <= {item["label"] for item in choices}, choices

    rooms = ('import tilemap\nworld := tilemap.load_world("rooms.world")\n'
             'stream := tilemap.room_stream(world)\n'
             'room := tilemap.load_room(stream, level = "entry")\n'
             'room.data.enemies = []\ntilemap.draw(room.map)\nprint(room.index)\n')
    assert replace(rooms, version + 88) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, rooms, 3, "level ="))
    assert "stream : room_stream" in hints["signatures"][0]["label"], hints
    for line, word, expected in ((4, "data", "data : dict"), (5, "map)", "map : tilemap"), (6, "index", "index : int")):
        hover = client.query("textDocument/hover", choose(source_uri, rooms, line, word))
        assert hover["contents"]["value"] == expected, hover
    invalid = rooms + "room.map = room.map\n"
    [diagnostic] = replace(invalid, version + 89)
    assert diagnostic["code"] == "BL2002" and diagnostic["message"] == "tile room properties are read-only", diagnostic
    invalid = rooms.replace("print(room.index)", "print(room.width)")
    [diagnostic] = replace(invalid, version + 90)
    assert diagnostic["code"] == "BL2002" and diagnostic["message"] == "unknown tile room property", diagnostic
    unfinished = rooms + "room.\n"
    replace(unfinished, version + 91)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 7, "room.", True))
    assert {item["label"] for item in choices} == {"data", "index", "map"}, choices

    edits = ('import tilemap\nmap := tilemap.create(128, 128, 8, 8)\n'
             'tilemap.fill(map, rect(0, 0, 16, 16), 0)\n'
             'dirty := tilemap.dirty_region(map, reset = true)\n')
    assert replace(edits, version + 92) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, edits, 2, "rect("))
    assert "region : rect" in hints["signatures"][0]["label"], hints
    unfinished = edits + "tilemap.move_\n"
    replace(unfinished, version + 93)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 4, "tilemap.move_", True))
    assert [item["label"] for item in choices] == ["move_layer"], choices

    paths = ('import pathfinding\nimport tilemap\nmap := tilemap.create(8, 8, 4, 4)\n'
             'grid := tilemap.build_navigation(map, diagonals = true)\n'
             'route : array[vec2] = []\n'
             'found := pathfinding.find_into(grid, end = vec2(3, 3), start = vec2(1, 1), radius = 0.65, output = route, smooth = true)\n')
    assert replace(paths, version + 94) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, paths, 5, "smooth ="))
    assert "output : array" in hints["signatures"][0]["label"] and "smooth : bool" in hints["signatures"][0]["label"], hints
    for name, index in (("end = ", 2), ("start = ", 1), ("output = ", 3), ("radius = ", 5)):
        hints = client.query("textDocument/signatureHelp", choose(source_uri, paths, 5, name, True))
        assert hints["activeParameter"] == index, hints
    unfinished = paths + "pathfinding.set_\n"
    replace(unfinished, version + 95)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 6, "pathfinding.set_", True))
    assert {item["label"] for item in choices} == {"set_weight", "set_weights"}, choices

    clips = ('import animation\nimport image\nsheet := image.create(8, 8, #ffffff)\n'
             'definition := animation.create(sheet)\nframes := [rect(1, 2, 3, 4)]\n'
             'animation.add(definition, "idle", frames)\n'
             'player := animation.instance(definition)\nanimation.set_progress(player, progress = 0.5)\n')
    assert replace(clips, version + 96) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, clips, 7, "progress ="))
    assert "instance : animator" in hints["signatures"][0]["label"], hints
    assert "progress : float" in hints["signatures"][0]["label"], hints
    unfinished = clips + "animation.current_\n"
    replace(unfinished, version + 97)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 8, "animation.current_", True))
    assert [item["label"] for item in choices] == ["current_clip"], choices

    bindings = ('import input\ninput.capture_defaults()\ninput.capture_control(axis_threshold = 0.7)\n'
                'control := input.next_control()\nloaded := input.load_bindings("controls.json")\n'
                'input.rebind("jump", 0, "key:J", player = 1)\n')
    assert replace(bindings, version + 98) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, bindings, 5, "player ="))
    assert "binding : string" in hints["signatures"][0]["label"], hints
    unfinished = bindings + "input.capture_\n"
    replace(unfinished, version + 99)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 6, "input.capture_", True))
    assert {item["label"] for item in choices} == {"capture_defaults", "capture_control"}, choices

    resources = ('import image\nimport resource\npicture := image.create(4, 6, #ffffff)\n'
                 'details := resource.info(value = picture)\nassert(resource.valid(picture))\n')
    assert replace(resources, version + 102) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, resources, 3, "value ="))
    assert "value : any" in hints["signatures"][0]["label"], hints
    unfinished = resources + "resource.v\n"
    replace(unfinished, version + 103)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, "resource.v", True))
    assert [item["label"] for item in choices] == ["valid"], choices

    measurements = ('import debug\nimport pathfinding\nimport runtime\n'
                    'grid := pathfinding.grid(4, 6)\nruntime.measure()\nreport := runtime.stats()\n'
                    'debug.draw_navigation(grid, cell_size = vec2(8, 8))\n')
    assert replace(measurements, version + 104) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, measurements, 6, "cell_size ="))
    assert "cell_size : vec2" in hints["signatures"][0]["label"], hints
    unfinished = measurements + "runtime.st\n"
    replace(unfinished, version + 105)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 7, "runtime.st", True))
    assert [item["label"] for item in choices] == ["stats"], choices

    collections = ('items := [1, 3]\nadd(items, 2, index = 1)\n'
                   'data := {}\nadd(data, "checkpoint", nil)\nassert(data.contains("checkpoint"))\n')
    assert replace(collections, version + 106) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, collections, 1, "index ="))
    assert "index : number" in hints["signatures"][0]["label"], hints
    assert "collection : dict, key : any" in hints["signatures"][1]["label"], hints
    hover = client.query("textDocument/hover", choose(source_uri, collections, 4, "contains"))
    assert "fn contains(key : any) -> bool" in hover["contents"]["value"], hover

    mathematics = ('import math\nassert(math.approximately(math.deg_to_rad(180), math.PI))\n'
                   'math.P\n')
    replace(mathematics, version + 107)
    hints = client.query("textDocument/signatureHelp", choose(source_uri, mathematics, 1, "approximately(", True))
    assert "epsilon : number" in hints["signatures"][0]["label"], hints
    choices = client.query("textDocument/completion", choose(source_uri, mathematics, 2, "math.P", True))
    assert {item["label"] for item in choices} == {"PI"}, choices

    unicode = ('import text\nname := text.lower("Player")\n'
               'assert(name.equals("Player", ignore_case = true))\nname.\n')
    replace(unicode, version + 108)
    hints = client.query("textDocument/signatureHelp", choose(source_uri, unicode, 2, "ignore_case ="))
    assert "ignore_case : bool" in hints["signatures"][0]["label"], hints
    choices = client.query("textDocument/completion", choose(source_uri, unicode, 3, "name.", True))
    assert {item["label"] for item in choices} == {"equals"}, choices

    enums = ('state := enum { START STOP }\ncurrent := state.START\n'
             'assert(state.contains(current))\nassert(current.name() == "START")\n'
             'state.\ncurrent.\n')
    replace(enums, version + 109)
    hints = client.query("textDocument/signatureHelp", choose(source_uri, enums, 2, "contains(", True))
    assert "fn contains(value : any) -> bool" == hints["signatures"][0]["label"], hints
    for line, prefix, expected in ((4, "state.", {"START", "STOP"} | ENUM_TYPE_METHODS),
                                   (5, "current.", {"name"})):
        choices = client.query("textDocument/completion", choose(source_uri, enums, line, prefix, True))
        assert {item["label"] for item in choices} == expected, choices

    services = ('import rpc\nimport net\nimport steam\nimport xpack\nimport resource\nimport debug\nimport image\n'
                'fn query(peer : net_peer) -> any\n'
                '    return await rpc.call(peer, "score", timeout = 2)\nend\n'
                'metadata := xpack.inspect("levels.xpack")\n'
                'image.size(image.create(1, 1))\n')
    assert not (issues := replace(services, version + 110)), issues
    hints = client.query("textDocument/signatureHelp", choose(source_uri, services, 8, "timeout ="))
    assert "timeout : float" in hints["signatures"][0]["label"], hints
    hover = client.query("textDocument/hover", choose(source_uri, services, 10, "inspect"))
    assert "fn inspect(path : string, key : array = optional) -> dict" == hover["contents"]["value"], hover
    for shift, (snippet, expected) in enumerate((
            ("rpc.broad", {"broadcast"}),
            ("steam.lobby_", {"lobby_create", "lobby_find", "lobby_join", "lobby_leave", "lobby_members", "lobby_get", "lobby_set"}),
            ("resource.wa", {"watch"}),
            ("debug.draw_perf", {"draw_performance"})), start=111):
        unfinished = services + snippet + "\n"
        replace(unfinished, version + shift)
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, 12, snippet, True))
        assert {item["label"] for item in choices} == expected, choices

    enum_defaults = ('import "/lib/Rules.bl" as api\n'
                     'ore := enum { DIRT = 43 COAL = -8 }\n'
                     'sample := dict { phase : api.state }\n'
                     'record : sample\n'
                     'fn check()\n'
                     '    current : ore\n'
                     '    assert(current == ore.DIRT and record.phase == api.state.READY)\n'
                     'end\nfree(record)\n')
    assert replace(enum_defaults, version + 115) == []
    hover = client.query("textDocument/hover", choose(source_uri, enum_defaults, 6, "current"))
    assert "current : ore" in hover["contents"]["value"], hover
    definition = client.query("textDocument/definition", choose(source_uri, enum_defaults, 2, "state"))
    assert definition["uri"] == rules_uri and definition["range"]["start"]["line"] == 0, definition

    for shift, declaration in enumerate(("current : vacant", "sample := dict { phase : vacant }"), start=116):
        empty_enum = f"vacant := enum {{}}\n{declaration}\n"
        [diagnostic] = replace(empty_enum, version + shift)
        assert diagnostic["code"] == "BL2001", diagnostic
        assert diagnostic["message"] == "empty enum vacant has no default member", diagnostic
        assert diagnostic["range"]["start"] == position(empty_enum, 1, "vacant"), diagnostic

    conversions = ('import "/lib/Rules.bl" as api\n'
                   'current := convert("READY", api.state)\n'
                   'assert(current == api.state.READY)\n'
                   'assert(convert("12", "int") == 12)\n')
    assert replace(conversions, version + 118) == []
    hover = client.query("textDocument/hover", choose(source_uri, conversions, 1, "convert"))
    assert hover["contents"]["value"] == "fn convert(value : string or number, to : state) -> state", hover
    hover = client.query("textDocument/hover", choose(source_uri, conversions, 2, "current"))
    assert hover["contents"]["value"] == "current : state", hover
    hover = client.query("textDocument/hover", choose(source_uri, conversions, 3, "convert"))
    assert hover["contents"]["value"].splitlines() == [
        "fn convert(value : any, to : scalar type or string) -> any",
        "fn convert(value : string or number, to : enum type) -> enum",
    ], hover
    hints = client.query("textDocument/signatureHelp", choose(source_uri, conversions, 1, "api"))
    assert hints["activeParameter"] == 1 and hints["signatures"][0]["label"].endswith("-> state"), hints
    definition = client.query("textDocument/definition", choose(source_uri, conversions, 1, "state"))
    assert definition["uri"] == rules_uri and definition["range"]["start"]["line"] == 0, definition
    partial = conversions.replace('"READY"', '"RE"')
    [diagnostic] = replace(partial, version + 119)
    assert diagnostic["message"] == "unknown member name for enum state", diagnostic
    choices = client.query("textDocument/completion", choose(source_uri, partial, 1, "RE", True))
    assert [item["label"] for item in choices] == ["READY"], choices
    incomplete_type = conversions.replace('api.state)', 'api.st)')
    assert replace(incomplete_type, version + 120)
    choices = client.query("textDocument/completion", choose(source_uri, incomplete_type, 1, "api.st", True))
    assert [item["label"] for item in choices] == ["state"], choices

    enum_keys = ('import "/lib/Rules.bl" as api\n'
                 'levels : dict[api.state, int] = {\n'
                 '    api.state.READY := 1\n'
                 '}\n'
                 'assert(levels[api.state.READY] == 1)\nfree(levels)\n')
    assert replace(enum_keys, version + 121) == []
    ready = choose(source_uri, enum_keys, 2, "READY")
    hover = client.query("textDocument/hover", ready)
    assert hover["contents"]["value"] == "READY : state", hover
    definition = client.query("textDocument/definition", ready)
    assert definition["uri"] == rules_uri and definition["range"]["start"]["line"] == 0, definition
    edits = client.query("textDocument/rename", dict(ready, newName="QUEUED"))["changes"]
    assert set(edits) == {source_uri, rules_uri}, edits
    assert [edit["range"]["start"]["line"] for edit in edits[source_uri]] == [2, 4], edits
    assert all(edit["newText"] == "QUEUED" for file_edits in edits.values() for edit in file_edits), edits
    client.query("textDocument/rename", dict(ready, newName="DONE"), error=-32602)

    for shift, (prefix, expected) in enumerate((("RE", ["READY"]), ("", ["READY", "DONE"])), start=122):
        partial = enum_keys.replace("READY :=", prefix + " :=")
        assert replace(partial, version + shift)
        choices = client.query("textDocument/completion", choose(source_uri, partial, 2, "api.state." + prefix, True))
        assert {item["label"] for item in choices} == set(expected), choices

    invalid_key = enum_keys.replace("api.state.READY :=", "api.state.MISSING :=")
    [diagnostic] = replace(invalid_key, version + 124)
    assert diagnostic["code"] == "BL2002" and "unknown enum member 'MISSING'" in diagnostic["message"], diagnostic
    assert diagnostic["range"]["start"] == position(invalid_key, 2, "MISSING"), diagnostic

    incomplete_key = enum_keys.replace("api.state.READY := 1", "api.state.")
    assert replace(incomplete_key, version + 125)
    choices = client.query("textDocument/completion", choose(source_uri, incomplete_key, 2, "api.state.", True))
    assert {"READY", "DONE"} <= {item["label"] for item in choices}, choices

    literal_keys = ('offset : int = 2\n'
                    'levels : dict[number, string] = {\n'
                    '    -1 := "negative"\n'
                    '    (offset) := "computed"\n'
                    '}\nfree(levels)\n'
                    'original := { offset := "literal" }\nfree(original)\n')
    assert replace(literal_keys, version + 126) == []
    key_variable = choose(source_uri, literal_keys, 3, "offset")
    hover = client.query("textDocument/hover", key_variable)
    assert hover["contents"]["value"] == "offset : int", hover
    edits = client.query("textDocument/rename", dict(key_variable, newName="shift"))["changes"]
    assert [edit["range"]["start"]["line"] for edit in edits[source_uri]] == [0, 3], edits
    assert edits[source_uri][1]["range"] == {"start": {"line": 3, "character": 5},
                                             "end": {"line": 3, "character": 11}}, edits
    mistyped = literal_keys.replace('-1 := "negative"', 'false := "negative"')
    [diagnostic] = replace(mistyped, version + 127)
    assert diagnostic["code"] == "BL2001" and "expected number, got bool" in diagnostic["message"], diagnostic
    assert diagnostic["range"]["start"] == position(mistyped, 2, "false"), diagnostic

    patch_source = ('import patch\n'
                    'picture : ninepatch = ninepatch(rect(0, 0, 4, 4), rect(1, 1, 1, 1), center = patch.fill.NONE)\n'
                    'print(picture.source)\n')
    assert replace(patch_source, version + 128) == []
    field = choose(source_uri, patch_source, 2, "source")
    hover = client.query("textDocument/hover", field)
    assert hover["contents"]["value"] == "source : rect", hover
    choices = client.query("textDocument/completion", choose(source_uri, patch_source, 2, "picture.", True))
    assert {item["label"] for item in choices} == {"source", "borders", "mode", "edges", "center"}, choices

    painting = """import draw as paint
paint.text("Blit", bounds = rect(0, 0, 96, 48))
paint.polygon([vec2(0, 0), vec2(20, 0), vec2(0, 20)], #ffffff)
"""
    assert replace(painting, version + 132) == []
    shapes = client.query("textDocument/completion", choose(source_uri, painting, 2, "paint.", True))
    polygon = next(item for item in shapes if item["label"] == "polygon")
    assert "points : array[vec2]" in polygon["detail"], polygon
    for line, word, expected in [(1, "bounds", "bounds : vec2 or rect"), (2, "#ffffff", "points : array[vec2]")]:
        signature = client.query("textDocument/signatureHelp", choose(source_uri, painting, line, word))
        assert expected in signature["signatures"][0]["label"], signature
    [diagnostic] = replace(painting.replace("rect(0, 0, 96, 48)", "true"), version + 133)
    assert diagnostic["message"] == "expected vec2 or rect, got bool", diagnostic

    scalar_types = {"byte", "short", "int", "float", "number", "bool", "string"}
    scalar = 'health := convert("45", int)\nname := convert(to = string, value = health)\n'
    assert replace(scalar, version + 134) == []
    hover = client.query("textDocument/hover", choose(source_uri, scalar, 0, "int"))
    assert hover["contents"]["value"] == "int : int", hover
    hover = client.query("textDocument/hover", choose(source_uri, scalar, 1, "name"))
    assert hover["contents"]["value"] == "name : string", hover
    hints = client.query("textDocument/signatureHelp", choose(source_uri, scalar, 1, "string"))
    assert hints["activeParameter"] == 1 and "scalar type or string" in hints["signatures"][0]["label"], hints

    def conversion_choices(source, after):
        items = client.query("textDocument/completion", choose(source_uri, source, 0, after, True))
        return {item["label"] for item in items if item.get("detail") == "scalar conversion target"}

    assert conversion_choices(scalar, '", ') == scalar_types
    assert conversion_choices(scalar, '", i') == {"int"}
    items = client.query("textDocument/completion", choose(source_uri, scalar, 0, '", i', True))
    edit = next(item["textEdit"] for item in items if item["label"] == "int")
    assert edit["range"]["end"] == position(scalar, 0, "int", True), edit
    assert not conversion_choices(scalar, "convert(")
    for shift, (code, prefix, expected) in enumerate((
        ('x := convert("45", ', '", ', scalar_types),
        ('x := convert(to = st', 'to = st', {"string"}),
        ('x := convert("45", "i")', '"i', set()),
        ('x := convert("45", (int))', '(i', {"int"}),
        ('x := convert("45", kind + st)', '+ st', set()),
        ('fn pick(int : string) print(convert(1, int)) end', '1, ', scalar_types - {"int"}),
    ), start=135):
        replace(code, version + shift)
        assert conversion_choices(code, prefix) == expected, code

    # Replace the whole target at every cursor boundary, keeping the original UTF-16 coordinates.
    revision = version + 141
    # The same list can be requested on different lines and with different
    # suffixes. Verify every returned edit against each document version.
    for lines, word in ((800, "clamp"), (1, "abs")):
        before = "import math\r\n" + "// 🐟\r\n" * lines + 'print("🚀", math.'
        after = "(12, 0, 100))" if word == "clamp" else "(-1))"
        code = before + word + after
        assert replace(code, revision) == []
        revision += 1
        items = client.query("textDocument/completion", choose(source_uri, code, lines + 1, "math.", True))
        assert {"clamp", "abs"} <= {item["label"] for item in items}
        for item in items:
            check_edit(code, item, before, after, item["label"])

    for target in sorted(scalar_types):
        for before, after in (('print("🐟", convert("1", ', '))'),
                              ('print(convert(1, to = ', '))'),
                              ('print(convert(to = ', ', value = 1))'),
                              ('print(convert(value = 1,\r\n    to = (', ')))')):
            code = before + target + after
            assert replace(code, revision) == []
            revision += 1
            line = before.count("\n")
            left = before.split("\n")[-1]
            for cursor in range(len(target) + 1):
                prefix = target[:cursor]
                request = choose(source_uri, code, line, left + prefix, True)
                items = client.query("textDocument/completion", request)
                assert {x["label"] for x in items if x.get("detail") == "scalar conversion target"} == {
                    name for name in scalar_types if name.startswith(prefix)}, (code, cursor)
                for item in items:
                    check_edit(code, item, before, after, item["label"])

    # Restore the missing quote only for analysis. A following string must
    # remain outside the edit, including when it looks like punctuation.
    for header, target, token, members in (
        ('state := enum { READY, REST, DONE }', 'state', 'READY', {'READY', 'REST', 'DONE'}),
        ('import "/lib/Rules.bl" as api', 'api.state', 'READY', {'READY', 'DONE'}),
        ('import window as win', 'win.scale', 'FIT', {'FIT', 'FILL', 'NONE', 'PIXEL_PERFECT', 'STRETCH'}),
    ):
        for lead, tail in (
            ('print("🐟", convert("', ', ' + target + '), "message")'),
            ('print(convert("', ', ' + target + '), convert("' + token + '", ' + target + '))'),
            ('print(convert(value = "', '\t, to = ' + target + '), [", loot"])'),
            ('print(convert("', '\r\n    , ' + target + '))'),
            ('print(convert(to = ' + target + ', value = "', '), "), loot")'),
            ('item := convert(to = ' + target + ', value = "', ''),
        ):
            before = header + '\r\n' + lead
            code = before + token + tail
            issues = replace(code, revision)
            revision += 1
            assert any(d["code"] in ("BL1002", "BL1003") for d in issues), (code, issues)
            for cursor in range(len(token) + 1):
                prefix = token[:cursor]
                request = choose(source_uri, code, 1, lead + prefix, True)
                items = client.query("textDocument/completion", request)
                expected = {name for name in members if name.startswith(prefix)}
                assert {x["label"] for x in items} == expected, (code, cursor, items)
                for item in items:
                    assert item["kind"] == 20, item
                    check_edit(code, item, before, tail, item["label"])

    # A local value can shadow an enum, and a target string is not a value.
    for lead, tail in (
        ('kind := enum { READY }\nfn read(kind : string) print(convert("', ', kind)) end'),
        ('kind := enum { READY }\nprint(convert(to = "', ', value = kind))'),
        ('kind := enum { READY }\nprint("', ', kind)'),
        ('kind := enum { READY }\nprint(convert("', ', int))'),
    ):
        code = lead + 'RE' + tail
        assert replace(code, revision)
        revision += 1
        request = choose(source_uri, code, 1, lead.split("\n")[-1] + 'RE', True)
        assert not any(x["kind"] == 20 for x in client.query("textDocument/completion", request))

    # A mid-token completion must replace the existing suffix without consuming adjacent syntax.
    (library / "Play as pilot.bl").touch()
    for before, token, after in (
        ('import ', 'math', ' as calc'),
        ('import "/', 'lib', '/Rules.bl" as api'),
        ('import "/lib/', 'Rules.bl', '" as api'),
        ('import "/lib/', 'Rules.bl', ' as api'),
        ('import "/lib/', 'Rules.bl', '\tas\tapi'),
        ('import "/lib/', 'Rules.bl', '  as  api'),
        ('import "/lib/', 'Rules.bl', '\tas'),
        ('import "/lib/', 'Play as pilot.bl', ' \tas\tapi // keep'),
        ('import "/lib/', 'Unsaved.bl', '" as api'),
        ('import "/lib/Rules.bl" as api\nprint(api.', 'score', '(7))'),
        ('import "/lib/Factories.bl" as lib\nitem := lib.model.', 'create', '(1, 2)\nfree(item)'),
        ('import math as calc\nprint(calc.', 'clamp', '(2, 0, 4))'),
        ('import physics as sim\nprint(sim.', 'overlap_point', '(vec2.ZERO, mask = 2))'),
        ('import physics\nprint(physics.', 'nearest', '(radius = 24, point = vec2.ZERO))'),
        ('import pathfinding as nav\nfn walk(g : path_grid) print(nav.', 'next_step', '(g, vec2.ZERO, end = vec2(1, 1))) end'),
        ('import blit\nblit.', 'light', '(vec2(0, 0), 4, spread = 90)'),
        ('import blit\nblit.', 'sun', '(45, elevation = 30)'),
        ('import tilemap\nfn shade(m : tilemap) tilemap.', 'draw_normals', '(m, layer = 0) end'),
        ('import tilemap as tiles\nfn point(m : tilemap) print(tiles.', 'tile_to_world',
         '(m, vec2.ZERO, center = true, position = vec2.ZERO, layer = 0)) end'),
        ('import tilemap as tiles\nfn cell(m : tilemap) print(tiles.', 'world_to_tile',
         '(m, vec2.ZERO, layer = "Ground", position = vec2.ZERO)) end'),
        ('import tilemap\nfn pick(m : tilemap) print(tilemap.', 'from_gid', '(m, gid = 1)) end'),
        ('import tilemap\nfn bind(m : tilemap, s : image) tilemap.', 'set_normals', '(m, 1, s) end'),
        ('import blit\nfn face(img : image)\n    blit.', 'normal', '(img, vec2.ZERO, rotation = 90)\nend'),
        ('import noise as field\ncloud := field.', 'texture', '(8, 8, seamless = true)\nfree(cloud)'),
        ('import noise as n\nw := n.texture_weight(vec2.ZERO, 4, 4, kind = n.kind.', 'CELLULAR', ')'),
        ('import noise\ncloud := noise.texture(4, 4, kind = noise.kind.', 'SIMPLEX', ')\nfree(cloud)'),
        ('import blit\nfn lake(img : image)\n    blit.', 'ripple', '(img, rect(0, 0, 1, 1), vec2.ZERO, 2)\nend'),
        ('import blit\nfn lit(img : image)\n    blit.', 'lightmap', '(img, img, rect(0, 0, 1, 1))\nend'),
        ('import blit\nfn light(img : image)\n    blit.', 'glow', '(img, rect(0, 0, 1, 1), radius = 0)\nend'),
        ('import blit\nfn tint(img : image)\n    blit.', 'grade', '(img, rect(0, 0, 1, 1), hue = 120)\nend'),
        ('import math as calc\nprint(', 'calc', '.clamp(2, 0, 4))'),
        ('fn play(score : number)\n    print("🐟", ', 'score', ')\nend'),
        ('fn play() end\n', 'play', '()'),
        ('', 'print', '("score")'),
        ('', 'assert', '(true)'),
        ('score := 2\n', 'if', ' score == 2 then print(score) end'),
        ('print(vec2.', 'ZERO', ')'),
        ('print(vec2.', 'length', '(vec2.ZERO))'),
        ('a := vec2.ZERO\nprint(a.', 'move_toward', '(a, 3))'),
        ('player := dict { health : number }\np := player()\nprint(p.', 'health', ')\nfree(p)'),
        ('state := enum { READY, DONE }\nprint(state.', 'READY', ')'),
        ('state := enum { READY, DONE }\nprint(state.', 'names', '())'),
        ('state := enum { READY, DONE }\nprint(convert("', 'READY', '", state))'),
        ('import window\nprint(window.scale.', 'FIT', ')'),
        ('import window\nprint(convert("', 'FIT', '", window.scale))'),
        ('import input\ninput.key_down("', 'Left GUI', '")'),
        ('import input\ninput.key_down("', 'Escape', ''),
        ('import input\ninput.key_down("', 'Left GUI', ''),
        ('import input\nprint(input.key_down("', 'Left GUI', '), "message")'),
        ('import input\nprint(input.key_down("', 'Keypad )', '), "message")'),
        ('import input\nprint(input.key_down("', ',', '"), "message")'),
    ):
        code = before + token + after
        replace(code, revision)
        revision += 1
        for cursor in range(len(token) + 1):
            request = choose(source_uri, code, before.count("\n"), before.split("\n")[-1] + token[:cursor], True)
            items = client.query("textDocument/completion", request)
            assert token in {item["label"] for item in items}, (code, cursor)
            for item in items:
                check_edit(code, item, before, after, item["label"])

    # A physical key name can itself end with an argument delimiter. A
    # following comma or parenthesis still belongs to the enclosing call.
    before = 'import input as pad\r\nprint("🐟", pad.key_pressed(key = "'
    for token, after in (
        (']', ''), (',', ''), ('Keypad ,', ''), ('Keypad )', ''),
        ('Keypad = (AS400)', ''), ('Keypad )', '))'), ('Keypad ,', ', shortcut = true))'),
        ('Escape', '))'), ('Left GUI', ', shortcut = true))'), ('', ', shortcut = true))'),
        ('Keypad )', ' ))'), (',', '\t))'), ('Keypad ,', ' , shortcut = true))'),
        ('Left GUI', ' ))'), ('Escape', '\t))'), ('', ' , shortcut = true))'),
    ):
        code = before + token + after
        replace(code, revision)
        revision += 1
        for cursor in range(len(token) + 1):
            point = choose(source_uri, code, 1, before.split("\n")[-1] + token[:cursor], True)
            items = client.query("textDocument/completion", point)
            assert items and (not token or token in {item["label"] for item in items}), (token, cursor)
            for item in items:
                check_edit(code, item, before, after, item["label"])

    walk = ('import pathfinding as nav\nfn walk(g : path_grid)\n'
            '    print(nav.next_step(end = vec2.ONE, grid = g, start = vec2.ZERO))\nend')
    assert replace(walk, revision) == []
    revision += 1
    for param, index in (("end", 2), ("grid", 0), ("start", 1)):
        hint = client.query("textDocument/signatureHelp", choose(source_uri, walk, 2, param + " = ", True))
        assert hint["activeParameter"] == index and "end : vec2" in hint["signatures"][0]["label"], hint
    precise = walk.replace("next_step(", "route(radius = 0.65, ")
    assert replace(precise, revision) == []
    revision += 1
    for param, index in (("radius", 3), ("end", 2), ("grid", 0), ("start", 1)):
        hint = client.query("textDocument/signatureHelp", choose(source_uri, precise, 2, param + " = ", True))
        assert hint["activeParameter"] == index and "radius : float" in hint["signatures"][0]["label"], hint
    bad = walk.replace("vec2.ONE", "123")
    [diagnostic] = replace(bad, revision)
    revision += 1
    assert diagnostic["code"] == "BL2001" and "vec2" in diagnostic["message"], diagnostic
    assert diagnostic["range"]["start"] == position(bad, 2, "123")

    placed = ('import tilemap as tiles\nfn mark(m : tilemap, base : vec2)\n'
              '    p := tiles.tile_to_world(m, vec2.ZERO, layer = "Ground", center = true, position = base)\n'
              '    print(tiles.world_to_tile(m, p, layer = 0, position = base))\nend')
    assert replace(placed, revision) == []
    revision += 1
    for row, param, index in ((2, "layer", 4), (2, "center", 2), (2, "position", 3),
                              (3, "layer", 3), (3, "position", 2)):
        hint = client.query("textDocument/signatureHelp", choose(source_uri, placed, row, param + " = ", True))
        assert hint["activeParameter"] == index and "position : vec2" in hint["signatures"][0]["label"], hint
    bad = placed.replace("position = base", "position = 123", 1)
    [diagnostic] = replace(bad, revision)
    revision += 1
    assert diagnostic["code"] == "BL2001" and "vec2" in diagnostic["message"], diagnostic
    assert diagnostic["range"]["start"] == position(bad, 2, "123")

    beam = 'import blit\nblit.light(vec2(0, 0), 12, softness = 0.4, direction = 90)'
    assert replace(beam, revision) == []
    revision += 1
    hint = client.query("textDocument/signatureHelp", choose(source_uri, beam, 1, "softness = ", True))
    assert hint["activeParameter"] == 7 and "spread" in hint["signatures"][0]["label"], hint

    surface = ('import blit\nfn shade(norm : canvas)\n'
               '    blit.light(vec2.ZERO, 16, height = 4, normals = norm, blockers = [rect(1, 2, 3, 4)], '
               'shadow_samples = 32, shadow_radius = 4)\n'
               '    blit.sun(15, normals = norm)\nend')
    assert replace(surface, revision) == []
    revision += 1
    for row, param, index in ((2, "height = ", 9), (2, "normals = ", 8), (2, "blockers = ", 10),
                              (2, "shadow_radius = ", 11), (2, "shadow_samples = ", 12), (3, "normals = ", 4)):
        hint = client.query("textDocument/signatureHelp", choose(source_uri, surface, row, param, True))
        assert hint["activeParameter"] == index and "normals" in hint["signatures"][0]["label"], hint

    cloud = ('import noise\ncloud := noise.texture(32, 16, seamless = true, scale = vec2(2, 3), '
             'seed = 3, kind = noise.kind.VALUE, octaves = 2, low = #001122, high = #334455, '
             'gain = 0.4, lacunarity = 1.5, offset = vec2.ZERO)\nfree(cloud)')
    assert replace(cloud, revision) == []
    revision += 1
    for index, param in enumerate(("scale", "kind", "seed", "octaves", "lacunarity", "gain",
                                   "low", "high", "offset", "seamless"), 2):
        hint = client.query("textDocument/signatureHelp", choose(source_uri, cloud, 1, param + " = ", True))
        assert hint["activeParameter"] == index and "image" in hint["signatures"][0]["label"], hint
    sample = ('import noise\nweight : number = noise.texture_weight(position = vec2.ZERO, height = 16, width = 32, '
              'seamless = true, scale = vec2(2, 3), seed = 3, kind = noise.kind.VALUE, octaves = 2, '
              'gain = 0.4, lacunarity = 1.5, offset = vec2.ZERO)')
    assert replace(sample, revision) == []
    revision += 1
    for index, param in enumerate(("position", "width", "height", "scale", "kind", "seed", "octaves",
                                   "lacunarity", "gain", "offset", "seamless")):
        hint = client.query("textDocument/signatureHelp", choose(source_uri, sample, 1, param + " = ", True))
        assert hint["activeParameter"] == index and "-> number" in hint["signatures"][0]["label"], hint
    bad = cloud.replace("noise.kind.VALUE", "123")
    [diagnostic] = replace(bad, revision)
    revision += 1
    assert diagnostic["code"] == "BL2001" and "noise_kind" in diagnostic["message"], diagnostic
    assert diagnostic["range"]["start"] == position(bad, 1, "123")

    pond = ('import blit\nfn lake(img : image)\n'
            '    blit.ripple(img, rect(0, 0, 1, 1), center = vec2.ZERO, radius = 2, '
            'width = 8, amplitude = -1, wavelength = 4)\nend')
    assert replace(pond, revision) == []
    revision += 1
    for param, index in (("center", 2), ("radius", 3), ("amplitude", 4), ("wavelength", 5), ("width", 6)):
        hint = client.query("textDocument/signatureHelp", choose(source_uri, pond, 2, param + " = ", True))
        assert hint["activeParameter"] == index and "image or canvas or animator" in hint["signatures"][0]["label"]
    bad = pond.replace("ripple(img,", "ripple(123,")
    [diagnostic] = replace(bad, revision)
    revision += 1
    assert diagnostic["code"] == "BL2001" and "expected image, canvas or animator" in diagnostic["message"]
    assert diagnostic["range"]["start"] == position(bad, 2, "123")

    lit = ('import blit\nfn lit(img : image, lights : canvas)\n'
           '    blit.lightmap(img, lights, rect(0, 0, 1, 1), strength = 0.5)\nend')
    assert replace(lit, revision) == []
    revision += 1
    hint = client.query("textDocument/signatureHelp", choose(source_uri, lit, 2, "strength = ", True))
    assert hint["activeParameter"] == 3 and hint["signatures"][0]["label"].count("image or canvas or animator") == 2
    for argument in ("img", "lights"):
        bad = lit.replace("lightmap(img, lights,", "lightmap(" + ("123, lights," if argument == "img" else "img, 123,"))
        [diagnostic] = replace(bad, revision)
        revision += 1
        assert diagnostic["code"] == "BL2001" and "expected image, canvas or animator" in diagnostic["message"]
        assert diagnostic["range"]["start"] == position(bad, 2, "123")

    glow = ('import blit\nfn light(img : image)\n'
            '    blit.glow(img, rect(0, 0, 1, 1), softness = 0.1, radius = 6)\nend')
    assert replace(glow, revision) == []
    revision += 1
    hint = client.query("textDocument/signatureHelp", choose(source_uri, glow, 2, "softness = ", True))
    assert hint["activeParameter"] == 5 and "image or canvas or animator" in hint["signatures"][0]["label"], hint

    grade = ('import blit\nfn tint(img : image)\n'
             '    blit.grade(img, rect(0, 0, 1, 1), mask = #ff000080, temperature = -1, hue = 120, sepia = 0.5)\nend')
    assert replace(grade, revision) == []
    revision += 1
    hint = client.query("textDocument/signatureHelp", choose(source_uri, grade, 2, "mask = ", True))
    assert hint["activeParameter"] == 6 and "image or canvas or animator" in hint["signatures"][0]["label"], hint
    for slot, name in ((7, "sepia"), (8, "temperature")):
        hint = client.query("textDocument/signatureHelp", choose(source_uri, grade, 2, name + " = ", True))
        assert hint["activeParameter"] == slot and name in hint["signatures"][0]["label"], hint
    for name, colors in (("palette_replace", "#ee5500, #0033ff"), ("palette_swap", "[#ee5500], [#0033ff]")):
        palette = ('import blit as fx\nfn team(img : image) -> image\n'
                   f'    return fx.{name}(img, {colors}, preserve_alpha = true)\nend')
        assert replace(palette, revision) == []
        revision += 1
        hint = client.query("textDocument/signatureHelp", choose(source_uri, palette, 2, "preserve_alpha = ", True))
        assert hint["activeParameter"] == 3 and "preserve_alpha" in hint["signatures"][0]["label"], hint

    alpha = ('import image as art\nfn prepare(normals : image, paint : image) -> image\n'
             '    return art.with_alpha(source = paint, image = normals)\nend')
    assert replace(alpha, revision) == []
    revision += 1
    hint = client.query("textDocument/signatureHelp", choose(source_uri, alpha, 2, "source = ", True))
    assert hint["activeParameter"] == 1 and "with_alpha(image : image, source : image) -> image" in hint["signatures"][0]["label"], hint

    bad_grade = grade.replace("grade(img,", "grade(123,")
    [diagnostic] = replace(bad_grade, revision)
    revision += 1
    assert diagnostic["code"] == "BL2001" and "expected image, canvas or animator" in diagnostic["message"], diagnostic
    assert diagnostic["range"]["start"] == position(bad_grade, 2, "123"), diagnostic

    def fixes(diagnostics, selection=None, **context):
        return client.query("textDocument/codeAction", {
            "textDocument": document(source_uri),
            "range": selection or diagnostics[0]["range"],
            "context": {"diagnostics": diagnostics, **context},
        })

    for header, body, line, module_name in (
        ("", 'draw.text("Start", vec2.ZERO)', 0, "draw"),
        ("", 'stats := dict { math : number }\nprint(math.abs(-1))', 0, "math"),
        ("", 'skill := enum { math, fire }\nprint(skill.math, math.abs(-1))', 0, "math"),
        ("", 'stats := dict { score : number }\n(self : stats) fn math() print(self.score) end\n'
             'print(math.abs(-1))', 0, "math"),
        ("", 'stats := dict { score : number }\nfn stats.math() -> stats return stats(score = 3) end\n'
             'print(math.abs(-1))', 0, "math"),
        ("// HUD\n", 'fn label()\n    draw.text("Start", vec2.ZERO)\nend', 1, "draw"),
        ("// Pilot 🚀\r\nimport fs as files // local\r\nimport window\r\n",
         'print("🌟", math.abs(-2))', 2, "math"),
        ('import "/lib/Rules.bl" as api\n', 'print(text.upper("hello"))', 0, "text"),
    ):
        code = header + body
        issues = replace(code, revision)
        assert len(issues) == 1 and issues[0]["code"] == "BL2002", issues
        assert not fixes(issues, only=["refactor"])
        assert not fixes([dict(issues[0], source="other")])
        assert not fixes(issues, selection={"start": issues[0]["range"]["end"],
                                            "end": issues[0]["range"]["start"]})
        [action] = fixes(issues, only=["quickfix"])
        assert action["kind"] == "quickfix" and action["title"] == "Import " + module_name, action
        [change] = action["edit"]["documentChanges"]
        assert change["textDocument"] == {"uri": source_uri, "version": revision}
        [edit] = change["edits"]
        start = {"line": line, "character": 0}
        assert edit["range"] == {"start": start, "end": start}, edit
        assert edit["newText"] == "import " + module_name + ("\r\n" if "\r\n" in header else "\n")
        lines = code.splitlines(keepends=True)
        lines.insert(line, edit["newText"])
        revision += 1
        fixed = "".join(lines)
        assert replace(fixed, revision) == []
        assert not fixes(issues)
        revision += 1

    for code in ('import math as calc\nprint(math.abs(-1))', 'print(math.unknown(-1))',
                 'print(math.abs("oops"))', 'print(abs(-1))', 'text.draw("start", vec2.ZERO)',
                 'fn render(math : any) print(math.abs(-1)) end\nprint(math.abs(-2))',
                 'import "/lib/Rules.bl" as math\nprint(math.abs(-1))'):
        issues = replace(code, revision)
        assert issues and not fixes(issues), (code, issues)
        revision += 1

    for code in ('print(math.abs(-1))\nprint(missing)', 'print(math.abs(-1))\nprint(text.upper())',
                 'import text as t\nprint(math.abs(-1))\nprint(text.upper("x"))'):
        issues = replace(code, revision)
        assert fixes(issues)[0]["title"] == "Import math", (code, issues)
        revision += 1

    # The parser often reports a trailing dot at the next token. Quick Fix
    # requests at the cursor may therefore carry no diagnostic at all.
    def cursor_fixes(code, token, line, **context):
        cursor = position(code, line, token, True)
        return fixes([], {"start": cursor, "end": cursor}, **context)

    # Vim's LSP client invokes actions from the cursor through EOL.
    for token in ("math", "math.", "math.floor()", "math.floor("):
        code = "print(unknown)\n    " + token + "\n"
        assert replace(code, revision)
        revision += 1
        end = position(code, 1, token, True)
        start = dict(end, character=end["character"] - 1)
        selection = {"start": start, "end": end}
        [action] = fixes([], selection, triggerKind=1)
        assert action["title"] == "Import math"
        assert not fixes([], selection, triggerKind=2)
        assert not fixes([], dict(selection, start={"line": 0, "character": 0}), triggerKind=1)
        assert not fixes([], selection, triggerKind=1, only=["refactor"])

    assert replace("import ", revision)
    revision += 1
    modules = client.query("textDocument/completion", choose(source_uri, "import ", 0, "import ", True))
    libraries = {item["label"] for item in modules if item.get("detail") == "native module"}
    assert {"image", "animation", "math"} <= libraries
    for name in sorted(libraries):
        for token in (name, name + "."):
            assert replace(token, revision)
            [action] = cursor_fixes(token, token, 0, only=["quickfix"])
            assert action["title"] == "Import " + name
            [change] = action["edit"]["documentChanges"]
            assert change["textDocument"] == {"uri": source_uri, "version": revision}
            start = {"line": 0, "character": 0}
            assert change["edits"] == [{"range": {"start": start, "end": start}, "newText": f"import {name}\n"}]
            revision += 1

            # An unfinished non-void function still needs a return after
            # importing. Check every module in this context, too.
            code = f"fn get_location(pos : vec2, sprite : image) -> vec2\n    {token}\nend"
            assert replace(code, revision)
            revision += 1
            [action] = cursor_fixes(code, token, 1)
            assert action["title"] == "Import " + name
            fixed = f"import {name}\n{code}"
            assert replace(fixed, revision)
            revision += 1
            assert not cursor_fixes(fixed, token, 2)

    assert len(libraries) == (48 if "--without-locale" in sys.argv[2:] else 49)
    for name in sorted(libraries):
        code = f"import {name}\n{name}."
        replace(code, revision)
        revision += 1
        items = client.query("textDocument/completion", choose(source_uri, code, 1, name + ".", True))
        member = next(item["label"] for item in items if item["kind"] == 3)
        for token in (name, name + ".", f"{name}.{member}(", f"{name}.{member}()"):
            for before, after in (
                    ("fn other()\n    print(1))\nend\nfn work()\n    ", "\nend"),
                    ('fn work()\n    x : int = "bad"\n    print(missing)\n    ', "\nend"),
                    ("fn work()\n    if true then\n        ", ""),
                    ("fn work()\n    for index in collision then\n        coll_loc := missing\n        ",
                     "\n        data.collision[index]\n    end\nend"),
                    ('import "/lib/Rules.bl" as api\nfn work()\n    print(1))\n    bad :=\n    ',
                     "\n    print(unknown)\nend")):
                code = before + token + after
                assert replace(code, revision)
                revision += 1
                [action] = cursor_fixes(code, token, before.count("\n"))
                [change] = action["edit"]["documentChanges"]
                assert change["textDocument"] == {"uri": source_uri, "version": revision - 1}
                start = {"line": 0, "character": 0}
                assert change["edits"] == [{"range": {"start": start, "end": start}, "newText": f"import {name}\n"}]
        for alias in ("", " as tools"):
            code = f"import {name}{alias}\nprint(1))\n{name}."
            assert replace(code, revision)
            revision += 1
            assert not cursor_fixes(code, name + ".", 2)

    code = "fn get_location(pos : vec2) -> vec2\n    math.floor()\nend"
    [issue] = replace(code, revision)
    revision += 1
    assert issue["code"] == "BL2002"
    assert fixes([issue])[0]["title"] == "Import math"
    for token in ("math", "math.", "math.floor", "math.floor(", "math.floor()"):
        [action] = cursor_fixes(code, token, 1)
        [edit] = action["edit"]["documentChanges"][0]["edits"]
        assert edit["newText"] == "import math\n"
    [issue] = replace("import math\n" + code, revision)
    revision += 1
    assert issue["code"] == "BL2002" and "number of arguments" in issue["message"]
    assert issue["range"]["start"] == {"line": 2, "character": 4}
    [issue] = replace(code.replace("floor()", "floor(pos.x)"), revision)
    revision += 1
    assert fixes([issue])[0]["title"] == "Import math"

    for expression, token, name in (("return math.", "math.", "math"), ("math.floor(", "math.floor(", "math"),
                                    ("math.floor", "math.floor", "math"), ("math.floor()\n    audio.", "audio.", "audio"),
                                    ("blit.\n    paint.blit()", "blit.", "blit")):
        body = code.replace("math.floor()", expression)
        assert replace(body, revision)
        revision += 1
        [action] = cursor_fixes(body, token, body[:body.index(token)].count("\n"))
        assert action["title"] == "Import " + name

    header = '// Player 🚀\r\nimport fs as files\r\n'
    code = header + 'img_pipe := image.\r\nfn exit() free(img_pipe) end\r\n'
    assert replace(code, revision)
    revision += 1
    assert not cursor_fixes(code, "image.", 2, only=["refactor"])
    [action] = cursor_fixes(code, "image.", 2)
    [edit] = action["edit"]["documentChanges"][0]["edits"]
    assert edit["newText"] == "import image\r\n" and edit["range"]["start"] == {"line": 2, "character": 0}
    fixed = header + edit["newText"] + code[len(header):]
    assert replace(fixed, revision)
    revision += 1
    assert not cursor_fixes(fixed, "image.", 3)
    items = client.query("textDocument/completion", choose(source_uri, fixed, 3, "image.", True))
    assert "load" in {item["label"] for item in items}

    for marked in ("// image.|", 'print("image.| ")', "other.image.|", "imaginary.|",
                   "import image|", "import image as art\nimage.|", "import image\nimage.|",
                   'import "/lib/Rules.bl" as image\nimage.|', "fn f(image : any)\n    image.|\nend",
                   "fn f(image : any) end\nimage.|",
                   "fn f() -> int\n    math.|\nend\nfn g(math : any) end",
                   "fn f() -> int\n    math.florr()|\nend", "import math as m\nmath.floor()|",
                   "print(missing)\n// math.floor()|", 'print(missing)\nprint("math.| ")'):
        before, after = marked.split("|")
        replace(before + after, revision)
        revision += 1
        cursor = position(before, before.count("\n"), before.splitlines()[-1], True)
        assert not fixes([], {"start": cursor, "end": cursor}), marked

    # Keep the project import diagnostic until the file is repaired.
    code = 'import "./missing.bl"\nimg := image'
    [issue] = replace(code, revision)
    revision += 1
    assert issue["code"] == "BL3001" and issue["range"]["start"] == {"line": 0, "character": 0}
    assert cursor_fixes(code, "image", 1)[0]["title"] == "Import image"
    code = 'import "/lib/Rules.bl" as api\nimg := image'
    [issue] = replace(code, revision)
    revision += 1
    assert issue["code"] == "BL2002"
    assert cursor_fixes(code, "image", 1)[0]["title"] == "Import image"

    for code in ('print(math.abs(-1))\nimage.', 'img := image.load("a.png")\nimage.'):
        assert replace(code, revision)
        revision += 1
        [action] = cursor_fixes(code, "image.", 1)
        assert action["title"] == "Import image"

    # A second missing native call must not suppress the first fix. Return
    # just one edit and re-check the next diagnostic against the new version.
    code = 'print(math . abs(-1))\nprint(text.upper("x"))'
    for name in ("math", "text"):
        issues = replace(code, revision)
        revision += 1
        [action] = fixes(issues)
        assert action["title"] == "Import " + name
        [edit] = action["edit"]["documentChanges"][0]["edits"]
        assert edit["newText"] == "import " + name + "\n"
        lines = code.splitlines(keepends=True)
        lines.insert(edit["range"]["start"]["line"], edit["newText"])
        code = "".join(lines)
    assert not replace(code, revision)
    revision += 1

    escaped_dir = library / "Scenes {🐟}"
    escaped_dir.mkdir()
    (escaped_dir / "Hero {blue}.bl").write_text("export score := 1\n")
    for before, token, after in (
        ('import "/lib/', r'Scenes \{🐟\}', r'/Hero \{blue\}.bl" as scene'),
        (r'import "/lib/Scenes \{🐟\}/', r'Hero \{blue\}.bl', '" as scene'),
    ):
        code = before + token + after
        assert replace(code, revision) == []
        revision += 1
        for cursor in range(len(token) + 1):
            request = choose(source_uri, code, 0, before + token[:cursor], True)
            items = client.query("textDocument/completion", request)
            if cursor and token[cursor - 1] == "\\":
                assert not items, (code, cursor, items)
                continue
            assert items and all(x["kind"] == (19 if after.startswith("/") else 17) for x in items), items
            for item in items:
                insertion = item["label"].replace("{", r"\{").replace("}", r"\}")
                check_edit(code, item, before, after, insertion)

    code = "fn broken()\n    coll_loc := grid\nend"
    issues = replace(code, revision)
    revision += 1
    assert fixes(issues)[0]["title"] == "Import grid"

    code = "x : )\nfn valid()\n print( 1 )\nend\n"
    assert replace(code, revision)[0]["code"] == "BL2001"
    revision += 1
    [edit] = client.query("textDocument/formatting", {
        "textDocument": document(source_uri), "options": {"tabSize": 2, "insertSpaces": True}})
    assert edit["range"]["start"]["line"] == 1
    assert edit["newText"] == "fn valid()\n  print(1)\nend"

    # Closed scenes and nested compiler errors own their diagnostics.
    # Keep the caller usable and retire stale locations on the next edit.
    room = root / "room.bl"
    room.write_text("\n" * 32 + "fn enter()\n    collision := [1]\n    for index in collision then\n"
                    "        coll_loc := grid\n    end\nend\n", encoding="utf-8")
    nested = library / "Inner.bl"
    nested.write_text('value : number = "wrong"\n', encoding="utf-8")
    other_room = root / "other_room.bl"
    other_room.write_text('import "lib/Inner.bl"\n', encoding="utf-8")
    code = ('import scene\nimport math\ncurrent := scene.add("room.bl")\n'
            'scene.replace(current, "other_room.bl")\nprint(math.floor(2.1))\n')
    assert replace(code, revision) == []
    revision += 1
    [issue] = client.diagnostics(room.as_uri())
    assert issue["code"] == "BL2002" and issue["range"]["start"] == {"line": 35, "character": 20}
    assert issue["range"]["end"] == {"line": 35, "character": 24}
    [issue] = client.diagnostics(nested.as_uri())
    assert issue["code"] == "BL2001" and issue["range"]["start"] == {"line": 0, "character": 17}
    assert client.query("textDocument/hover", choose(source_uri, code, 4, "floor"))
    assert not replace('import "lib/Inner.bl"\n', revision)
    revision += 1
    assert client.diagnostics(room.as_uri()) == []
    assert client.diagnostics(nested.as_uri())[0]["code"] == "BL2001"
    assert not replace('print(1)\n', revision)
    revision += 1
    assert client.diagnostics(nested.as_uri()) == []
    for path in (room, other_room, nested):
        path.unlink()

    # A separate broken statement must not hide valid declarations in the current overlay.
    gameplay = ('import "/lib/Rules.bl" as api\n'
                'fn play() -> number\n'
                '    player := api.totals(amount = 3)\n'
                '    defer free(player)\n'
                '    return api.score(player.amount, 1)\n'
                'end\nprint(play())\n')
    # A refactor can break hundreds of statements before the cursor, including
    # declarations in the same scope and code in another module.
    for damage, expected in (("print(unknown)\n" * 250, "BL2002"),
                             ("print(1))\n" * 250, "BL1003"),
                             (('bad := missing\nprint(1))\n' * 125), "BL1003"),
                             ('print("unfinished\n' * 12, "BL1002"),
                             ("x := 1\nx := 2\n", "BL2002"),
                             ("unfinished : )\n", "BL2001"),
                             ('import "./gone.bl"\n', "BL3001"),
                             ("fn damaged(x : Removed) -> Removed\nreturn x\nend\n", "BL2001")):
        code = gameplay.replace("fn play", damage + "fn play")
        issues = replace(code, revision)
        revision += 1
        assert issues[0]["code"] == expected, (damage[:40], issues)
        row = code.splitlines().index("    return api.score(player.amount, 1)")
        use = choose(source_uri, code, row, "player")
        assert client.query("textDocument/hover", use)["contents"]["value"] == "player : totals"
        assert client.query("textDocument/definition", use)["range"]["start"]["line"] == row - 2
        assert client.query("textDocument/definition", choose(source_uri, code, row, "score"))["uri"] == rules_uri
        assert client.query("textDocument/signatureHelp", choose(source_uri, code, row, "amount, ", True))["activeParameter"] == 1
        for prefix, label in (("play", "player"), ("player.", "amount"), ("api.", "score")):
            items = client.query("textDocument/completion", choose(source_uri, code, row, prefix, True))
            assert label in {item["label"] for item in items}, (damage[:40], prefix)
        client.query("textDocument/rename", dict(use, newName="actor"), error=-32602)

    for header in ("if missing then", "for index in missing then", "if true then"):
        code = ("fn active(pos : vec2)\n    " + header + "\n" +
                "    print(unknown)\n    print(1))\n" * 125 +
                "    point := pos\n    print(point.x)\n")
        assert replace(code, revision)
        revision += 1
        row = code.count("\n") - 1
        use = choose(source_uri, code, row, "point")
        assert client.query("textDocument/definition", use)["range"]["start"]["line"] == row - 1
        assert "vec2" in client.query("textDocument/hover", use)["contents"]["value"]
        items = client.query("textDocument/completion", choose(source_uri, code, row, "point.", True))
        assert "x" in {item["label"] for item in items}
        refs = client.query("textDocument/references", dict(use, context={"includeDeclaration": True}))
        assert {loc["range"]["start"]["line"] for loc in refs} == {row - 1, row}

    code = 'fn broken()\n print(1))\nend\nfn intact()\n print( 2 )\nend\n'
    assert replace(code, revision)
    revision += 1
    [edit] = client.query("textDocument/formatting", {
        "textDocument": document(source_uri), "options": {"tabSize": 4, "insertSpaces": True}})
    assert edit["range"] == {"start": {"line": 3, "character": 0}, "end": {"line": 5, "character": 3}}
    assert edit["newText"] == "fn intact()\n    print(2)\nend"

    dependency = library / "Partial.bl"
    dependency.write_text("import math\nfn broken()\nprint(1))\nend\nexport fn value() -> number return 3 end\n",
                          encoding="utf-8")
    code = 'import "/lib/Partial.bl" as partial\nprint(partial.value())\nmath.floor(unknown)'
    assert not replace(code, revision)
    assert client.diagnostics(dependency.as_uri())[0]["code"] == "BL1003"
    revision += 1
    target = client.query("textDocument/definition", choose(source_uri, code, 1, "value"))
    assert target["uri"] == dependency.as_uri() and target["range"]["start"]["line"] == 4
    assert cursor_fixes(code, "math.floor(unknown)", 2)[0]["title"] == "Import math"
    dependency.unlink()

    for broken, expected_code in (('print(unknown)', 'BL2002'), ('score : number = "bad"', 'BL2001'),
                                  ('print(1))', 'BL1003'), ('print("unfinished', 'BL1002'),
                                  ('unused :=', 'BL1003'), ('print(api.missing)', 'BL3001'),
                                  ('const bad := unknown', 'BL2002'), ('defer print(unknown)', 'BL2002')):
        for line in (1, 4, 7):
            lines = gameplay.splitlines()
            lines.insert(line, broken)
            code = "\r\n".join(lines) + "\r\n"
            [issue] = replace(code, revision)
            revision += 1
            assert issue["code"] == expected_code, issue
            row = lines.index("    return api.score(player.amount, 1)")
            use = choose(source_uri, code, row, "player")
            hover = client.query("textDocument/hover", use)
            assert hover and hover["contents"]["value"] == "player : totals", (code, hover)
            definition = client.query("textDocument/definition", use)
            assert definition["uri"] == source_uri
            assert definition["range"]["start"] == position(code, 2 if line > 1 else 3, "player")
            function = choose(source_uri, code, row, "score")
            assert client.query("textDocument/definition", function)["uri"] == rules_uri
            arg = choose(source_uri, code, row, "amount, ", True)
            assert client.query("textDocument/signatureHelp", arg)["activeParameter"] == 1
            member = choose(source_uri, code, row, "player.a", True)
            items = client.query("textDocument/completion", member)
            item = next(x for x in items if x["label"] == "amount")
            before, after = code.split("player.amount")
            check_edit(code, item, before + "player.", after, "amount")
            client.query("textDocument/rename", dict(use, newName="actor"), error=-32602)

    for previous in ("// check the player.", "print(42) // sample :=", "// an unfinished call("):
        code = gameplay.replace("fn play()", previous + "\nprint(missing)\nfn play()")
        assert replace(code, revision)
        revision += 1
        use = choose(source_uri, code, 6, "player")
        assert client.query("textDocument/definition", use)["range"]["start"]["line"] == 4
    for prefix in ("player.", "player.a"):
        code = gameplay.replace("return api.score(player.amount, 1)", prefix) + "print(unknown)\n"
        assert replace(code, revision)
        revision += 1
        items = client.query("textDocument/completion", choose(source_uri, code, 4, prefix, True))
        assert "amount" in {x["label"] for x in items}, items
    for statement in ("print(missing) fuel := 42", "other := missing fuel := 42",
                      "print(2) @ fuel := 42", "print(2) 1e+ fuel := 42", "print(2) #1 fuel := 42",
                      "fuel := missing", "fuel : number = missing"):
        code = f'fuel := "outer"\nfn play()\n    {statement}\n    print(fuel)\nend\n'
        assert replace(code, revision)
        revision += 1
        use = choose(source_uri, code, 3, "fuel")
        target = client.query("textDocument/definition", use)
        hover = client.query("textDocument/hover", use)
        if statement.endswith("fuel := 42"):
            assert target["range"]["start"] == position(code, 2, "fuel"), statement
            assert hover["contents"]["value"] == "fuel : number", statement
        else:
            assert target is None and hover is None, statement

    # A broken multiline initializer must never capture the following call.
    # Even a successful retry can resolve its argument to the wrong variable.
    for lhs in ("fuel :=", "fuel : number =", "fuel := 1 +", "fuel := -"):
        for extra in ("", "    print(unknown)\r\n", "    print(1))\r\n"):
            code = ('fuel := "outer"\r\nfn measure(x : any) -> number return 1 end\r\n'
                    'fn play()\r\n' + extra + f'    {lhs} // keep\r\n    // next\r\n'
                    '        missing\r\n    measure(fuel)\r\nend\r\nplay()\r\n')
            assert replace(code, revision)
            revision += 1
            use = choose(source_uri, code, code.splitlines().index("    measure(fuel)"), "fuel")
            assert client.query("textDocument/definition", use) is None, code
            assert client.query("textDocument/hover", use) is None, code
            items = client.query("textDocument/completion", use)
            assert "fuel" not in {i["label"] for i in items}, code

    # A failed local initializer must not suggest fields from a hidden global.
    for local, member in (("rocket := engine(temperature = missing)", None),
                          ("rocket := engine(temperature = 42)", "temperature"),
                          ("if true then rocket := engine(temperature = missing) end", "thrust")):
        code = ('legacy := dict { thrust : number }\nengine := dict { temperature : number }\n'
                'rocket := legacy(thrust = 72)\nfn play()\n    ' + local +
                '\n    print(rocket.temperature)\nend\nplay()\nfree(rocket)\n')
        issues = replace(code, revision)
        revision += 1
        if "missing" in local:
            assert issues
        before, after = code.split("rocket.temperature")
        for n in range(2):
            use = choose(source_uri, code, 5, "rocket." + "t"[:n], True)
            items = client.query("textDocument/completion", use)
            fields = {i["label"] for i in items} & {"thrust", "temperature"}
            assert fields == ({member} if member else set()), (code, fields)
            for item in items:
                check_edit(code, item, before + "rocket.", after, item["label"])

    # Follow the cursor through branches without reserving names from sibling scopes.
    for block, hidden in (("if true then L Q end", True),
                          ("if false then print(1) else if true then L Q end", True),
                          ("if false then L else Q end", False),
                          ("for i in 2 then L Q end", True),
                          ("work := fn() L Q end", True),
                          ("defer then L Q end", True),
                          ("try L Q catch err print(err) end", True),
                          ("try L catch err Q end", False),
                          ("switch 1 case 1 then L Q end", True),
                          ("switch 1 case 1 then L else Q end", False)):
        body = block.replace("L", "score := missing").replace("Q", "print(score)")
        code = 'score := "outer"\nfn play()\n    ' + body + '\nend\nplay()\n'
        [issue] = replace(code, revision)
        revision += 1
        assert issue["code"] == "BL2002" and "missing" in issue["message"], issue
        use = choose(source_uri, code, 2, "print(sc", True)
        items = client.query("textDocument/completion", use)
        assert [i["detail"] for i in items if i["label"] == "score"] == ([] if hidden else ["string"]), code

    # The outer value remains visible inside the initializer of its namesake.
    code = ('score := "41"\nfn play()\n    score := convert(score, number)\n'
            '    print(score)\nend\nplay()\n')
    assert replace(code, revision) == []
    revision += 1
    for row, prefix, detail in ((2, "convert(", "string"), (3, "print(", "number")):
        for n in range(len("score") + 1):
            use = choose(source_uri, code, row, prefix + "score"[:n], True)
            items = client.query("textDocument/completion", use)
            assert [i["detail"] for i in items if i["label"] == "score"] == [detail], items

    # Two independent errors must leave valid locals and calls usable.
    for first, second, expected in (("print(unknown)", "print(other)", "BL2002"),
                                    ("print(4))", "print(1))", "BL1003"),
                                    ('print("unfinished', 'units : number = "bad"', "BL1002"),
                                    ("unused := typo", "print(4))", "BL1003")):
        lines = gameplay.splitlines()
        lines.insert(1, first)
        lines.insert(5, second)
        code = "\r\n".join(lines) + "\r\n"
        [issue] = replace(code, revision)
        revision += 1
        assert issue["code"] == expected, issue
        use = choose(source_uri, code, 6, "player")
        assert client.query("textDocument/hover", use)["contents"]["value"] == "player : totals"
        assert client.query("textDocument/definition", use)["range"]["start"] == position(code, 3, "player")
        arg = choose(source_uri, code, 6, "amount, ", True)
        assert client.query("textDocument/signatureHelp", arg)["activeParameter"] == 1
        before, after = code.split("player.amount")
        for n in range(len("amount") + 1):
            point = choose(source_uri, code, 6, "player." + "amount"[:n], True)
            offers = client.query("textDocument/completion", point)
            assert "amount" in {i["label"] for i in offers}
            for item in offers:
                check_edit(code, item, before + "player.", after, item["label"])
        client.query("textDocument/rename", dict(use, newName="actor"), error=-32602)

    # Reusing a local name in a different function cannot expose a hidden value.
    for bad, expected in (("player := missing", "BL2002"), ('player : number = "bad"', "BL2001"),
                          ("player :=", "BL1003"), ("player := 1)", "BL1003")):
        for count in (1, 2):
            prefix = "".join(f'fn bench{i}()\n    {bad}\nend\n' for i in range(count))
            code = gameplay.replace("fn play", prefix + "fn play").replace("\n", "\r\n")
            [issue] = replace(code, revision)
            revision += 1
            assert issue["code"] == expected, issue
            row = 4 + 3 * count
            use = choose(source_uri, code, row, "player")
            assert client.query("textDocument/hover", use)["contents"]["value"] == "player : totals"
            assert client.query("textDocument/definition", use)["range"]["start"] == position(code, row - 2, "player")
            arg = choose(source_uri, code, row, "amount, ", True)
            assert client.query("textDocument/signatureHelp", arg)["activeParameter"] == 1
            before, after = code.split("player.amount")
            for n in range(len("amount") + 1):
                point = choose(source_uri, code, row, "player." + "amount"[:n], True)
                offers = client.query("textDocument/completion", point)
                assert "amount" in {i["label"] for i in offers}
                for item in offers:
                    check_edit(code, item, before + "player.", after, item["label"])
            client.query("textDocument/rename", dict(use, newName="actor"), error=-32602)

    # A later local in a different block must resolve independently. Keep
    # the earlier diagnostic even when the damaged local is read or freed.
    for bad, expected in (("ship := 1)", "BL1003"), ("ship := missing", "BL2002")):
        for block, visible in (
                ("B\nif true then\nG\nQ\nend\nprint(ship.speed)", True),
                ("if true then\nB\ndefer free(ship)\nprint(ship.speed)\nelse\nG\nQ\nend", True),
                ("if true then\nB\nprint(ship)\nend\nG\nQ", True),
                ("B\nG\nQ", False),
                ("B\nif true then\nship := ship\nQ\nend", False),
                ("B\nif true then\nship := cargo(weight = ship.speed)\nQ\nend", False)):
            body = block.replace("B", bad).replace("G", "ship := cargo(weight = 3)")
            head = ('hull := dict { speed : int }\ncargo := dict { weight : int }\n'
                    'ship := hull(speed = 1)\nfn deliver()\n')
            template = head + body.replace("Q", 'print("🚢", ship.|)') + '\nend\n'
            before, after = template.replace("\n", "\r\n").split("|")
            for word in ("", "weight"):
                code = before + word + after
                [issue] = replace(code, revision)
                revision += 1
                assert issue["code"] == (expected if word else "BL1003"), (code, issue)
                for n in range(len(word) + 1):
                    use = choose(source_uri, code, before.count("\n"), '🚢", ship.' + word[:n], True)
                    items = client.query("textDocument/completion", use)
                    labels = {i["label"] for i in items}
                    assert "speed" not in labels and (("weight" in labels) if visible else not items), (code, items)
                    for item in items:
                        check_edit(code, item, before, after, item["label"])

    # A bare dot can obscure a second syntax error farther down the file.
    code = ('hull := dict { speed : int }\nfn run()\n    ship := hull(speed = 5)\n'
            '    print("🚢", ship.)\n    if true then\n        print(3))\n    end\nend\n')
    [issue] = replace(code, revision)
    revision += 1
    assert issue["code"] == "BL1003" and issue["range"]["start"]["line"] == 3
    at = choose(source_uri, code, 3, '🚢", ship.', True)
    items = client.query("textDocument/completion", at)
    assert "speed" in {i["label"] for i in items}
    before, after = code.split("ship.)")
    for item in items:
        check_edit(code, item, before + "ship.", ")" + after, item["label"])

    # Test every prefix, including a missing final argument and a complete
    # name. Recovery must not substitute the outer string for a broken local.
    call = 'print("🧊", |)'
    for body, expected in (
            ("ship := missing\n    " + call, []),
            ('ship : int = "bad"\n    ' + call, []),
            ("ship := 1)\n    " + call, []),
            ("if true then\n        print(3))\n        ship := missing\n        " + call + "\n    end", []),
            ("if true then\n        ship := missing\n        for n in 1..3 then " + call + " end\n    end", []),
            ("if true then\n        ship := missing\n    else\n        " + call + "\n    end", ["string"]),
            ("if true then\n        ship := missing\n    end\n    " + call, ["string"]),
            ("ship := convert(|, number)", ["string"]),
            ('ship := join("🧊",\n        |, "aft")', ["string"]),
            ("print(missing)\n    ship := convert(ship, number)\n    " + call, ["number"])):
        template = ('ship := "outer"\nfn join(a : string, b : string, c : string) -> int\n    return 1\nend\n'
                    'fn play()\n    ' + body + '\nend\n')
        for suffix in ("", "fn later()\n    ship := 1\nend\n"):
            before, after = (template + suffix).replace("\n", "\r\n").split("|")
            for n in range(len("ship") + 1):
                prefix = "ship"[:n]
                code = before + prefix + after
                issues = replace(code, revision)
                revision += 1
                if not expected:
                    assert issues, code
                at = choose(source_uri, code, before.count("\n"), before.split("\n")[-1] + prefix, True)
                items = client.query("textDocument/completion", at)
                assert [i["detail"] for i in items if i["label"] == "ship"] == expected, (code, items)
                for item in items:
                    check_edit(code, item, before, after, item["label"])

    # An inner block ending does not end the local's lifetime.
    for broken in ("score := missing", "score := 1)"):
        code = f'score := "old"\nfn play()\n    {broken}\n    if true then print(1) end\n    print(score)\nend\n'
        assert replace(code, revision)
        revision += 1
        use = choose(source_uri, code, 4, "print(sc", True)
        assert client.query("textDocument/hover", use) is None
        assert client.query("textDocument/definition", use) is None
        assert "score" not in {i["label"] for i in client.query("textDocument/completion", use)}

    # The receiver can also be a skipped declaration. Do not infer its
    # fields from the global, even after a complete child block.
    for nested in ("", "if true then print(1) end", "for n in 1..2 then print(n) end",
                   "work := fn() print(3) end", "try print(1) catch err print(err) end"):
        for inside in (True, False):
            block = '    if true then\n        ship := 1)\n        ' + nested + '\n'
            call = '    print("🚢", ship.|)\n'
            body = block + (call + '    end\n' if inside else '    end\n' + call)
            template = ('hull := dict { speed : int }\nship := hull(speed = 5)\nfn run()\n' + body + 'end\n')
            before, after = template.split("|")
            for n in range(6):
                suffix = "speed"[:n]
                code = before + suffix + after
                assert replace(code, revision)[0]["code"] == "BL1003"
                revision += 1
                at = choose(source_uri, code, before.count("\n"), '🚢", ship.' + suffix, True)
                items = client.query("textDocument/completion", at)
                assert ("speed" in {i["label"] for i in items}) != inside, (code, items)
                for item in items:
                    check_edit(code, item, before, after, item["label"])

    # A failed inner declaration must also hide an outer local, including its members.
    for line in ("ship := missing", "print(missing) ship := 1", "ship : int = missing",
                 "ship := cargo(weight = missing)", "ship := cargo(weight = ship.speed)"):
        code = ('hull := dict { speed : int }\ncargo := dict { weight : int }\n'
                'fn run()\n    ship := hull(speed = 1)\n    if true then\n        ' + line +
                '\n        print("🚤", ship.weight)\n    end\n    print(ship.speed)\nend\n')
        good = "ship.speed" in line
        assert bool(replace(code, revision)) != good
        revision += 1
        for row, prefix, field, detail in ((6, '🚤", ', "weight", "cargo" if good else "number" if line.endswith(":= 1") else None),
                                           (8, "print(", "speed", "hull")):
            before, after = code.split(prefix + "ship." + field)
            for word, left, right, names, want in (
                    ("ship", before + prefix, "." + field + after, {"ship"}, {"ship"} if detail else set()),
                    (field, before + prefix + "ship.", after, {"weight", "speed"}, {field} if detail in ("cargo", "hull") else set())):
                for n in range(len(word) + 1):
                    use = choose(source_uri, code, row, left.splitlines()[-1] + word[:n], True)
                    items = client.query("textDocument/completion", use)
                    assert {x["label"] for x in items} & names == want, (line, row, word, n, items)
                    for item in items:
                        if item["label"] == "ship":
                            assert item["detail"] == detail
                        check_edit(code, item, left, right, item["label"])

    # An earlier failure can prevent the analyzer from reaching a loop,
    # handler or closure. The range expression still uses the outer ship.
    for block in ("for ship in 0..ship.speed then Q end", "for ship in [1] then Q end",
                  "for ship, item in [1] then Q end", "for item, ship in [1] then Q end",
                  "try print(0) catch ship Q end", "work := fn(ship : int) Q end"):
        code = ('hull := dict { speed : int }\nfn run()\n    ship := hull(speed = 1)\n'
                '    print(missing) local := 0\n    ' + block.replace("Q", 'print("⚓", ship.speed)') +
                '\n    print(ship.speed)\nend\n')
        [issue] = replace(code, revision)
        revision += 1
        assert issue["code"] == "BL2002", issue
        for prefix, hidden in (('⚓", sh', "ship"), ('⚓", ship.', "speed")):
            at = choose(source_uri, code, 4, prefix, True)
            items = client.query("textDocument/completion", at)
            assert all(i["label"] != hidden or (hidden == "ship" and i["detail"] != "hull") for i in items), (block, items)
        for row, prefix in [(5, "print(")] + ([(4, "0..")] if ".." in block else []):
            value = choose(source_uri, code, row, prefix + "sh", True)
            names = client.query("textDocument/completion", value)
            assert [i["detail"] for i in names if i["label"] == "ship"] == ["hull"], block
            at = choose(source_uri, code, row, prefix + "ship.", True)
            assert "speed" in {item["label"] for item in client.query("textDocument/completion", at)}, block

    # Local names shadow globals even if analysis stopped before their declaration.
    for bad in ("", "print(a)\n", "print(a)\nprint(b)\n", "print(1))\nprint(b)\n"):
        code = ('impulse := "old"\nfn run()\n' + bad +
                'impulse := 1\nprint("🚀", imp\nprint(2)\nend\n')
        assert replace(code, revision)
        revision += 1
        before, after = code.split('🚀", imp')
        row = code.splitlines().index('print("🚀", imp')
        for n in range(4):
            use = choose(source_uri, code, row, '🚀", ' + "imp"[:n], True)
            items = client.query("textDocument/completion", use)
            assert [x["detail"] for x in items if x["label"] == "impulse"] == ["number"], items
            for item in items:
                check_edit(code, item, before + '🚀", ', after, item["label"])

    assert replace(gameplay, revision) == []

    client.send("textDocument/didClose", {"textDocument": document(source_uri)})
    assert client.diagnostics(source_uri) == []
    assert client.query("shutdown") is None
    client.send("exit")
    assert client.proc.wait(timeout=8) == 0
    assert not client.proc.stderr.read()

def blit_run(root, name, source, *options):
    (root / name).write_text(source, encoding="utf-8")
    return subprocess.run([BLIT, *options, name], cwd=root, capture_output=True,
                          encoding="utf-8", timeout=8)


with tempfile.TemporaryDirectory(prefix="blit asset paths ζ ") as temporary, Client() as client:
    root = Path(temporary).resolve()
    assets = root / "Asset Files"
    nested = assets / "Sprites 🐟"
    nested.mkdir(parents=True)
    image_path = nested / "Icon ζ.PNG"
    image_path.touch()
    (nested / "Icon ζ.wav").touch()
    (nested / "atlas {day}.webp").touch()
    (nested / "Indexed.bin").touch()
    (nested / "Pier (3), east.png").touch()
    (root / "Source.bl").write_text('print("scene")\n', encoding="utf-8")

    uri = (root / "main.bl").as_uri()
    suggest_command = "test.triggerSuggestions"
    capabilities = client.query("initialize", {"rootUri": root.as_uri(), "initializationOptions": {
        "assetPathCompletionCommand": suggest_command}})["capabilities"]
    assert {'"', "/", ",", "="} <= set(capabilities["completionProvider"]["triggerCharacters"])
    client.send("initialized")
    imports = ("import font as face\nimport image as img\nimport fs\nimport system\nimport scene\n"
               "import resource\nimport xpack\n")
    version = 1
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "blit", "version": version, "text": imports}})
    assert client.diagnostics(uri, version) == []

    def edit(line):
        global version
        version += 1
        source = imports + line + "\n"
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                               "contentChanges": [{"text": source}]})
        return source, client.diagnostics(uri, version)

    def complete_line(line, after):
        source, _ = edit(line)
        return client.query("textDocument/completion", choose(uri, source, 7, after, True))

    orders = {
        "ASCII": "".join(map(chr, range(32, 127))),
        "UPPERCASE": "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
        "LOWERCASE": "abcdefghijklmnopqrstuvwxyz",
        "DIGITS": "0123456789",
        "ALPHANUMERIC": " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789",
    }
    orders["RAYLIB"] = orders["ASCII"]
    for line, after in (('face.create("sheet.png", ', ", "), ('face.from_image(chars = ', " = "),
                        ('face.create(spacing = 0, "sheet.png", ', '"sheet.png", ')):
        choices = {item["label"]: item for item in complete_line(line, after) if ".charset." in item["label"]}
        assert set(choices) == {"face.charset." + name for name in orders}, choices
        for name, glyphs in orders.items():
            qualified = "face.charset." + name
            item = choices[qualified]
            assert item["textEdit"]["newText"] == qualified and item["detail"], item
            assert "[{}]".format(glyphs) in item["documentation"]["value"], item
            assert f"{len(glyphs)} glyph cells" in item["documentation"]["value"], item
    [item] = complete_line('face.create("sheet.png", chars = "DIG")', '"DIG')
    assert item["textEdit"]["newText"] == "face.charset.DIGITS" and item["textEdit"]["range"]["end"] == position(
        imports + 'face.create("sheet.png", chars = "DIG")', 7, '"DIG"', True), item
    choices = complete_line("print(face.charset.DI", ".DI")
    assert [item["label"] for item in choices] == ["DIGITS"], choices
    source, diagnostics = edit('face.create("sheet.png", chars = face.charset.ASCII)')
    assert not diagnostics, diagnostics
    info = client.query("textDocument/hover", choose(uri, source, 7, "ASCII"))
    assert "ASCII : string" in info["contents"]["value"] and "95 glyph cells" in info["contents"]["value"], info
    signature = client.query("textDocument/signatureHelp", choose(uri, source, 7, "chars = ", True))
    [overload] = signature["signatures"]
    assert signature["activeParameter"] == 1 and "chars : string" in overload["label"], signature
    assert "space_width" not in overload["label"] and "custom string" in overload["parameters"][1]["documentation"], signature
    _, [diagnostic] = edit('face.create("sheet.png", "0", space_width = 8)')
    assert "unknown argument 'space_width'" in diagnostic["message"], diagnostic

    for before, token, after, expected in (
        ('face.create("sheet.png", chars = ', '"DIGITS"', ')', 'face.charset.DIGITS'),
        ('face.create("sheet.png", chars = ', '"DIGITS', '', 'face.charset.DIGITS'),
        ('print(face.create("sheet.png", chars = ', '"DIGITS', '), "message")', 'face.charset.DIGITS'),
        ('face.create("sheet.png", chars = ', 'face.charset.DIGITS', ')', 'face.charset.DIGITS'),
        ('print(face.charset.', 'DIGITS', ')', 'DIGITS'),
        ('img.load("Asset Files/Sprites 🐟/', 'Icon ζ.PNG', '")', 'Icon ζ.PNG'),
        ('img.load("Asset Files/Sprites 🐟/', r'atlas \{day\}.webp', '")', 'atlas {day}.webp'),
        ('resource.preload(sounds = ["a.wav", "Asset Files/Sprites 🐟/', 'Icon ζ.wav', '"])', 'Icon ζ.wav'),
        ('scene.add("/', 'Source.bl', '")', 'Source.bl'),
        ('scene.add("/', 'Source.bl', ', layer = 2)', 'Source.bl'),
        ('scene.add("/', 'Source.bl', '  , layer = 2)', 'Source.bl'),
        ('img.load("Asset Files/Sprites 🐟/', 'Icon ζ.PNG', '\t)', 'Icon ζ.PNG'),
        ('img.load("Asset Files/Sprites 🐟/', 'Pier (3), east.png', ' ) // keep', 'Pier (3), east.png'),
        ('img.load("Asset Files/Sprites 🐟/', 'Pier (3), east.png', '")', 'Pier (3), east.png'),
        ('face.create("Asset Files/Sprites 🐟/', 'Icon ζ.PNG', ' , chars = "AB")', 'Icon ζ.PNG'),
        ('resource.preload(images = ["Asset Files/Sprites 🐟/', 'Icon ζ.PNG', ', "next.png"])', 'Icon ζ.PNG'),
        ('resource.preload(images = ["Asset Files/Sprites 🐟/', 'Icon ζ.PNG', ' \t])', 'Icon ζ.PNG'),
        ('resource.preload(images = ["Asset Files/Sprites 🐟/', 'Icon ζ.PNG', '])', 'Icon ζ.PNG'),
    ):
        line = before + token + after
        for cursor in range(int(token.startswith('"')), len(token) + 1 - int(token.endswith('"'))):
            items = complete_line(line, before + token[:cursor])
            # An unfinished escape sequence is not a completion point.
            if cursor and token[cursor - 1] == "\\":
                assert not items, (line, cursor, items)
                continue
            assert expected in {x["label"] for x in items}, (line, cursor, items)
            for item in items:
                label = item["label"]
                if expected.startswith("face.") and not label.startswith("face.charset."):
                    # Ordinary symbols in a qualified expression replace only their current segment.
                    start = token.rfind(".", 0, cursor) + 1
                    end = token.find(".", cursor)
                    check_edit(imports + line + "\n", item, imports + before + token[:start],
                               (token[end:] if end >= 0 else "") + after + "\n", label)
                else:
                    insertion = label.replace("{", r"\{").replace("}", r"\}")
                    if item["kind"] == 19: insertion += "/"
                    check_edit(imports + line + "\n", item, imports + before, after + "\n", insertion)

    items = complete_line('face.create("sheet.png", chars = "DIGITS{name}")', '"DI')
    assert not any(".charset." in item["label"] for item in items), items
    before, after = 'face.create("sheet.png", chars = ', '.length())'
    line = before + 'face.charset.DIGITS' + after
    items = complete_line(line, "face.charset.DI")
    item = next(item for item in items if item["label"] == "face.charset.DIGITS")
    check_edit(imports + line + "\n", item, imports + before, after + "\n", item["label"])

    [folder] = complete_line('img.load("Asset', '"Asset')
    assert folder["kind"] == 19 and folder["textEdit"]["newText"] == "Asset Files/", folder
    assert folder["command"]["command"] == suggest_command, folder
    for separator in ("/", r"\\"):
        line = f'img.load("Asset{separator}Sprites 🐟{separator}Icon ζ.PNG")'
        [folder] = complete_line(line, '"Asset')
        edit_range = folder["textEdit"]["range"]
        assert edit_range == {"start": position(imports + line, 7, "Asset"),
                              "end": position(imports + line, 7, f"Asset{separator}", True)}, folder
        assert folder["textEdit"]["newText"] == f"Asset Files{separator}", folder
        assert folder["command"]["command"] == suggest_command, folder
        # The next completion starts inside the accepted folder, ahead of the unchanged suffix.
        start, end = (edit_range[key]["character"] for key in ("start", "end"))
        edited = line[:start] + folder["textEdit"]["newText"] + line[end:]
        [child] = complete_line(edited, f"Asset Files{separator}")
        assert child["label"] == "Sprites 🐟" and child["command"]["command"] == suggest_command, child
    for path in ("Asset Files/Sprites 🐟/", r"Asset Files\\Sprites 🐟\\"):
        choices = {item["label"]: item for item in complete_line(f'img.load(path = "{path}', path)}
        assert set(choices) == {"Icon ζ.PNG", "Pier (3), east.png", "atlas {day}.webp"}, choices
        assert choices["atlas {day}.webp"]["textEdit"]["newText"] == r"atlas \{day\}.webp", choices
        assert all("command" not in item for item in choices.values()), choices
    assert complete_line('img.load("Asset Files/Sprites 🐟/icon', "/icon") == []
    choices = complete_line('img.save(nil, path = "Asset Files/Sprites 🐟/I', "/I")
    assert [item["label"] for item in choices] == ["Icon ζ.PNG"], choices
    choices = complete_line('fs.copy("from", to = "Asset Files/Sprites 🐟/I', "/I")
    assert {item["label"] for item in choices} == {"Icon ζ.PNG", "Icon ζ.wav", "Indexed.bin"}, choices
    choices = complete_line('resource.preload(sounds = ["first.wav", "Asset Files/Sprites 🐟/I', "/I")
    assert [item["label"] for item in choices] == ["Icon ζ.wav"], choices
    choices = complete_line('scene.add("/So', "/So")
    assert [item["label"] for item in choices] == ["Source.bl"], choices
    source, diagnostics = edit('img.load("Asset Files/Sprites 🐟/Icon ζ.PNG")')
    assert not diagnostics, diagnostics
    destination = client.query("textDocument/definition", choose(uri, source, 7, "Icon"))
    assert destination["uri"] == image_path.as_uri(), destination
    source, diagnostics = edit('resource.preload(images = ["Asset Files/Sprites 🐟/Icon ζ.PNG"])')
    assert not diagnostics, diagnostics
    destination = client.query("textDocument/definition", choose(uri, source, 7, "Icon"))
    assert destination["uri"] == image_path.as_uri(), destination
    (nested / "Live.bmp").touch()
    choices = complete_line('img.load("Asset Files/Sprites 🐟/Li', "/Li")
    assert [item["label"] for item in choices] == ["Live.bmp"], choices
    (nested / "Live.bmp").unlink()
    assert complete_line('img.load("Asset Files/Sprites 🐟/Li', "/Li") == []

    for value in ('img.load("mounted/sprites.png")', 'xpack.mount("future.xpack")',
                  'img.load("{type(0)}.png")', 'fs.exists("generated.bin")'):
        _, diagnostics = edit(value)
        assert not diagnostics, (value, diagnostics)

    source, [diagnostic] = edit('system.open_folder("Absent directory")')
    assert diagnostic["code"] == "BL3101" and diagnostic["severity"] == 2, diagnostic
    source, diagnostics = edit('system.open_folder("Asset Files")')
    assert not diagnostics, diagnostics
    destination = client.query("textDocument/definition", choose(uri, source, 7, "Asset Files"))
    assert destination["uri"] == assets.as_uri(), destination

    with Client() as plain_client:
        plain_client.query("initialize", {"rootUri": root.as_uri()})
        plain_client.send("initialized")
        source = imports + 'img.load("Asset")\n'
        plain_client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "blit", "version": 1, "text": source}})
        [folder] = plain_client.query("textDocument/completion", choose(uri, source, 7, '"Asset', True))
        assert folder["textEdit"]["newText"] == "Asset Files/" and "command" not in folder, folder


with tempfile.TemporaryDirectory(prefix="blit member discovery ") as temporary, Client() as client:
    root = Path(temporary).resolve()
    missing_key = root / "missing_key.bl"
    missing_key.write_text("""positions : dict[int, vec2] = {}
fn fallback() -> vec2
    position := positions[7]
    if position == nil then return vec2(1, 2) end
    return position
end
assert(fallback() == vec2(1, 2))
free(positions)
""", encoding="utf-8")
    replay = subprocess.run([BLIT, missing_key], cwd=root, capture_output=True, timeout=8)
    assert replay.returncode == 0 and not replay.stderr, replay
    members = root / "actors.bl"
    member_source = """export entity := dict { target : vec2 }
export actor := dict { using entity, bounds : rect }
export (unit : actor) fn route(destination : vec2) -> vec2
    return unit.target.move_toward(destination, 1)
end
(unit : actor) fn secret() -> void end
"""
    members.write_text(member_source, encoding="utf-8")
    uri = (root / "main.bl").as_uri()
    setup = """import actors
current := actors.actor()
global_target : vec2 = vec2(0, 0)
positions : array[vec2] = [vec2(0, 0)]
by_id : dict[int, vec2] = {0 := vec2(0, 0)}
dynamic : any = current
fn destination() -> vec2 return current.target end
"""
    client.query("initialize", {"rootUri": root.as_uri(), "capabilities": {},
                                "initializationOptions": {"builtinDocuments": True}})
    client.send("initialized")
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "blit", "version": 1, "text": setup}})
    assert client.diagnostics(uri, 1) == []

    def member_choices(expression, version):
        source = setup + expression
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                               "contentChanges": [{"text": source}]})
        items = client.query("textDocument/completion", choose(uri, source, 7, expression, True))
        return {item["label"]: item for item in items}

    for version, expression in enumerate(("global_target.", "current.target.", 'current["target"].',
                                          "positions[0].", "by_id[0].", "destination().",
                                          "current.bounds.position.", "current.route(vec2(0, 0))."), 2):
        choices = member_choices(expression, version)
        assert {"x", "y", "move_toward", "dot", "abs", "floor", "ceil", "round", "trunc",
                "perpendicular"} <= choices.keys(), (expression, choices)
        assert choices["round"]["detail"] == "fn round(digits : number = optional) -> vec2"
        assert choices["move_toward"]["detail"] == "fn move_toward(target : vec2, delta : float) -> vec2"
        assert choices["dot"]["detail"] == "fn dot(other : vec2) -> number"

    choices = member_choices("current.", 10)
    assert {"route", "target", "bounds"} <= choices.keys() and "secret" not in choices, choices
    assert choices["route"]["detail"] == "fn route(destination : vec2) -> vec2"
    assert choices["route"]["detail"] == "fn route(destination : vec2) -> vec2"
    assert not {"route", "target", "move_toward"} & member_choices("dynamic.", 11).keys()
    choices = member_choices("vec2.", 12)
    assert {"length", "dot", "move_toward", "reflect"} <= choices.keys() and "x" not in choices, choices
    assert choices["dot"]["detail"] == "fn dot(vector : vec2, other : vec2) -> number"
    assert {"UP", "DOWN", "LEFT", "RIGHT", "ZERO", "ONE", "abs", "floor", "ceil", "round", "trunc",
            "perpendicular"} <= choices.keys(), choices
    assert choices["UP"]["kind"] == 21 and "vec2(0, -1)" in choices["UP"]["documentation"]["value"]
    assert choices["round"]["detail"] == "fn round(vector : vec2, digits : number = optional) -> vec2"
    choices = member_choices("rect.", 13)
    assert {"center", "contains", "intersection", "grow", "EMPTY"} <= choices.keys() and "position" not in choices, choices
    choices = member_choices("color.", 14)
    assert {"from_hsv", "to_hsv", "lighten", "darken", "lerp", "invert", "with_alpha",
            "WHITE", "BLACK", "TRANSPARENT", "RED", "GREEN", "BLUE", "YELLOW", "CYAN", "MAGENTA",
            "GRAY"} <= choices.keys() and "a" not in choices, choices

    source = setup + "print(current.target.dot(global_target), color.from_hsv(120, 1, 1), rect.center(current.bounds))\n"
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 15},
                                           "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 15) == []
    dot = client.query("textDocument/hover", choose(uri, source, 7, "dot"))
    assert dot["contents"]["value"] == "fn dot(other : vec2) -> number", dot
    dot = client.query("textDocument/signatureHelp", choose(uri, source, 7, "dot(", True))
    assert dot["signatures"][0]["parameters"] == [{"label": "other"}], dot
    hsv = client.query("textDocument/signatureHelp", choose(uri, source, 7, "from_hsv(", True))
    assert hsv["signatures"][0]["parameters"][0] == {"label": "hue"}, hsv
    center = client.query("textDocument/signatureHelp", choose(uri, source, 7, "center(", True))
    assert center["signatures"][0]["parameters"] == [{"label": "bounds"}], center
    definition = client.query("textDocument/definition", choose(uri, source, 2, "vec2"))
    assert definition["uri"] == "blit-builtin:///vec2.md", definition
    reference = client.query("blit/builtinReference", {"type": "vec2"})
    assert "# vec2" in reference and "fn dot(other : vec2) -> number" in reference, reference
    assert "fn move_toward(target : vec2, delta : float) -> vec2" in reference, reference

    unfinished = setup + "current.target.move_toward("
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 16},
                                           "contentChanges": [{"text": unfinished}]})
    hint = client.query("textDocument/signatureHelp", choose(uri, unfinished, 7, "move_toward(", True))
    assert hint and hint["signatures"][0]["parameters"] == [{"label": "target"}, {"label": "delta"}], hint

    member_uri = members.as_uri()
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": member_uri, "languageId": "blit", "version": 1, "text": member_source}})
    assert client.diagnostics(member_uri, 1) == []
    caller = setup + "print(current.route(global_target))\n"
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 17},
                                           "contentChanges": [{"text": caller}]})
    assert client.diagnostics(uri, 17) == []
    call = choose(uri, caller, 7, "route")
    declaration = choose(member_uri, member_source, 2, "route")
    definition = client.query("textDocument/definition", call)
    assert definition["uri"] == member_uri and definition["range"]["start"] == declaration["position"], definition
    hover = client.query("textDocument/hover", call)
    assert hover["contents"]["value"] == "fn route(destination : vec2) -> vec2", hover
    hover = client.query("textDocument/hover", declaration)
    assert hover["contents"]["value"] == "export (unit : actor) fn route(destination : vec2) -> vec2", hover
    receiver_type = choose(member_uri, member_source, 2, "actor")
    definition = client.query("textDocument/definition", receiver_type)
    assert definition["uri"] == member_uri and definition["range"]["start"]["line"] == 1, definition
    edits = client.query("textDocument/rename", dict(call, newName="navigate"))["changes"]
    assert set(edits) == {uri, member_uri}, edits
    for file, location in ((uri, call), (member_uri, declaration)):
        [edit] = edits[file]
        assert edit["range"]["start"] == location["position"] and edit["newText"] == "navigate", edit

    choices = member_choices("current.bounds.", 18)
    assert {"left", "right", "top", "bottom", "position", "size", "grow"} <= choices.keys(), choices
    choices = member_choices("color(128).", 19)
    assert {"invert", "with_alpha", "lighten", "r", "a"} <= choices.keys(), choices
    assert choices["with_alpha"]["detail"] == "fn with_alpha(alpha : byte) -> color", choices

    values = setup + "print(vec2.UP, current.bounds.right, current.target.round(2), color.WHITE.with_alpha(128))"
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 20},
                                           "contentChanges": [{"text": values}]})
    assert client.diagnostics(uri, 20) == []
    for token, detail in (("UP", "UP : vec2\nvec2(0, -1)"), ("right", "right : number\nRead-only."),
                          ("round", "fn round(digits : number = optional) -> vec2"),
                          ("with_alpha", "fn with_alpha(alpha : byte) -> color")):
        hover = client.query("textDocument/hover", choose(uri, values, 7, token))
        assert hover["contents"]["value"] == detail, hover
    assert "`vec2.UP = vec2(0, -1)`" in client.query("blit/builtinReference", {"type": "vec2"})
    rectangle_reference = client.query("blit/builtinReference", {"type": "rect"})
    scalar_constructor = "fn rect(x : number, y : number, width : number, height : number) -> rect"
    vector_constructor = "fn rect(position : vec2, size : vec2) -> rect"
    assert scalar_constructor in rectangle_reference and vector_constructor in rectangle_reference
    assert "`right : number` (read-only)" in rectangle_reference

    (root / "badge.svg").write_text('<svg viewBox="0 0 2 2"/>', encoding="utf-8")
    graphics = """import animation
import camera
import draw
import image
import tilemap
picture := image.load("badge.svg")
part := image.slice(picture, rect(vec2.ZERO, vec2.ONE))
draw.blit(part, rect(1, 2, 3, 4))
map := tilemap.create(3, 3, 8, 8)
cell := vec2(1, 1)
tilemap.set(map, cell, 0, layer = "Ground")
tilemap.set_layer(map, "Ground", tint = color.GRAY)
camera.set_bounds(camera.create(), size = vec2(96, 80), bounds = rect(0, 0, 480, 320))
camera.follow(camera.create(), deadzone = vec2(40, 30), position = vec2.ZERO)
"""
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 21},
                                           "contentChanges": [{"text": graphics}]})
    assert client.diagnostics(uri, 21) == []
    hint = client.query("textDocument/signatureHelp", choose(uri, graphics, 6, "rect"))
    assert [item["label"] for item in hint["signatures"][1]["parameters"]] == ["image", "bounds"], hint
    hint = client.query("textDocument/signatureHelp", choose(uri, graphics, 6, "vec2.ONE"))
    assert [item["label"] for item in hint["signatures"]] == [scalar_constructor, vector_constructor], hint
    assert hint["activeSignature"] == 1 and hint["activeParameter"] == 1, hint
    hint = client.query("textDocument/signatureHelp", choose(uri, graphics, 7, "3, 4"))
    assert hint["activeSignature"] == 0 and hint["activeParameter"] == 2, hint
    hint = client.query("textDocument/signatureHelp", choose(uri, graphics, 10, "layer = ", True))
    assert hint["activeSignature"] == 1 and hint["activeParameter"] == 3, hint
    hover = client.query("textDocument/hover", choose(uri, graphics, 7, "blit("))
    assert "image or canvas or animator" in hover["contents"]["value"] and "vec2 or rect" in hover["contents"]["value"], hover
    hint = client.query("textDocument/signatureHelp", choose(uri, graphics, 11, "tint = ", True))
    assert hint["activeParameter"] == 5, hint
    assets = client.query("textDocument/completion", choose(uri, graphics, 5, '"bad', True))
    assert any(item["label"] == "badge.svg" for item in assets), assets

    hint = client.query("textDocument/signatureHelp", choose(uri, graphics, 12, "size = ", True))
    assert hint["activeParameter"] == 2, hint
    assert [p["label"] for p in hint["signatures"][0]["parameters"]] == ["camera", "bounds", "size"], hint
    hint = client.query("textDocument/signatureHelp", choose(uri, graphics, 13, "deadzone = ", True))
    assert hint["activeParameter"] == 2, hint
    assert [p["label"] for p in hint["signatures"][0]["parameters"]] == ["camera", "position", "deadzone"], hint
    unfinished = graphics + "camera."
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 22},
                                           "contentChanges": [{"text": unfinished}]})
    items = client.query("textDocument/completion", choose(uri, unfinished, 14, "camera.", True))
    assert {"bounds", "visible_bounds"} <= {item["label"] for item in items}, items

    client.query("shutdown")
    client.send("exit")
    assert client.proc.wait(timeout=8) == 0

    installed_reference = (BINARY.parent.parent / "share/blit/reference/language.md").resolve()
    if installed_reference.is_file():
        with Client() as installed:
            installed.query("initialize", {"rootUri": root.as_uri(), "capabilities": {}})
            installed.send("initialized")
            installed.send("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "blit", "version": 1, "text": source}})
            assert installed.diagnostics(uri, 1) == []
            definition = installed.query("textDocument/definition", choose(uri, source, 2, "vec2"))
            assert definition and definition["uri"] == installed_reference.as_uri(), definition
            installed.query("shutdown")
            installed.send("exit")
            assert installed.proc.wait(timeout=8) == 0


with tempfile.TemporaryDirectory(prefix="blit module region ") as temporary, Client() as client:
    root = Path(temporary).resolve()
    settings = (Path(__file__).parent / "editors/fixtures/window_settings.bl").read_text(encoding="utf-8")
    uri = (root / "window_settings.bl").as_uri()
    consumer = 'import "window_settings" as settings\nprint(settings.viewport_w)\n'
    consumer_uri = (root / "consumer.bl").as_uri()
    unindented = "\n".join(line.lstrip() for line in settings.split("\n"))

    client.query("initialize", {"rootUri": root.as_uri(), "capabilities": {}})
    client.send("initialized")
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "blit", "version": 1, "text": unindented}})
    assert client.diagnostics(uri, 1) == []
    formatted = client.query("textDocument/formatting", {
        "textDocument": document(uri), "options": {"tabSize": 4, "insertSpaces": True}})
    assert formatted[0]["newText"] == settings, formatted

    client.send("textDocument/didOpen", {"textDocument": {
        "uri": consumer_uri, "languageId": "blit", "version": 1, "text": consumer}})
    assert client.diagnostics(consumer_uri, 1) == []
    definition = client.query("textDocument/definition", choose(consumer_uri, consumer, 1, "viewport_w"))
    declaration = "export const viewport_w := 320\n"
    line = unindented[:unindented.index(declaration)].count("\n")
    target = position(unindented, line, "viewport_w")
    assert definition["uri"] == uri and definition["range"]["start"] == target, definition

    duplicated = unindented.replace(declaration, declaration * 2, 1)
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2},
                                         "contentChanges": [{"text": duplicated}]})
    [diagnostic] = client.diagnostics(uri, 2)
    assert diagnostic["code"] == "BL2002", diagnostic
    assert "duplicate declaration of 'viewport_w'" in diagnostic["message"], diagnostic
    assert diagnostic["range"]["start"] == position(duplicated, line + 1, "viewport_w"), diagnostic

    client.query("shutdown")
    client.send("exit")
    assert client.proc.wait(timeout=8) == 0


with tempfile.TemporaryDirectory(prefix="blit region completion ") as temporary, Client() as client:
    root = Path(temporary).resolve()
    (root / "library.bl").write_text(
        "export fn score(points : int, bonus : int = 2) -> int return points + bonus end\n",
        encoding="utf-8")
    uri = (root / "main.bl").as_uri()
    prelude = '''import "library" as api
region "Gameplay" then
Player := dict { health := 100 }
(self : Player) fn heal(amount : int, limit : int = 100, enabled : bool = true) -> int
    self.health += amount
    return self.health
end
fn count_steps(steps : int, stride : int = 1) -> int
    return steps * stride
end
fn test()
    player := Player()
'''
    suffix = "\n    free(player)\nend\nendregion\n"
    capabilities = {"textDocument": {"completion": {"completionItem": {"snippetSupport": True}}}}
    client.query("initialize", {"rootUri": root.as_uri(), "capabilities": capabilities})
    client.send("initialized")
    current = prelude + "    api.sc" + suffix
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "blit", "version": 1, "text": current}})

    def item(source, prefix, name):
        request = choose(uri, source, prelude.count("\n"), prefix, True)
        items = client.query("textDocument/completion", request)
        return next(completion for completion in items if completion["label"] == name)

    bare = item(current, "api.sc", "score")
    assert bare["textEdit"]["newText"] == "score" and "insertTextFormat" not in bare, bare
    client.send("workspace/didChangeConfiguration", {
        "settings": {"blit": {"completion": {"functionArguments": True}}}})
    for version, (line, typed, name, inserted, snippet) in enumerate((
        ("api.sc", "api.sc", "score", "score(${1:points})$0", True),
        ("player.he", "player.he", "heal", "heal(${1:amount})$0", True),
        ("count_st", "count_st", "count_steps", "count_steps(${1:steps})$0", True),
        ("asser", "asser", "assert", "assert(${1:condition})$0", True),
        ("api.sc(3, bonus = 4)", "api.sc", "score", "score", False),
    ), 2):
        current = prelude + "    " + line + suffix
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                               "contentChanges": [{"text": current}]})
        completion = item(current, typed, name)
        assert completion["textEdit"]["newText"] == inserted, completion
        assert (completion.get("insertTextFormat") == 2) == snippet, completion

    for version, (line, typed, name, before, after, inserted) in enumerate((
        ("api.score(3, bo)", "bo", "bonus =", "api.score(3, ", ")", "bonus = "),
        ("api.score(3, bonus = 4)", "bo", "bonus =", "api.score(3, ", " = 4)", "bonus"),
        ("player.heal(2, li", "li", "limit =", "player.heal(2, ", "", "limit = "),
        ("count_steps(stride = 2, st)", "st", "steps =", "count_steps(stride = 2, ", ")", "steps = "),
        ("assert(true, me)", "me", "message =", "assert(true, ", ")", "message = "),
    ), version + 1):
        current = prelude + "    " + line + suffix
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                               "contentChanges": [{"text": current}]})
        completion = item(current, before + typed, name)
        check_edit(current, completion, prelude + "    " + before, after + suffix, inserted)

    for line, typed, labels, active in (
        ("count_steps(steps = 1, stride = 3)", "count_steps(st", {"steps ="}, 0),
        ("count_steps(st, steps = 3)", "count_steps(st", {"stride ="}, 1),
        ("count_steps(st, 3)", "count_steps(st", set(), 0),
        ("count_steps(st, api.score(3))", "count_steps(st", set(), 0),
        ("count_steps(st, stride = count_steps(steps = 3))", "count_steps(st", {"steps ="}, 0),
        ("count_steps(st)\n    count_steps(steps = 1)", "count_steps(st", {"steps =", "stride ="}, 0),
        ("count_steps(st\n    value := count_steps(steps = 1)", "count_steps(st", {"steps =", "stride ="}, 0),
    ):
        version += 1
        current = prelude + "    " + line + suffix
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                               "contentChanges": [{"text": current}]})
        request = choose(uri, current, prelude.count("\n"), typed, True)
        items = client.query("textDocument/completion", request)
        assert {entry["label"] for entry in items if entry["label"].endswith(" =")} == labels, (line, items)
        for entry in items:
            if entry["label"] in labels:
                after = current[len(prelude + "    " + typed):].removeprefix("eps")
                insertion = entry["label"][:-2] if after.startswith(" =") else entry["label"] + " "
                check_edit(current, entry, prelude + "    count_steps(", after, insertion)
        hint = client.query("textDocument/signatureHelp", request)
        assert hint["activeParameter"] == active, (line, hint)

    for before, typed, after, label, overload, active in (
        ("rect(vec2.ZERO, ", "si", ")", "size", 1, 1),
        ("rect(position = vec2.ZERO, ", "si", ")", "size", 1, 1),
        ("rect(", "po", ", size = vec2.ONE)", "position", 1, 0),
        ("rect(", "si", ", position = vec2.ZERO)", "size", 1, 1),
        ("rect(0, 0, ", "wi", ", height = 1)", "width", 0, 2),
        ("rect(vec2.ZERO, ", "wi", ")", None, 1, 1),
    ):
        version += 1
        start = prelude + "    " + before
        current = start + typed + after + suffix
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                               "contentChanges": [{"text": current}]})
        request = choose(uri, current, prelude.count("\n"), before + typed, True)
        items = client.query("textDocument/completion", request)
        labels = {entry["label"]: entry for entry in items if entry["label"].endswith(" =")}
        if label:
            check_edit(current, labels[label + " ="], start, after + suffix, label + " = ")
        else:
            assert not labels, labels
        hint = client.query("textDocument/signatureHelp", request)
        assert (hint["activeSignature"], hint["activeParameter"]) == (overload, active), hint

    version += 1
    current = prelude + "    api.score(3, bonus = 4, bo)" + suffix
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                           "contentChanges": [{"text": current}]})
    items = client.query("textDocument/completion", choose(uri, current, prelude.count("\n"), "4, bo", True))
    assert not any(completion["label"] == "bonus =" for completion in items), items

    version += 1
    current = prelude + "    print(player.\n    next_health := 1" + suffix
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                           "contentChanges": [{"text": current}]})
    assert item(current, "print(player.", "health")["textEdit"]["newText"] == "health"

    for ending in ("", ")", " = 80)"):
        version += 1
        before = "player := Player()\nresult := player.heal(2, "
        current = prelude + suffix + before + "li" + ending
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                               "contentChanges": [{"text": current}]})
        request = choose(uri, current, (prelude + suffix + before).count("\n"), "2, li", True)
        items = client.query("textDocument/completion", request)
        named = next(completion for completion in items if completion["label"] == "limit =")
        check_edit(current, named, prelude + suffix + before, ending,
                   "limit" if ending.startswith(" =") else "limit = ")

    for ending in ("", ")", ", enabled = true)"):
        version += 1
        before = prelude + suffix + "player := Player()\nresult := player.heal(amount = 2, "
        current = before + "li" + ending
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                               "contentChanges": [{"text": current}]})
        request = choose(uri, current, before.count("\n"), ", li", True)
        items = client.query("textDocument/completion", request)
        named = next(completion for completion in items if completion["label"] == "limit =")
        check_edit(current, named, before, ending, "limit = ")
        hint = client.query("textDocument/signatureHelp", request)
        assert hint["activeParameter"] == 1 and "limit : int = 100" in hint["signatures"][0]["label"], hint

    version += 1
    current = prelude + "    api.score(3)" + suffix.removesuffix("endregion\n")
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                           "contentChanges": [{"text": current}]})
    diagnostics = client.diagnostics(uri, version)
    assert len(diagnostics) == 1 and "missing 'endregion'" in diagnostics[0]["message"], diagnostics
    completion = item(current, "api.sc", "score")
    assert completion["textEdit"]["newText"] == "score", completion
    hint = client.query("textDocument/signatureHelp", choose(uri, current, prelude.count("\n"), "score(", True))
    assert hint["activeParameter"] == 0 and "bonus : int = 2" in hint["signatures"][0]["label"], hint
    client.query("shutdown")
    client.send("exit")
    assert client.proc.wait(timeout=8) == 0


rejected = subprocess.run([BINARY, "--stdio"], input=b"Content-Length: 9000000\r\n\r\n",
                          capture_output=True, timeout=8)
assert rejected.returncode == 1 and not rejected.stdout and b"protocol message" in rejected.stderr

print("LSP protocol, source overlays, rename, completion, and formatting verified")
