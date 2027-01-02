"""Replay identical source-free projects under all three backend selections."""

import json
from pathlib import Path
import shutil
import sys
import tempfile

from native_backends import outcome, run


SCRIPTS = (
    "numeric", "math", "strings", "concatenation", "arrays", "dictionaries", "packed_records", "value_display", "switch",
    "defaults", "closures", "errors", "defer", "coroutines", "signals", "camera", "game_values",
    "signal_lifetime", "native_integer", "native_motion", "grid", "checked_binary", "save_compact", "spatial",
    "temporary_collections", "dictionary_literal_keys", "reverse_iteration", "ninepatch",
)
SCENES = ("shared", "signal_receiver", "signal_registrar")


def main(blit):
    fixtures = Path(__file__).resolve().parent
    sources = fixtures / "scripts"
    with tempfile.TemporaryDirectory(prefix="blit-backend-semantics-") as directory:
        root = Path(directory)
        imports = []
        for index, name in enumerate(SCRIPTS):
            shutil.copyfile(sources / f"{name}.bl", root / f"{name}.bl")
            imports.append(f'import "{name}.bl" as module_{index}\n')
        for name in ("enum_defaults", "enum_defaults_data", "enum_conversion", "enum_conversion_other",
                     "enum_dictionary_keys", "enum_dictionary_ores",
                     "receiver_main", "receiver_types", "receiver_scene",
                     "default_parameters", "default_parameters_button"):
            shutil.copyfile(fixtures / "modules" / f"{name}.bl", root / f"{name}.bl")
        imports.extend(('import "enum_defaults.bl" as enum_defaults\n',
                        'import "enum_conversion.bl" as enum_conversion\n',
                        'import "enum_dictionary_keys.bl" as enum_dictionary_keys\n',
                        'import "receiver_main.bl" as receiver_main\n',
                        'import "default_parameters.bl" as default_parameters\n'))
        scenes = root / "scenes"
        scenes.mkdir()
        for name in SCENES:
            shutil.copyfile(sources / "scenes" / f"{name}.bl", scenes / f"{name}.bl")
        entry = root / "main.bl"
        entry.write_text("".join(imports) + 'print("shared backend semantics verified")\n', encoding="utf-8")
        manifest = {"name": "Backend regression", "id": "blit.regression", "version": "0.2.0",
                    "scripts": [f"scenes/{name}.bl" for name in SCENES] + ["receiver_scene.bl"]}
        (root / "publish.json").write_text(json.dumps(manifest), encoding="utf-8")
        packages = []
        for backend in ("vm", "jit", "aot"):
            shipped = run(blit, "build", "--backend", backend, entry, cwd=root)
            assert shipped.returncode == 0 and not shipped.stderr, shipped
            packages.append(Path(shipped.stdout.strip()))
        for path in root.rglob("*.bl"):
            path.unlink()
        reference = run(packages[0], "--blit-virtual-time", cwd=root)
        assert reference.returncode == 0 and not reference.stderr, reference
        assert "string concatenation verified\n" in reference.stdout, reference
        assert "enum defaults verified\n" in reference.stdout, reference
        assert "enum conversion verified\n" in reference.stdout, reference
        assert "enum dictionary keys verified\n" in reference.stdout, reference
        assert "receiver methods verified\n" in reference.stdout, reference
        assert "default parameters verified\n" in reference.stdout, reference
        assert "temporary collection lifetimes verified\n" in reference.stdout, reference
        assert "dictionary literal keys verified\n" in reference.stdout, reference
        assert "reverse iteration verified\n" in reference.stdout, reference
        assert "native ninepatch values verified\n" in reference.stdout, reference
        assert reference.stdout.endswith("shared backend semantics verified\n"), reference
        for backend, player in zip(("MIR", "generated C"), packages[1:]):
            result = run(player, "--blit-virtual-time", cwd=root)
            assert outcome(result) == outcome(reference), (backend, result, reference)

        standalone = root / "defaults-only"
        standalone.mkdir()
        entry = standalone / "main.bl"
        entry.write_text("""fn score(value : int = 6) -> int return value + 1 end
print(score(), score(8))
""", encoding="utf-8")
        shipped = run(blit, "build", "--backend", "aot", entry, cwd=standalone)
        assert shipped.returncode == 0 and not shipped.stderr, shipped
        entry.unlink()
        assert outcome(run(Path(shipped.stdout.strip()), cwd=standalone)) == (0, "7 9\n", "")
        # An explicit package must also work when no body has a native result type.
        entry.write_text('fn label(text : string = "ready") -> string return text end\nprint(label())\n',
                         encoding="utf-8")
        shipped = run(blit, "build", "--backend", "aot", entry, cwd=standalone)
        assert shipped.returncode == 0 and not shipped.stderr, shipped
        entry.unlink()
        assert outcome(run(Path(shipped.stdout.strip()), cwd=standalone)) == (0, "ready\n", "")
    print(f"{len(SCRIPTS) + 5} shared semantic fixtures verified in VM, MIR, and generated C packages")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
