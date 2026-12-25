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

    def send(self, method, params=None, request_id=None):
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
        return response["result"]

    def diagnostics(self, uri, version=None):
        return self.receive(lambda event: event.get("method") == "textDocument/publishDiagnostics"
                            and event["params"]["uri"] == uri
                            and event["params"].get("version") == version)["params"]["diagnostics"]


def position(source, line, substring, after=False):
    text = source.splitlines()[line]
    start = text.index(substring) + (len(substring) if after else 0)
    return {"line": line, "character": len(text[:start].encode("utf-16-le")) // 2}


def document(uri):
    return {"uri": uri}


def choose(uri, source, line, word, after=False):
    return {"textDocument": document(uri), "position": position(source, line, word, after)}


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
    client.send("initialized")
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
    [warning] = replace('create("array")\n', 10)
    assert warning["code"] == "BL2003" and warning["severity"] == 2, warning

    (library / "Shapes.bl").write_text(
        "export location := vec2(2, 3)\nprivate_location := vec2(1, 2)\n"
        "export fn area() -> rect\n    return rect(1, 2, 3, 4)\nend\n",
        encoding="utf-8")
    vector_fields = {"x", "y", "length", "normalized", "angle", "dot", "rotated", "length_squared",
                     "distance", "distance_squared", "direction_to", "angle_to", "lerp", "move_toward", "cross", "reflect"}
    ui_nodes = {"nodes", "name", "bounds", "position", "parent", "child_count",
                "child", "find", "layout", "style", "set_font", "set_theme"}
    drag_signals = {"drag_started", "drag_entered", "drag_exited", "drag_ended"}
    cases = [
        ("player := vec2(240, 135)\nplayer.\n", "player.", vector_fields),
        ("player : vec2 = vec2(2, 3)\nprint(player.y)\n", "player.y", {"y"}),
        ("hero := rect(1, 2, 3, 4)\nhero.\n", "hero.",
         {"x", "y", "width", "height", "position", "size", "center", "contains", "intersects", "intersection", "merge", "grow"}),
        ("hero := rect(1, 2, 3, 4)\nhero.position.\n", "hero.position.", vector_fields),
        ("vec2(3, 4).normalized().\n", "normalized().", vector_fields),
        ("tint : color = #123456\ntint.\n", "tint.", {"r", "g", "b", "a", "lerp", "to_hsv", "lighten", "darken"}),
        ("color.\n", "color.", {"from_hsv", "lerp", "to_hsv", "lighten", "darken"}),
        ("import date\nnow := date.create(2026, 1, 2)\nnow.\n", "now.",
         {"year", "month", "day", "hour", "minute", "second", "offset_seconds", "timestamp"}),
        ("import time\nclock := time.timer(1)\nclock.\n", "clock.",
         {"finished", "running", "duration", "repeat", "unscaled"}),
        ("import time\ntime.timer(1).finished.\n", "time.timer(1).finished.",
         {"connect", "disconnect", "emit"}),
        ("import random\nrandom.create(42).\n", "random.create(42).",
         {"seed", "int", "float", "choose", "shuffle"}),
        ('import ui\nui.button("Run").\n', 'ui.button("Run").',
         ui_nodes | drag_signals | {"pressed", "changed", "focused", "blurred", "focus",
                                    "text", "set_text", "value", "set_value", "activate"}),
        ('import ui\nui.vsplit().\n', "ui.vsplit().",
         ui_nodes | drag_signals | {"focused", "blurred", "focus", "activate", "split_position", "set_split_position"}),
        ('import ui\nui.panel().\n', "ui.panel().",
         ui_nodes | drag_signals),
        ('import ui\nui.treeview().\n', "ui.treeview().",
         ui_nodes | drag_signals | {"changed", "focused", "blurred", "activated", "expansion_changed",
                                    "focus", "activate", "scroll_limit", "scroll_offset", "set_scroll",
                                    "item_selection", "select_item", "set_items", "item_expanded", "set_item_expanded"}),
        ('import ui\nui.tooltip().\n', "ui.tooltip().", ui_nodes | {"popup_open", "close_popup"}),
        ('import image\nimage.create(1, 1).\n', "image.create(1, 1).", set()),
        ('import "/lib/Shapes.bl" as shapes\nprint(shapes.location.)\n', "shapes.location.", vector_fields),
        ('import "/lib/Shapes.bl" as shapes\nshapes.area().size.\n', "shapes.area().size.", vector_fields),
        ("fn draw_player(point : vec2)\n    point.\nend\n", "point.", vector_fields),
        ("fn draw_player()\n    local_point := vec2(1, 2)\n    local_point.\nend\n",
         "local_point.", vector_fields),
        ("fn draw_player()\n    local_point := rect(1, 2, 3, 4)\n    local_point.position.x = 8\n"
         "    local_point.position.\nend\n", "local_point.position.", vector_fields),
    ]
    for version, (text, word, expected) in enumerate(cases, 11):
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
font.measure("Blit", direction = direction)
"""
    assert replace(typography, version + 17) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, typography, 2, "direction ="))
    assert "align : font_align" in signature["signatures"][0]["label"], signature
    assert "direction : font_direction" in signature["signatures"][0]["label"], signature
    for index, (group, expected) in enumerate((("align", {"LEFT", "CENTER", "RIGHT"}),
                                               ("direction", {"AUTO", "LTR", "RTL"}))):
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
"""
    assert replace(timeline, version + 29) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, timeline, 4, "ease ="))
    assert "ease : easing_curve" in signature["signatures"][0]["label"], signature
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
        choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, f"{group}.", True))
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

    layout = """import font
import ui
panel := ui.panel()
ui.style(panel, horizontal = ui.align.STRETCH, vertical = ui.align.CENTER)
"""
    assert replace(layout, version + 42) == []
    signature = client.query("textDocument/signatureHelp", choose(source_uri, layout, 3, "horizontal ="))
    label = signature["signatures"][0]["label"]
    assert "horizontal : ui_align" in label and "vertical : ui_align" in label, signature
    mismatched = layout.replace("vertical = ui.align.CENTER", "vertical = font.align.CENTER")
    [diagnostic] = replace(mismatched, version + 43)
    assert diagnostic["message"] == "expected ui_align, got font_align", diagnostic
    unfinished = layout + "ui.align.\n"
    replace(unfinished, version + 44)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 4, "ui.align.", True))
    assert {item["label"] for item in choices} == {"START", "CENTER", "END", "STRETCH"} | ENUM_TYPE_METHODS, choices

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
    unfinished = byte_order + "binary.endian.\n"
    replace(unfinished, version + 60)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 3, "binary.endian.", True))
    assert {item["label"] for item in choices} == {"LITTLE", "BIG"} | ENUM_TYPE_METHODS, choices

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
import ui as hud
hud.set_viewport(640, 360, filter = window.filter.NEAREST, scale = window.scale.PIXEL_PERFECT)
hud.reset_viewport()
layer := hud.window()
owner := hud.panel(layer)
hud.get_tooltip(owner)
hud.pick(owner, vec2(1, 1), viewport = rect(0, 0, 100, 100), preview_overlay = layer)
hud.item_row(hud.gridview(), position = vec2(4, 7))
hud.visible_bounds(owner, preview_overlay = layer)
hud.alignment_guides(owner, tolerance = vec2(1, 0), preview_overlay = layer)
'''
    assert replace(viewport, version + 73) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, viewport, 1, "filter ="))
    assert "filter : window_filter" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, viewport, 3, "scale ="))
    assert "scale : window_scale" in hints["signatures"][0]["label"], hints
    assert "filter : window_filter" in hints["signatures"][0]["label"] and hints["activeParameter"] == 2, hints
    hover = client.query("textDocument/hover", choose(source_uri, viewport, 4, "reset_viewport"))
    assert "reset_viewport() -> void" in hover["contents"]["value"], hover
    hover = client.query("textDocument/hover", choose(source_uri, viewport, 7, "get_tooltip"))
    assert "get_tooltip(node : ui_node) -> any" in hover["contents"]["value"], hover
    hints = client.query("textDocument/signatureHelp", choose(source_uri, viewport, 8, "preview_overlay ="))
    assert "viewport : rect" in hints["signatures"][0]["label"] and hints["activeParameter"] == 2, hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, viewport, 9, "position =", True))
    assert "position : vec2" in hints["signatures"][0]["label"] and hints["activeParameter"] == 2, hints
    hover = client.query("textDocument/hover", choose(source_uri, viewport, 9, "item_row"))
    assert "item_row(node : ui_node" in hover["contents"]["value"], hover
    hints = client.query("textDocument/signatureHelp", choose(source_uri, viewport, 10, "preview_overlay =", True))
    assert "preview_overlay : any" in hints["signatures"][0]["label"] and hints["activeParameter"] == 1, hints
    hover = client.query("textDocument/hover", choose(source_uri, viewport, 10, "visible_bounds"))
    assert "visible_bounds(node : ui_node" in hover["contents"]["value"] and "-> rect" in hover["contents"]["value"], hover
    hints = client.query("textDocument/signatureHelp", choose(source_uri, viewport, 11, "tolerance =", True))
    assert "tolerance : vec2" in hints["signatures"][0]["label"] and hints["activeParameter"] == 1, hints
    hover = client.query("textDocument/hover", choose(source_uri, viewport, 11, "alignment_guides"))
    assert "alignment_guides(node : ui_node" in hover["contents"]["value"] and "-> array" in hover["contents"]["value"], hover
    unfinished = viewport + "window.filter.\nhud.\n"
    replace(unfinished, version + 74)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 12, "window.filter.", True))
    assert {item["label"] for item in choices} == {"LINEAR", "NEAREST"} | ENUM_TYPE_METHODS, choices
    items = client.query("textDocument/completion", choose(source_uri, unfinished, 13, "hud.", True))
    assert {"set_viewport", "reset_viewport", "get_tooltip", "pick", "item_row", "visible_bounds", "alignment_guides"} <= {item["label"] for item in items}, items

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
    assert replace(named_layers, version + 77) == []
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
                  'tilemap.update_navigation(grid, map, rules, region = rect(1, 2, 3, 4))\n'
                  'origin := pathfinding.origin(grid)\n')
    assert replace(navigation, version + 83) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, navigation, 4, "diagonals ="))
    assert "diagonals : bool" in hints["signatures"][0]["label"] and "-> path_grid" in hints["signatures"][0]["label"], hints
    hints = client.query("textDocument/signatureHelp", choose(source_uri, navigation, 5, "region ="))
    assert "grid : path_grid" in hints["signatures"][0]["label"], hints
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
             'found := pathfinding.find_into(grid, vec2(1, 1), vec2(3, 3), route, smooth = true)\n')
    assert replace(paths, version + 94) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, paths, 5, "smooth ="))
    assert "output : array" in hints["signatures"][0]["label"] and "smooth : bool" in hints["signatures"][0]["label"], hints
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

    themes = ('import ui\nroot := ui.panel()\ntheme : ui_theme = ui.theme_create()\n'
              'ui.theme_skin(theme, ui.control.BUTTON, focused = nil)\nui.set_theme(root, theme)\n')
    assert replace(themes, version + 100) == []
    hover = client.query("textDocument/hover", choose(source_uri, themes, 2, "theme_create"))
    assert "ui_theme" in hover["contents"]["value"], hover
    hints = client.query("textDocument/signatureHelp", choose(source_uri, themes, 3, "focused ="))
    assert "control : ui_control" in hints["signatures"][0]["label"], hints
    unfinished = themes + "ui.control.TEXT\n"
    replace(unfinished, version + 101)
    choices = client.query("textDocument/completion", choose(source_uri, unfinished, 5, "ui.control.TEXT", True))
    assert {item["label"] for item in choices} == {"TEXTAREA", "TEXTBOX", "TEXTUREBUTTON"}, choices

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

    services = ('import rpc\nimport net\nimport steam\nimport xpack\nimport resource\nimport debug\nimport ui\n'
                'fn query(peer : net_peer) -> any\n'
                '    return await rpc.call(peer, "score", timeout = 2)\nend\n'
                'metadata := xpack.inspect("levels.xpack")\n'
                'label := ui.label([{text := "score", color := #123456}])\n')
    assert replace(services, version + 110) == []
    hints = client.query("textDocument/signatureHelp", choose(source_uri, services, 8, "timeout ="))
    assert "timeout : float" in hints["signatures"][0]["label"], hints
    hover = client.query("textDocument/hover", choose(source_uri, services, 10, "inspect"))
    assert "fn inspect(path : string, key : array = optional) -> dict" == hover["contents"]["value"], hover
    hover = client.query("textDocument/hover", choose(source_uri, services, 11, "label("))
    assert "text : any" in hover["contents"]["value"], hover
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
        "fn convert(value : any, to : string) -> any",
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
    (nested / "Indexed.ui").touch()
    workspace = root / "Workspace"
    workspace.mkdir()
    (workspace / "Local.ui").touch()
    (root / "Source.bl").write_text('print("scene")\n', encoding="utf-8")

    uri = (root / "main.bl").as_uri()
    suggest_command = "test.triggerSuggestions"
    capabilities = client.query("initialize", {"rootUri": root.as_uri(), "initializationOptions": {
        "assetPathCompletionCommand": suggest_command}})["capabilities"]
    assert {'"', "/", ",", "="} <= set(capabilities["completionProvider"]["triggerCharacters"])
    client.send("initialized")
    imports = ("import font as face\nimport image as img\nimport fs\nimport ui\nimport scene\n"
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
        assert set(choices) == {"Icon ζ.PNG", "atlas {day}.webp"}, choices
        assert choices["atlas {day}.webp"]["textEdit"]["newText"] == r"atlas \{day\}.webp", choices
        assert all("command" not in item for item in choices.values()), choices
    assert complete_line('img.load("Asset Files/Sprites 🐟/icon', "/icon") == []
    choices = complete_line('img.save(nil, path = "Asset Files/Sprites 🐟/I', "/I")
    assert [item["label"] for item in choices] == ["Icon ζ.PNG"], choices
    choices = complete_line('fs.copy("from", to = "Asset Files/Sprites 🐟/I', "/I")
    assert {item["label"] for item in choices} == {"Icon ζ.PNG", "Icon ζ.wav", "Indexed.ui"}, choices
    choices = complete_line('resource.preload(sounds = ["first.wav", "Asset Files/Sprites 🐟/I', "/I")
    assert [item["label"] for item in choices] == ["Icon ζ.wav"], choices
    choices = complete_line('scene.add("/So', "/So")
    assert [item["label"] for item in choices] == ["Source.bl"], choices
    choices = complete_line('ui.read_blueprint(path = "Lo", root = "Workspace")', '"Lo')
    assert [item["label"] for item in choices] == ["Local.ui"], choices
    source, diagnostics = edit('ui.texturebutton(mode = ui.image_mode.CENTER)')
    assert not diagnostics, diagnostics
    signature = client.query("textDocument/signatureHelp", choose(uri, source, 7, "mode = ", True))
    assert signature["activeParameter"] == 7 and "mode : ui_image_mode" in signature["signatures"][0]["label"], signature
    choices = complete_line('ui.texturebutton(mode = ui.image_mode.)', 'ui.image_mode.')
    assert {item["label"] for item in choices if item["detail"] == "ui_image_mode"} == {
        "STRETCH", "CENTER", "FIT", "COVER", "TILE"}, choices
    source, diagnostics = edit('ui.rebuild_project(ui.open_project(), revisions = true)')
    assert not diagnostics, diagnostics
    signature = client.query("textDocument/signatureHelp", choose(uri, source, 7, "revisions = ", True))
    assert signature["activeParameter"] == 2 and "changed" in signature["signatures"][0]["label"], signature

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

    source, diagnostics = edit('ui.read_blueprint("Absent.ui", root = "Workspace")')
    [diagnostic] = diagnostics
    assert diagnostic["code"] == "BL3101" and diagnostic["severity"] == 2, diagnostic
    assert client.query("textDocument/definition", choose(uri, source, 7, "Absent")) is None
    for setup, base in (
        ('const PROJECT_ROOT := "Workspace"\n', 'PROJECT_ROOT'),
        ('', '({root := "Workspace"}).root'),
    ):
        read = 7 + len(setup.splitlines())
        source, diagnostics = edit(
            f'{setup}ui.read_blueprint("Local.ui", root = {base})\n'
            f'ui.read_blueprint("Absent.ui", {base})'
        )
        [diagnostic] = diagnostics
        assert diagnostic["code"] == "BL3101" and diagnostic["range"]["start"]["line"] == read + 1, diagnostics
        destination = client.query("textDocument/definition", choose(uri, source, read, "Local.ui"))
        assert destination["uri"] == (workspace / "Local.ui").as_uri(), destination
        choices = client.query("textDocument/completion", choose(uri, source, read, '"Lo', True))
        assert [item["label"] for item in choices] == ["Local.ui"], choices
        incomplete, _ = edit(f'{setup}ui.read_blueprint(root = {base}, path = "Lo')
        choices = client.query("textDocument/completion", choose(uri, incomplete, read, '"Lo', True))
        assert [item["label"] for item in choices] == ["Local.ui"], choices

    source, diagnostics = edit('''
const settings := {root := "Workspace"}
settings.root = "Other"
ui.read_blueprint("Absent.ui", root = settings.root)
''')
    assert not diagnostics, diagnostics
    assert client.query("textDocument/definition", choose(uri, source, 10, "Absent")) is None
    _, diagnostics = edit('''
const OUTPUT_ROOT := "Workspace"
draft := {control := ui.control.LABEL}
ui.save_blueprint("Generated.ui", draft, root = OUTPUT_ROOT)
free(draft)
ui.read_blueprint("Generated.ui", root = ({root := "Workspace"}).root)
ui.read_blueprint("Generated.ui", root = "Asset Files")
''')
    [diagnostic] = diagnostics
    assert diagnostic["code"] == "BL3101" and diagnostic["range"]["start"]["line"] == 13, diagnostics
    _, diagnostics = edit('''
draft := {control := ui.control.LABEL}
ui.save_blueprint("Generated.ui", draft, root = "Workspace/.")
free(draft)
ui.read_blueprint("Workspace/Generated.ui")
ui.read_blueprint("Generated.ui")
''')
    [diagnostic] = diagnostics
    assert diagnostic["code"] == "BL3101" and diagnostic["range"]["start"]["line"] == 12, diagnostics
    _, diagnostics = edit('''
fs.copy("Workspace/Local.ui", "Workspace/Copy.ui")
ui.read_blueprint("Copy.ui", root = "Workspace")
''')
    assert not diagnostics, diagnostics
    _, diagnostics = edit('''
fs.mkdir("New Workspace")
draft := {control := ui.control.LABEL}
ui.save_blueprint("Sample.ui", draft, root = "New Workspace")
free(draft)
ui.read_blueprint("New Workspace/Sample.ui")
''')
    assert not diagnostics, diagnostics
    for value in ('img.load("mounted/sprites.png")', 'xpack.mount("future.xpack")',
                  'ui.read_blueprint("{type(0)}.ui")', 'fs.exists("generated.bin")'):
        _, diagnostics = edit(value)
        assert not diagnostics, (value, diagnostics)

    with Client() as plain_client:
        plain_client.query("initialize", {"rootUri": root.as_uri()})
        plain_client.send("initialized")
        source = imports + 'img.load("Asset")\n'
        plain_client.send("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "blit", "version": 1, "text": source}})
        [folder] = plain_client.query("textDocument/completion", choose(uri, source, 7, '"Asset', True))
        assert folder["textEdit"]["newText"] == "Asset Files/" and "command" not in folder, folder


with tempfile.TemporaryDirectory(prefix="blit blueprint navigation ζ ") as temporary, Client() as client:
    root = Path(temporary).resolve()
    assets = root / "assets"
    assets.mkdir()
    fixture = blit_run(root, "author.test.bl", """
import ui
card := {control := ui.control.VBOX, refs := ["self"], children := [
    {control := ui.control.LABEL, refs := ["caption", "heading"], properties := {name := "caption_label", text := "Dock"}},
    {control := ui.control.BUTTON, refs := ["close"], properties := {name := "close_button", text := "Close"}}
]}
ui.save_blueprint("assets/Quest card.ui", card)
free(card)
blueprint := {control := ui.control.PANEL, children := [
    {component := "assets/Quest card.ui", refs := ["left"], properties := {name := "left_panel"}},
    {component := "assets/Quest card.ui", refs := ["right"], properties := {name := "right panel"}},
    {control := ui.control.LABEL, refs := ["coins"], properties := {name := "coins", text := "50"}},
    {control := ui.control.LABEL, properties := {name := "same"}},
    {control := ui.control.LABEL, properties := {name := "same"}}
]}
ui.save_blueprint("assets/HUD ζ.ui", blueprint)
free(blueprint)
alternate := {control := ui.control.LABEL, refs := ["alternate"], properties := {text := "Replacement"}}
ui.save_blueprint("assets/alternate.ui", alternate)
free(alternate)
""")
    assert fixture.returncode == 0 and not fixture.stderr, fixture

    common = ('import ui as widgets\n'
              'const HUD := "assets/HUD ζ.ui"\n'
              'prepared := widgets.blueprint(path = HUD)\n'
              'scene := widgets.instantiate(prepared)\n'
              'view := scene.refs\n'
              'slot := view["left"]\n')
    valid = common + ('print(widgets.text(slot.refs.caption))\n'
                      'print(widgets.text(scene.refs.right.refs.caption))\n'
                      'free(scene)\nfree(prepared)\n')
    run = blit_run(root, "known.bl", valid)
    assert run.returncode == 0 and run.stdout == "Dock\nDock\n", run
    bad = blit_run(root, "missing.bl", valid.replace("slot.refs.caption", "slot.refs.missing"), "--check")
    assert bad.returncode == 0 and not bad.stderr, bad
    bad_index = blit_run(root, "indexed.bl", common + 'print(view["caption"])\n', "--check")
    assert bad_index.returncode == 0 and not bad_index.stderr, bad_index

    changing = blit_run(root, "assigned.bl", """
import ui
fn check()
    root := ui.load("assets/HUD ζ.ui")
    swap := fn()
        root = ui.load("assets/alternate.ui")
    end
    swap()
    print(ui.text(root.refs.alternate))
    free(root)
end
check()
""")
    assert changing.returncode == 0 and changing.stdout == "Replacement\n" and not changing.stderr, changing
    unknown = blit_run(root, "dynamic.bl", """
import ui
fn use(path : string, name : string)
    root := ui.load(path)
    print(ui.text(root.refs[name]))
    free(root)
end
use("assets/alternate.ui", "alternate")
""")
    assert unknown.returncode == 0 and unknown.stdout == "Replacement\n", unknown
    packed_only = blit_run(root, "mounted.bl", """
import ui
root := ui.load("mounted/only-in-an-archive.ui")
print(root.refs.generated)
""", "--check")
    assert packed_only.returncode == 0 and not packed_only.stderr, packed_only
    overlay = """
import archive
import fs
import ui
pack := archive.create("blueprint-override.blpk")
replacement := fs.open("assets/alternate.ui")
archive.add_file(pack, "HUD ζ.ui", replacement)
free(replacement)
archive.finish(pack)
archive.mount(pack, "assets", overlay = true)
free(pack)
root := ui.load("assets/HUD ζ.ui")
print(ui.text(root.refs.alternate))
free(root)
"""
    replaced = blit_run(root, "overlay.bl", overlay)
    assert replaced.returncode == 0 and replaced.stdout == "Replacement\n", replaced
    unrelated = blit_run(root, "unrelated.bl", overlay.replace('mount(pack, "assets"', 'mount(pack, "addons"'), "--check")
    assert unrelated.returncode == 0 and not unrelated.stderr, unrelated
    (assets / "editable.ui").write_bytes((assets / "HUD ζ.ui").read_bytes())
    copied = blit_run(root, "copied.bl", """
import fs
import ui
fs.copy("assets/alternate.ui", "assets/editable.ui")
root := ui.load("assets/editable.ui")
print(ui.text(root.refs.alternate))
free(root)
""")
    assert copied.returncode == 0 and copied.stdout == "Replacement\n" and not copied.stderr, copied

    workspace = root / "Workspace"
    workspace.mkdir()
    old_blueprint = (assets / "HUD ζ.ui").read_bytes()
    (workspace / "record.ui").write_bytes(old_blueprint)
    (root / "record.ui").write_bytes(old_blueprint)
    scoped_save = """\
import ui as widgets
const WORKSPACE := "Workspace/."
newer := {control := widgets.control.LABEL, refs := ["after"], properties := {text := "After"}}
widgets.save_blueprint(root = WORKSPACE, path = "record.ui", tree = newer)
free(newer)
card := widgets.load("Workspace/record.ui")
print(widgets.text(card.refs.after))
free(card)
"""
    unrelated_ref = 'other := widgets.load("record.ui")\nprint(other.refs.missing)\n'
    unaffected = blit_run(root, "unaffected.bl", scoped_save + unrelated_ref, "--check")
    assert unaffected.returncode == 0 and not unaffected.stderr, unaffected
    saved = blit_run(root, "scoped-save.bl", scoped_save)
    assert saved.returncode == 0 and saved.stdout == "After\n" and not saved.stderr, saved
    assert (root / "record.ui").read_bytes() == old_blueprint
    positional_save = scoped_save.replace('root = WORKSPACE, path = "record.ui", tree = newer',
                                          '"record.ui", newer, "Workspace"')
    (workspace / "record.ui").write_bytes(old_blueprint)
    saved = blit_run(root, "positional-save.bl", positional_save)
    assert saved.returncode == 0 and saved.stdout == "After\n" and not saved.stderr, saved

    dynamic_save = scoped_save.replace('const WORKSPACE := "Workspace/."', '''
fn workspace_path() -> string
    return "Workspace"
end
WORKSPACE := workspace_path()
'''.strip())
    (workspace / "record.ui").write_bytes(old_blueprint)
    unrelated_name = unrelated_ref.replace('"record.ui"', '"assets/HUD ζ.ui"')
    unaffected = blit_run(root, "dynamic-root-check.bl", dynamic_save + unrelated_name, "--check")
    assert unaffected.returncode == 0 and not unaffected.stderr, unaffected
    saved = blit_run(root, "dynamic-root.bl", dynamic_save)
    assert saved.returncode == 0 and saved.stdout == "After\n" and not saved.stderr, saved

    dynamic_name = scoped_save.replace('newer :=', '''fn target_path() -> string
    return "record.ui"
end
newer :=''').replace('path = "record.ui"', 'path = target_path()')
    (workspace / "record.ui").write_bytes(old_blueprint)
    unaffected = blit_run(root, "dynamic-destination-check.bl", dynamic_name + unrelated_ref, "--check")
    assert unaffected.returncode == 0 and not unaffected.stderr, unaffected
    saved = blit_run(root, "dynamic-destination.bl", dynamic_name)
    assert saved.returncode == 0 and saved.stdout == "After\n" and not saved.stderr, saved

    (workspace / "record.ui").write_bytes(old_blueprint)
    stream = blit_run(root, "stream-replace.bl", """
import ui
import fs as files
bytes := files.read_bytes("assets/alternate.ui")
file := files.open(mode = files.mode.WRITE, path = "Workspace/record.ui")
files.write(file, bytes)
free(file)
free(bytes)
card := ui.load("Workspace/record.ui")
print(ui.text(card.refs.alternate))
free(card)
""")
    assert stream.returncode == 0 and stream.stdout == "Replacement\n" and not stream.stderr, stream
    for mode in ("", ", fs.mode.READ"):
        read_only = blit_run(root, "read-only.bl", f'''
import fs
import ui
file := fs.open("record.ui"{mode})
free(file)
card := ui.load("record.ui")
print(card.refs.missing)
''', "--check")
        assert read_only.returncode == 0 and not read_only.stderr, read_only
    (workspace / "record.ui").write_bytes(old_blueprint)

    client.query("initialize", {"rootUri": root.as_uri(), "capabilities": {},
                                "initializationOptions": {"blueprintDocuments": True, "builtinDocuments": True}})
    client.send("initialized")
    uri = (root / "known.bl").as_uri()
    client.send("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "blit", "version": 1, "text": valid}})
    assert client.diagnostics(uri, 1) == []
    target = choose(uri, valid, 6, "caption")
    hover = client.query("textDocument/hover", target)
    assert "LABEL in assets/HUD ζ.ui" in hover["contents"]["value"], hover
    left = client.query("textDocument/definition", target)
    right = client.query("textDocument/definition", choose(uri, valid, 7, "caption"))
    expected_uri = (assets / "HUD ζ.ui").as_uri().replace("file:", "blit-blueprint:", 1)
    assert left["uri"] == expected_uri == right["uri"], (left, right)
    left_line = left["range"]["start"]["line"]
    right_line = right["range"]["start"]["line"]
    assert left_line != right_line and left["range"]["end"]["character"] == len("caption"), (left, right)
    contents = client.query("blit/blueprintContents", {"uri": expected_uri}).splitlines()
    assert contents[left_line].startswith("caption : LABEL") and contents[right_line].startswith("caption : LABEL"), contents
    assert client.query("textDocument/prepareRename", target) is None
    client.query("blit/blueprintContents", {"uri": "blit-blueprint:///outside.ui"}, error=-32602)

    def replace_blueprint(text, version):
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version},
                                             "contentChanges": [{"text": text}]})
        return client.diagnostics(uri, version)

    partial = common + "print(slot.refs.ca)\n"
    assert replace_blueprint(partial, 2) == []
    choices = client.query("textDocument/completion", choose(uri, partial, 6, "refs.ca", True))
    assert {item["label"] for item in choices} == {"caption"}, choices
    blank = common + "print(slot.refs.)\n"
    assert replace_blueprint(blank, 3)
    choices = client.query("textDocument/completion", choose(uri, blank, 6, "refs.", True))
    assert {item["label"] for item in choices} == {"caption", "heading", "close", "self"}, choices
    indexed = common + 'print(view["ri\n'
    assert replace_blueprint(indexed, 4)
    choices = client.query("textDocument/completion", choose(uri, indexed, 6, '["ri', True))
    assert {item["label"] for item in choices} == {"right"}, choices
    signal = common + "print(slot.refs.close.)\n"
    assert replace_blueprint(signal, 8)
    choices = client.query("textDocument/completion", choose(uri, signal, 6, "close.", True))
    assert "pressed" in {item["label"] for item in choices}, choices
    signal = common + "print(slot.refs.caption.)\n"
    assert replace_blueprint(signal, 9)
    choices = client.query("textDocument/completion", choose(uri, signal, 6, "caption.", True))
    assert "pressed" not in {item["label"] for item in choices} and "nodes" in {item["label"] for item in choices}, choices
    literal_asset = 'import ui\nroot := ui.load("assets/alternate.ui")\nprint(root.refs.alternate)\n'
    assert replace_blueprint(literal_asset, 10) == []
    definition = client.query("textDocument/definition", choose(uri, literal_asset, 1, "alternate"))
    assert definition["range"]["start"]["line"] == 0, definition
    partial_path = 'import ui\nroot := ui.load("assets/HU\n'
    assert replace_blueprint(partial_path, 11)
    choices = client.query("textDocument/completion", choose(uri, partial_path, 1, "assets/HU", True))
    [asset_choice] = choices
    assert asset_choice["label"] == "HUD ζ.ui" and asset_choice["textEdit"]["newText"] == "HUD ζ.ui", choices
    assert replace_blueprint(literal_asset, 12) == []
    (assets / "alternate.ui").write_bytes((assets / "Quest card.ui").read_bytes())
    client.send("workspace/didChangeWatchedFiles", {"changes": [{"uri": (assets / "alternate.ui").as_uri(), "type": 2}]})
    assert client.diagnostics(uri, 12) == []
    definition = client.query("textDocument/definition", choose(uri, literal_asset, 2, "alternate"))
    assert definition is None, definition
    assert replace_blueprint(scoped_save, 13) == []
    after = choose(uri, scoped_save, 6, "after")
    assert client.query("textDocument/definition", after) is None
    old_references = scoped_save.replace("print(widgets.text(card.refs.after))", "print(card.refs.)")
    assert replace_blueprint(old_references, 14)
    completions = client.query("textDocument/completion", choose(uri, old_references, 6, "refs.", True))
    assert not {"left", "right", "coins"} & {item["label"] for item in completions}, completions

    named_nodes = common + "print(scene.nodes.)\n"
    assert replace_blueprint(named_nodes, 15)
    choices = client.query("textDocument/completion", choose(uri, named_nodes, 6, "nodes.", True))
    assert {item["label"] for item in choices} == {"left_panel", "coins"}, choices
    named_nodes = common + 'print(scene.nodes["right panel"].nodes.close_button.)\n'
    assert replace_blueprint(named_nodes, 16)
    choices = client.query("textDocument/completion", choose(uri, named_nodes, 6, "close_button.", True))
    names = {item["label"] for item in choices}
    assert {"pressed", "activate", "text", "set_text", "bounds"} <= names and "set_canvas" not in names, choices
    named_nodes = common + "print(scene.nodes.left_panel.nodes.caption_label.text)\n"
    assert replace_blueprint(named_nodes, 17) == []
    hover = client.query("textDocument/hover", choose(uri, named_nodes, 6, "text"))
    assert hover["contents"]["value"] == "text : string", hover
    definition = client.query("textDocument/definition", choose(uri, named_nodes, 6, "caption_label"))
    assert definition["uri"] == expected_uri, definition
    contents = client.query("blit/blueprintContents", {"uri": expected_uri}).splitlines()
    assert contents[definition["range"]["start"]["line"]].startswith("caption_label : LABEL"), contents
    named_nodes = common + "print(widgets.text(scene.nodes.same))\n"
    assert replace_blueprint(named_nodes, 18) == []
    definition = client.query("textDocument/definition", choose(uri, named_nodes, 6, "same"))
    assert definition is None, definition
    named_nodes = common + 'print(scene.nodes["right p\n'
    assert replace_blueprint(named_nodes, 19)
    [choice] = client.query("textDocument/completion", choose(uri, named_nodes, 6, "right p", True))
    assert choice["label"] == "right panel" and choice["textEdit"]["newText"] == "right panel", choice

    assert client.query("shutdown") is None
    client.send("exit")
    assert client.proc.wait(timeout=8) == 0
    assert not client.proc.stderr.read()

    with Client() as plain:
        plain.query("initialize", {"rootUri": root.as_uri(), "capabilities": {}})
        plain.send("initialized")
        plain.send("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "blit", "version": 1, "text": valid}})
        assert plain.diagnostics(uri, 1) == []
        direct = plain.query("textDocument/definition", target)
        assert direct["uri"] == (assets / "HUD ζ.ui").as_uri()
        plain.query("shutdown")
        plain.send("exit")
        assert plain.proc.wait(timeout=8) == 0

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
        assert {"x", "y", "move_toward", "dot"} <= choices.keys(), (expression, choices)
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
    choices = member_choices("rect.", 13)
    assert {"center", "contains", "intersection", "grow"} <= choices.keys() and "position" not in choices, choices
    choices = member_choices("color.", 14)
    assert {"from_hsv", "to_hsv", "lighten", "darken", "lerp"} <= choices.keys() and "a" not in choices, choices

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


with tempfile.TemporaryDirectory(prefix="blit component completion ") as temporary, Client() as client:
    root = Path(temporary).resolve()
    fixture = blit_run(root, "author.bl", """
import ui
import fs
import json
fs.write_text("fruit.blitdefs", json.encode({version := 1, id := "shared-fruit", enums := [
    {id := "shared-e", name := "SharedFruit", values := [{id := "gold", name := "GOLD", description := "Shared golden fruit"}]}
]}))
doc := {control := ui.control.PANEL, contract := {
    shared := [{path := "fruit.blitdefs", id := "shared-fruit"}],
    properties := [{id := "caption", name := "caption", type := "string", default := "Apple", description := "Displayed item name"},
                   {id := "choice", name := "choice", type := "enum", definition := "e1", default := "red"},
                   {id := "shared-choice", name := "shared_choice", type := "enum", definition := "shared-e", default := "gold"},
                   {id := "inventory", name := "inventory", type := "dict", definition := "d1", array := true, default := [{}]}],
    dictionaries := [{id := "d1", name := "Item", fields := [
        {id := "name", name := "name", type := "string", default := "Apple", description := "Inventory item name"},
        {id := "qty", name := "quantity", type := "number", default := 1}
    ]}],
    enums := [{id := "e1", name := "FruitType", description := "Fruit appearance", values := [{id := "red", name := "RED"}, {id := "green", name := "GREEN", description := "Green appearance"}]},
              {id := "e2", name := "OtherFruit", values := [{id := "red", name := "RED"}]}],
    signals := [{id := "selected", name := "selected", parameters := [{id := "name", name := "item", type := "string"}]}]
}}
ui.save_blueprint("card.ui", doc)
free(doc)
parent := {control := ui.control.VBOX, contract := {shared := [{path := "fruit.blitdefs", id := "shared-fruit"}]},
    children := [{component := "card.ui", properties := {name := "card"}}]}
ui.save_blueprint("parent.ui", parent)
free(parent)
""")
    assert fixture.returncode == 0 and not fixture.stderr, fixture
    client.query("initialize", {"rootUri": root.as_uri(), "capabilities": {}})
    client.send("initialized")
    uri = (root / "caller.bl").as_uri()
    base = 'import ui as widgets\ncard := widgets.load("card.ui")\n'
    source = base + 'print(widgets.get_property(card, "ca"))\n'
    client.send("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "blit", "version": 1, "text": source}})
    assert any(item["code"] == "BL3102" for item in client.diagnostics(uri, 1))
    choices = client.query("textDocument/completion", choose(uri, source, 2, '"ca', True))
    assert {item["label"] for item in choices} == {"caption"}, choices
    assert "string" in choices[0]["detail"] and "Displayed item name" in choices[0]["detail"]
    source = base + 'print(widgets.get_property(card, "caption"))\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2}, "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 2) == []
    hover = client.query("textDocument/hover", choose(uri, source, 2, "caption", False))
    assert "Displayed item name" in hover["contents"]["value"], hover
    source = base + 'print(widgets.enum_value(card, "FruitType", "G"))\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 3}, "contentChanges": [{"text": source}]})
    assert any(item["code"] == "BL3102" for item in client.diagnostics(uri, 3))
    choices = client.query("textDocument/completion", choose(uri, source, 2, '"G', True))
    assert {item["label"] for item in choices} == {"GREEN"}, choices
    source = base + 'event := widgets.component_signal(card, "selected")\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 4}, "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 4) == []
    hover = client.query("textDocument/hover", choose(uri, source, 2, "selected"))
    assert "signal selected(item : string)" in hover["contents"]["value"], hover
    source = base + 'data := widgets.get_property(card, "inventory")\nprint(data[0].na)\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 5}, "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 5) == []
    choices = client.query("textDocument/completion", choose(uri, source, 3, ".na", True))
    assert {item["label"] for item in choices} == {"name"}, choices
    source = source.replace(".na)", ".name)")
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 6}, "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 6) == []
    hover = client.query("textDocument/hover", choose(uri, source, 3, "name"))
    assert "Inventory item name" in hover["contents"]["value"], hover
    for version, source, line, fragment, expected in (
        (7, base + 'print(card.properties.ca)\n', 2, '.ca', {"caption"}),
        (8, base + 'print(card.properties.)\n', 2, 'properties.', {"caption", "choice", "inventory"}),
        (9, base + 'card.properties.ca = "Orange"\n', 2, '.ca', {"caption"}),
        (10, base + 'items := card.properties.inventory\nprint(items[0].na)\nfree(items)\n', 3, '.na', {"name"}),
        (11, base + 'parent := widgets.load("parent.ui")\nparent.nodes.card.properties.ca = "Orange"\n', 3, 'properties.ca', {"caption"}),
    ):
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version}, "contentChanges": [{"text": source}]})
        choices = client.query("textDocument/completion", choose(uri, source, line, fragment, True))
        assert expected <= {item["label"] for item in choices}, (version, choices)
    source = base + 'card.properties.caption = "Orange"\nprint(card.properties.caption)\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 12}, "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 12) == []
    for line in (2, 3):
        hover = client.query("textDocument/hover", choose(uri, source, line, "caption"))
        assert "string" in hover["contents"]["value"] and "Displayed item name" in hover["contents"]["value"], hover
    source = base + 'card.properties.caption = 17\nprint(card.properties.missing)\nprint(card.properties.inventory[0].name)\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 13}, "contentChanges": [{"text": source}]})
    warnings = client.diagnostics(uri, 13)
    assert all(any(message in item["message"] for item in warnings) for message in ("incompatible", "unknown public component property", "owned snapshot")), warnings
    source = base + 'items := card.properties.inventory\nprint(items[0].name)\nfree(items)\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 14}, "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 14) == []
    hover = client.query("textDocument/hover", choose(uri, source, 3, "name"))
    assert "Inventory item name" in hover["contents"]["value"], hover
    for version, source, line, fragment, expected in (
        (15, base + 'print(card.en)\n', 2, '.en', {"enums"}),
        (16, base + 'print(card.enums.)\n', 2, 'enums.', {"FruitType", "OtherFruit", "SharedFruit"}),
        (17, base + 'print(card.enums.Fru)\n', 2, '.Fru', {"FruitType"}),
        (18, base + 'print(card.enums.FruitType.)\n', 2, 'FruitType.', {"RED", "GREEN"}),
        (19, base + 'print(card.enums.FruitType.G)\n', 2, '.G', {"GREEN"}),
        (20, base + 'parent := widgets.load("parent.ui")\nprint(parent.nodes.card.enums.SharedFruit.)\n', 3, 'SharedFruit.', {"GOLD"}),
    ):
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version}, "contentChanges": [{"text": source}]})
        choices = client.query("textDocument/completion", choose(uri, source, line, fragment, True))
        assert expected <= {item["label"] for item in choices}, (version, choices)
    source = base + 'card.properties.choice = card.enums.FruitType.GREEN\nprint(card.enums.SharedFruit.GOLD)\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 21}, "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 21) == []
    for line, fragment, description in ((2, "FruitType", "Fruit appearance"), (2, "GREEN", "Green appearance"), (3, "GOLD", "Shared golden fruit")):
        hover = client.query("textDocument/hover", choose(uri, source, line, fragment))
        assert description in hover["contents"]["value"], hover
    source = base + 'print(card.enums.Unknown.RED)\nprint(card.enums.FruitType.MISSING)\ncard.properties.choice = card.enums.OtherFruit.RED\ncard.properties.choice = "unknown"\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 22}, "contentChanges": [{"text": source}]})
    warnings = client.diagnostics(uri, 22)
    assert len(warnings) == 4 and all(item["code"] == "BL3102" for item in warnings), warnings
    assert all(any(message in item["message"] for item in warnings) for message in ("unknown component enum", "unknown component enum member", "enum value is incompatible")), warnings
    source = base + 'apple := card.enums.OtherFruit.RED\ncard.properties.choice = apple\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 23}, "contentChanges": [{"text": source}]})
    assert any("enum value is incompatible" in item["message"] for item in client.diagnostics(uri, 23))
    for version, statement, diagnostic in (
        (24, "view := card.enums", "require a complete enum member"),
        (25, "view := card.enums.FruitType", "require a complete enum member"),
        (26, "card.enums.FruitType.GREEN = \"red\"", "read-only"),
    ):
        source = base + statement + "\n"
        client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": version}, "contentChanges": [{"text": source}]})
        assert any(diagnostic in item["message"] for item in client.diagnostics(uri, version))
    source = base + 'parent := widgets.load("parent.ui")\nparent.nodes.card.properties.shared_choice = parent.enums.SharedFruit.GOLD\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 27}, "contentChanges": [{"text": source}]})
    assert client.diagnostics(uri, 27) == []
    source = base + 'card.properties.shared_choice = card.enums.FruitType.RED\nwidgets.set_property(card, "choice", widgets.enum_value(card, "SharedFruit", "GOLD"))\n'
    client.send("textDocument/didChange", {"textDocument": {"uri": uri, "version": 28}, "contentChanges": [{"text": source}]})
    warnings = client.diagnostics(uri, 28)
    assert len(warnings) == 2 and all("enum value is incompatible" in item["message"] for item in warnings), warnings
    client.query("shutdown")
    client.send("exit")
    assert client.proc.wait(timeout=8) == 0


rejected = subprocess.run([BINARY, "--stdio"], input=b"Content-Length: 9000000\r\n\r\n",
                          capture_output=True, timeout=8)
assert rejected.returncode == 1 and not rejected.stdout and b"protocol message" in rejected.stderr

print("LSP protocol, source overlays, scoped blueprint navigation, rename, completion, and formatting verified")
