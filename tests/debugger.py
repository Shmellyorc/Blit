import json
from pathlib import Path
import sys
import tempfile

from framed_process import FramedProcess


BINARY = Path(sys.argv[1]).resolve()


class Client(FramedProcess):
    def __init__(self):
        super().__init__(BINARY, "--stdio")
        self.next_seq = 1

    def request(self, command, arguments=None, success=True):
        seq = self.next_seq
        self.next_seq += 1
        self.raw(json.dumps({"seq": seq, "type": "request", "command": command,
                             "arguments": arguments or {}}, ensure_ascii=False).encode("utf-8"))
        reply = self.receive(lambda event: event.get("request_seq") == seq)
        assert reply["success"] is success, reply
        return reply.get("body", {}) if success else reply

    def event(self, name):
        return self.receive(lambda event: event.get("event") == name).get("body", {})

    def launch(self, path, **options):
        capabilities = self.request("initialize", {"adapterID": "blit", "linesStartAt1": True})
        assert capabilities["supportsConfigurationDoneRequest"] and capabilities["supportsConditionalBreakpoints"]
        self.request("launch", dict(options, program=str(path), cwd=str(path.parent)))
        self.event("initialized")

    def frames(self, thread):
        return self.request("stackTrace", {"threadId": thread})["stackFrames"]


with tempfile.TemporaryDirectory() as temporary, Client() as client:
    root = Path(temporary).resolve()
    entry = root / "main.bl"
    library = root / "library.bl"
    entry.write_text('import "library.bl"\nimport "typo.bl" as demo\n', encoding="utf-8")
    library.write_text('\n\n  import "./missing.bl"\n', encoding="utf-8")
    client.request("initialize", {"adapterID": "blit", "linesStartAt1": False, "columnsStartAt1": False})
    reply = client.request("launch", {"program": str(entry), "cwd": str(root)}, success=False)
    assert not reply["success"] and "library.bl:3:3: error[BL3001]" in reply["message"], reply
    for file, line, column, path in [(library, 3, 3, "./missing.bl"), (entry, 2, 1, "typo.bl")]:
        output = client.event("output")
        assert output["category"] == "stderr" and Path(output["source"]["path"]) == file, output
        assert (output["line"], output["column"]) == (line - 1, column - 1)
        assert output["output"].endswith(
            f"{file.name}:{line}:{column}: error[BL3001]: cannot resolve import '{path}': file not found\n")
    client.request("disconnect")
    assert client.proc.wait(timeout=5) == 0


source = """import time
import physics
import image
phase := enum { READY = -5 }
global_text := "world"
fn bump(v : number) -> number
    increased := v + 1
    return increased
end
fn sleeper(n : number)
    cache := [n]
    await time.frame
    after := cache[0] + 1
    print("task", after)
    free(cache)
end
fn game()
    products := [{ price := 7 }]
    alias := products
    artwork := [image.create(2, 3)]
    obsolete := [0]
    marker := phase.READY
    picture := ninepatch(rect(2, 3, 8, 9), rect(1, 1, 1, 1))
    references := []
    add(references, obsolete, false)
    add(references, physics.body.DYNAMIC)
    free(obsolete)
    updated := bump(2)
    sleeper(8)
    watch := 0
    for i in 0 .. 3 then
        switch i
            case 0, 1, 2 then watch += i
            else assert(false)
        end
    end
    await time.frame
    print("done", watch)
    free(references)
    free(products)
    free(artwork)
end
await game()
"""


def line(fragment):
    return next(index for index, text in enumerate(source.splitlines(), 1) if fragment in text)


with tempfile.TemporaryDirectory(prefix="blit debugger ") as directory:
    root = Path(directory).resolve()
    path = root / "Session ζ.bl"
    path.write_text(source, encoding="utf-8")
    with Client() as client:
        client.launch(path, stopOnEntry=True, virtualTime=True)
        [loaded] = client.request("loadedSources")["sources"]
        assert Path(loaded["path"]) == path
        bp_call, conditional, invalid = client.request("setBreakpoints", {
            "source": {"path": str(path)},
            "breakpoints": [{"line": line("updated := bump")},
                            {"line": line("watch += i"), "condition": "i == 2"},
                            {"line": line("free(products)"), "condition": "free(products)"}],
        })["breakpoints"]
        assert bp_call["verified"] and conditional["verified"] and not invalid["verified"]
        assert "read-only" in invalid["message"]
        client.request("configurationDone")
        stopped = client.event("stopped")
        assert stopped["reason"] == "entry", stopped
        thread = stopped["threadId"]
        client.request("continue", {"threadId": thread})

        stopped = client.event("stopped")
        assert stopped["hitBreakpointIds"] == [bp_call["id"]], stopped
        frames = client.frames(thread)
        assert frames[0]["line"] == line("updated := bump") and frames[0]["name"] == "game", frames
        assert frames[1]["name"] == "<module>", frames
        frame = frames[0]["id"]
        scopes = {scope["name"]: scope["variablesReference"]
                  for scope in client.request("scopes", {"frameId": frame})["scopes"]}
        locals_list = {entry["name"]: entry for entry in client.request(
            "variables", {"variablesReference": scopes["Locals"]})["variables"]}
        assert locals_list["products"]["value"] == "[{price: 7}] (owner)", locals_list
        assert locals_list["alias"]["value"] == "[{price: 7}] (borrow)", locals_list
        assert locals_list["obsolete"]["value"] == "<freed allocation>", locals_list
        assert locals_list["marker"]["value"] == "phase.READY", locals_list
        assert locals_list["picture"]["type"] == "ninepatch", locals_list
        assert client.request("evaluate", {"frameId": frame, "expression": "picture.source.width"})["result"] == "8.0"
        references = locals_list["references"]
        assert references["value"] == "[<freed allocation>, physics.body.DYNAMIC] (owner)", references
        items = client.request("variables", {"variablesReference": references["variablesReference"]})["variables"]
        assert [item["value"] for item in items] == ["<freed allocation>", "physics.body.DYNAMIC"], items
        assert client.request("evaluate", {"frameId": frame, "expression": "marker"})["result"] == "phase.READY"
        [item] = client.request("variables", {"variablesReference": locals_list["products"]["variablesReference"]})["variables"]
        assert item["value"] == "{price: 7} (owner)", item
        [price] = client.request("variables", {"variablesReference": item["variablesReference"]})["variables"]
        assert price["name"] == "price" and price["value"] == "7", price
        [art] = client.request("variables", {"variablesReference": locals_list["artwork"]["variablesReference"]})["variables"]
        assert art["type"] == "image" and art["value"].endswith("(owner)"), art
        image_state = {entry["name"]: entry["value"] for entry in client.request(
            "variables", {"variablesReference": art["variablesReference"]})["variables"]}
        assert image_state == {"size": "vec2(2, 3)", "backing_references": "1"}, image_state
        assert client.request("evaluate", {"frameId": frame, "expression": "alias[0].price * 2"})["result"] == "14"
        greeting = client.request("evaluate", {"frameId": frame, "expression": '"hello " + global_text + "!"'})
        assert greeting["result"] == "hello world!"
        client.request("evaluate", {"frameId": frame, "expression": '("a" + "b") + 1'}, success=False)
        client.request("evaluate", {"frameId": frame, "expression": "free(products)"}, success=False)
        globals_list = {entry["name"]: entry for entry in client.request(
            "variables", {"variablesReference": scopes["Globals"]})["variables"]}
        assert globals_list["global_text"]["value"] == "world", globals_list

        allocations = client.request("blit/ownership")
        assert any(item["owner"] and item["trackedBytes"] > 0 for item in allocations["live"]), allocations
        assert allocations["resourceCount"] == 1 and allocations["trackedBytes"] > 0, allocations
        assert any(item.get("collectionSize") == 2 for item in allocations["live"]), allocations
        [released] = allocations["released"]
        assert released["allocated"]["line"] == line("obsolete :="), released
        assert released["released"]["line"] == line("free(obsolete)") and allocations["historyComplete"], released

        client.request("stepIn", {"threadId": thread})
        assert client.event("stopped")["reason"] == "step"
        assert client.frames(thread)[0]["name"] == "bump"
        client.request("next", {"threadId": thread})
        assert client.event("stopped")["reason"] == "step"
        assert client.frames(thread)[0]["line"] == line("return increased")
        client.request("stepOut", {"threadId": thread})
        assert client.event("stopped")["reason"] == "step"
        assert client.frames(thread)[0]["name"] == "game"
        client.request("continue", {"threadId": thread})
        stopped = client.event("stopped")
        assert stopped["hitBreakpointIds"] == [conditional["id"]], stopped
        assert client.request("evaluate", {"expression": "i"})["result"] == "2"
        [waiting] = [item for item in client.request("threads")["threads"] if item["id"] != thread]
        assert "waiting" in waiting["name"], waiting
        assert client.frames(waiting["id"])[0]["line"] == line("await time.frame")
        client.request("continue", {"threadId": thread})
        assert client.event("exited")["exitCode"] == 0
        client.event("terminated")
        output = "".join(event["body"]["output"] for event in client.inbox
                         if event.get("event") == "output" and event["body"]["category"] == "stdout")
        assert "task 9\n" in output and "done 3\n" in output, output
        client.request("disconnect")
        assert client.proc.wait(timeout=5) == 0

    main = root / "scenes.bl"
    main.write_text('''import scene
first := scene.add("room.bl", layer = -1)
second := scene.add("room.bl", layer = 2)
scene.flush()
scene.remove(first)
scene.remove(second)
scene.flush()
''', encoding="utf-8")
    shared = root / "state.bl"
    shared.write_text("export next_value := 10\n", encoding="utf-8")
    room = root / "room.bl"
    room.write_text('''import scene
import "state.bl" as shared
instance : any = nil
value := shared.next_value
fn enter()
    instance = scene.current()
    value += 1
end
''', encoding="utf-8")
    with Client() as client:
        client.launch(main, virtualTime=True)
        [point] = client.request("setBreakpoints", {
            "source": {"path": str(room)}, "breakpoints": [{"line": 7}]})["breakpoints"]
        assert not point["verified"] and "id" in point, point
        client.request("configurationDone")
        changed = client.event("breakpoint")
        assert changed["reason"] == "changed" and changed["breakpoint"] == {
            "id": point["id"], "line": 7, "verified": True}, changed
        names = set()
        for layer in (-1, 2):
            stopped = client.event("stopped")
            assert stopped["hitBreakpointIds"] == [point["id"]], stopped
            thread = stopped["threadId"]
            top = client.frames(thread)[0]
            assert top["name"].startswith("enter (scene #"), top
            names.add(top["name"])
            scopes = {scope["name"]: scope["variablesReference"]
                      for scope in client.request("scopes", {"frameId": top["id"]})["scopes"]}
            [imported] = client.request("variables", {"variablesReference": scopes["shared"]})["variables"]
            assert imported["name"] == "next_value" and imported["value"] == "10", imported
            scene_globals = {item["name"]: item for item in client.request(
                "variables", {"variablesReference": scopes["Globals"]})["variables"]}
            assert scene_globals["value"]["value"] == "10", scene_globals
            [scene_layer] = client.request("variables", {
                "variablesReference": scene_globals["instance"]["variablesReference"],
                "start": 2, "count": 1})["variables"]
            assert scene_layer["name"] == "layer" and scene_layer["value"] == str(layer), scene_layer
            sources = {Path(source["path"]) for source in client.request("loadedSources")["sources"]}
            assert {main, room, shared} <= sources, sources
            client.request("continue", {"threadId": thread})
        assert len(names) == 2, names
        assert client.event("exited")["exitCode"] == 0
        client.event("terminated")
        client.request("disconnect")
        assert client.proc.wait(timeout=5) == 0

    normal = root / "normal-shutdown.bl"
    normal.write_text('state := { live := true }\nprint("normal shutdown")\n', encoding="utf-8")
    with Client() as client:
        client.launch(normal)
        client.request("configurationDone")
        assert client.event("exited")["exitCode"] == 0
        client.event("terminated")
        output = [event["body"]["output"] for event in client.inbox if event.get("event") == "output"]
        assert "normal shutdown\n" in output and "warning[BL5002]" in "".join(output), output
        client.request("disconnect")
        assert client.proc.wait(timeout=5) == 0

    slow = root / "waiting.bl"
    slow.write_text('''import time
import fs
state := { live := true }
fn start()
    defer fs.write_text("unwound.txt", "ok")
    await time.wait(30)
    print("finished")
end
fn exit() assert(false, "graceful exit ran during termination") end
await start()
''', encoding="utf-8")
    with Client() as client:
        client.launch(slow)
        [pause_point] = client.request("setBreakpoints", {
            "source": {"path": str(slow)}, "breakpoints": [{"line": 6}]})["breakpoints"]
        client.request("configurationDone")
        stopped = client.event("stopped")
        assert stopped["hitBreakpointIds"] == [pause_point["id"]], stopped
        client.request("continue", {"threadId": stopped["threadId"]})
        client.request("pause")
        stopped = client.event("stopped")
        assert stopped["reason"] == "pause", stopped
        client.request("terminate")
        assert client.event("exited")["exitCode"] == 0
        client.event("terminated")
        assert (slow.parent / "unwound.txt").read_text(encoding="utf-8") == "ok"
        assert not any(event.get("event") == "output" and event["body"]["category"] == "stderr"
                       for event in client.inbox), client.inbox
        client.request("disconnect")
        assert client.proc.wait(timeout=5) == 0

    # A compiler error during a native call can point outside the active frame.
    damaged = root / "damaged.bl"
    damaged.write_text('fn enter()\n    print("🌟", missing)\nend\n', encoding="utf-8")
    caller = root / "caller.bl"
    caller.write_text('import scene\nscene.add("damaged.bl")\n', encoding="utf-8")
    for pause in (True, False):
        with Client() as client:
            client.launch(caller)
            client.request("setExceptionBreakpoints", {"filters": ["unhandled"] if pause else []})
            client.request("configurationDone")
            if pause:
                event = client.event("stopped")
                assert event["reason"] == "exception", event
                thread = event["threadId"]
                top = client.frames(thread)[0]
                assert Path(top["source"]["path"]) == damaged and (top["line"], top["column"]) == (2, 17), top
                report = client.request("exceptionInfo", {"threadId": thread})
                assert report["exceptionId"] == "BL2002" and report["details"]["typeName"] == "add", report
                assert report["description"] == "use of undeclared variable 'missing'", report
                client.request("continue", {"threadId": thread})
            assert client.event("exited")["exitCode"] == 1
            [linked] = [item["body"] for item in client.inbox
                        if item.get("event") == "output" and "source" in item["body"]]
            assert Path(linked["source"]["path"]) == damaged and (linked["line"], linked["column"]) == (2, 17), linked
            assert "damaged.bl:2:16: error[BL2002]" in linked["output"], linked
            client.request("disconnect")
            assert client.proc.wait(timeout=5) == 0

    failing = root / "failure.bl"
    failing.write_text('''fn outer()
    label := "debug failure"
    abandoned := { value := 1 }
    fn nested()
        try
            throw "recovered"
        catch reason
            assert(reason == "recovered")
        end
        assert(false, label)
    end
    nested()
end
outer()
''', encoding="utf-8")
    with Client() as client:
        client.launch(failing)
        client.request("setExceptionBreakpoints", {"filters": ["unhandled"]})
        client.request("configurationDone")
        event = client.event("stopped")
        assert event["reason"] == "exception", event
        thread = event["threadId"]
        top = client.frames(thread)[0]
        assert top["name"] == "nested" and top["line"] == 10, top
        report = client.request("exceptionInfo", {"threadId": thread})
        assert report["description"] == "debug failure" and report["details"]["typeName"] == "assert", report
        scopes = client.request("scopes", {"frameId": top["id"]})["scopes"]
        [_local, captured, _global] = scopes
        [item] = client.request("variables", {"variablesReference": captured["variablesReference"]})["variables"]
        assert item["name"] == "label" and item["value"] == "debug failure", item
        client.request("continue", {"threadId": thread})
        assert client.event("exited")["exitCode"] == 1
        client.event("terminated")
        errors = "".join(event["body"]["output"] for event in client.inbox
                         if event.get("event") == "output" and event["body"]["category"] == "stderr")
        assert "error[BL5001]: debug failure" in errors and "at nested" in errors, errors
        assert "BL5002" not in errors, errors
        client.request("disconnect")
        assert client.proc.wait(timeout=5) == 0

    shared = root / "shared_lifecycle.bl"
    shared.write_text('''export values := []
fn enter()
    add(values, 9)
end
fn exit()
    assert(values[0] == 9)
    free(values)
end
''', encoding="utf-8")
    lifecycle = root / "lifecycle.bl"
    lifecycle.write_text('''import "./shared_lifecycle.bl" as shared
actor := dict { id : int, payload : array = [7] }
(self : actor) fn enter()
    assert(self.id == 42)
end
(self : actor) fn exit()
    assert(self.payload[0] == 7)
end
fn spawn() -> actor
    item := actor()
    item.id = 42
    return item
end
instance := spawn()
free(instance)
assert(shared.values[0] == 9)
print("automatic lifecycle verified")
''', encoding="utf-8")
    with Client() as client:
        client.launch(lifecycle, virtualTime=True)
        breakpoints = {}
        for path, lines in [(shared, [3, 6]), (lifecycle, [4, 7])]:
            result = client.request("setBreakpoints", {"source": {"path": str(path)},
                                    "breakpoints": [{"line": line} for line in lines]})["breakpoints"]
            for line, point in zip(lines, result):
                assert point["verified"], point
                breakpoints[path, line] = point["id"]
        client.request("configurationDone")
        for path, line, name, expression, value in [
            (shared, 3, "enter", None, None),
            (lifecycle, 4, "enter", "self.id", "42"),
            (lifecycle, 7, "exit", "self.payload[0]", "7"),
            (shared, 6, "exit", None, None),
        ]:
            stopped = client.event("stopped")
            assert stopped["hitBreakpointIds"] == [breakpoints[path, line]], stopped
            thread = stopped["threadId"]
            top = client.frames(thread)[0]
            assert top["name"] == name and top["line"] == line and Path(top["source"]["path"]) == path, top
            if expression:
                result = client.request("evaluate", {"expression": expression, "frameId": top["id"]})
                assert result["result"] == value, result
            client.request("continue", {"threadId": thread})
        assert client.event("exited")["exitCode"] == 0
        client.event("terminated")
        assert any(event.get("event") == "output" and "automatic lifecycle verified" in event["body"]["output"]
                   for event in client.inbox), client.inbox
        client.request("disconnect")
        assert client.proc.wait(timeout=5) == 0

    with Client() as client:
        client.launch(lifecycle)
        [point] = client.request("setBreakpoints", {"source": {"path": str(lifecycle)},
                                 "breakpoints": [{"line": 4}]})["breakpoints"]
        client.request("configurationDone")
        assert client.event("stopped")["hitBreakpointIds"] == [point["id"]]
        client.request("terminate")
        assert client.event("exited")["exitCode"] == 0
        client.event("terminated")
        assert not any(event.get("event") == "output" and event["body"]["category"] == "stderr"
                       for event in client.inbox), client.inbox
        client.request("disconnect")
        assert client.proc.wait(timeout=5) == 0

with tempfile.TemporaryDirectory(prefix="blit default parameter debug ") as temporary, Client() as client:
    entry = Path(temporary) / "main.bl"
    entry.write_text("""fn initial() -> int
    return 7
end

fn score(value : int = initial()) -> int
    return value
end

assert(score(8) == 8)
assert(score() == 7)
""", encoding="utf-8")
    client.launch(entry)
    [point] = client.request("setBreakpoints", {"source": {"path": str(entry)},
                             "breakpoints": [{"line": 2}]})["breakpoints"]
    client.request("configurationDone")
    stopped = client.event("stopped")
    assert stopped["hitBreakpointIds"] == [point["id"]], stopped
    frames = client.frames(stopped["threadId"])
    assert [(frame["name"], frame["line"]) for frame in frames[:3]] == [
        ("initial", 2), ("score", 5), ("<module>", 10),
    ], frames
    client.request("continue", {"threadId": stopped["threadId"]})
    assert client.event("exited")["exitCode"] == 0
    client.event("terminated")
    client.request("disconnect")
    assert client.proc.wait(timeout=5) == 0

print("Debug protocol, conditional stops, stepping, coroutine stacks, automatic lifecycles, and ownership verified")
