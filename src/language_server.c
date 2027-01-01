#include "language_server.h"
#include "asset_paths.h"
#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { OPEN_DOCUMENT_LIMIT = 256 };

static bool equals(Text text, const char *name)
{
    return text_equal(text, text_from_cstr(name));
}

Source lsp_source(const EditorDocument *doc)
{
    Text text = value_string_text(doc->text);
    return (Source){.path = doc->path, .data = text.data, .length = text.length};
}

static char *document_path(Text uri)
{
    char *path = editor_uri_path(uri);
    char *real = path ? path_real(path, false) : NULL;
    if (real) {
        free(path);
        return real;
    }
    return path;
}

static EditorDocument *find_path(LanguageServer *server, const char *path)
{
    for (size_t i = 0; i < server->count; ++i) {
        if (strcmp(server->data[i].path, path) == 0) {
            return &server->data[i];
        }
    }
    return NULL;
}

EditorDocument *lsp_document(LanguageServer *server, Text uri)
{
    char *path = document_path(uri);
    EditorDocument *doc = path ? find_path(server, path) : NULL;
    free(path);
    return doc;
}

static bool overlay_document(void *context, const char *path, Text *result)
{
    EditorDocument *doc = find_path(context, path);
    if (!doc) {
        return false;
    }
    *result = value_string_text(doc->text);
    return true;
}

bool lsp_compile(LanguageServer *server, const char *path, bool analyze, Program *program, Diagnostic *diag)
{
    program->analyze = analyze;
    program->overlay = (ProgramOverlay){overlay_document, server};
    // An edited document can be an imported module.
    return program_load(program, path, server->root, diag) && program_compile_modules(program, diag);
}

typedef struct {
    LanguageServer *server;
    const Source *source;
} EditorOverride;

static bool overlay_override(void *context, const char *path, Text *result)
{
    const EditorOverride *override = context;
    if (strcmp(path, override->source->path) == 0) {
        *result = (Text){override->source->data, override->source->length};
        return true;
    }
    return overlay_document(override->server, path, result);
}

bool lsp_compile_override(LanguageServer *server, const Source *source, Program *program, Diagnostic *diag)
{
    EditorOverride override = {server, source};
    program->analyze = true;
    program->overlay = (ProgramOverlay){overlay_override, &override};
    bool ok = program_load(program, source->path, server->root, diag) && program_compile_modules(program, diag);
    program->overlay = (ProgramOverlay){0};
    return ok;
}

static void doc_destroy(EditorDocument *doc)
{
    free(doc->path);
    value_release(doc->uri);
    value_release(doc->text);
}

static void diagnostic_code(WireOutput *out, const Diagnostic *diag, const Source *source)
{
    bool own = diag->source && strcmp(diag->source->path, source->path) == 0;
    wire_raw(out, "{\"range\":");
    editor_range(out, source, own ? diag->span : (Span){0});
    wire_raw(out, diag->warning ? ",\"severity\":2" : ",\"severity\":1");
    wire_raw(out, ",\"source\":\"blit\",\"code\":");
    wire_cstr(out, diag->code);
    wire_raw(out, ",\"message\":");
    if (diag->help) {
        char message[1024];
        snprintf(message, sizeof message, "%s\n%s", diag->message, diag->help);
        wire_cstr(out, message);
    } else {
        wire_cstr(out, diag->message);
    }
    wire_raw(out, ",\"relatedInformation\":[");
    bool related = false;
    if (diag->source && !own) {
        wire_raw(out, "{\"location\":");
        editor_location(out, diag->source, diag->span);
        wire_raw(out, ",\"message\":\"Error in an imported source file\"}");
        related = true;
    }
    for (size_t i = 0; i < diag->note_count; ++i) {
        DiagnosticNote note = diag->notes[i];
        wire_raw(out, related ? ",{\"location\":" : "{\"location\":");
        editor_location(out, note.source, note.span);
        wire_raw(out, ",\"message\":");
        wire_cstr(out, note.message);
        wire_raw(out, "}");
        related = true;
    }
    wire_raw(out, "]}");
}

char *lsp_asset_location(const Program *program, const SemanticReference *reference)
{
    const NativeAssetPath *path = reference->asset_path;
    char *location = NULL;
    errno = 0;
    if (path->flags & ASSET_PATH_FILE) {
        location = asset_path_resolve(path, program->root, reference->asset_root, reference->name, false);
    }
    if (!location && (path->flags & ASSET_PATH_DIRECTORY)) {
        location = asset_path_resolve(path, program->root, reference->asset_root, reference->name, true);
    }
    return location;
}

typedef struct {
    char *path;
    unsigned kind;
} AssetOutput;

typedef struct {
    AssetOutput *data;
    size_t count, capacity;
    bool collected;
} AssetOutputs;

static int compare_outputs(const void *left, const void *right)
{
    const AssetOutput *a = left, *b = right;
    int order = strcmp(a->path, b->path);
    return order ? order : (int)a->kind - (int)b->kind;
}

static void collect_asset_outputs(AssetOutputs *outputs, const Program *program)
{
    for (size_t i = 0; i < program->references.count; ++i) {
        const SemanticReference *write = program->references.data + i;
        if (!write->asset_path || !(write->asset_path->flags & ASSET_PATH_OUTPUT)) continue;
        unsigned kinds = write->asset_path->flags;
        for (unsigned kind = ASSET_PATH_FILE; kind <= ASSET_PATH_DIRECTORY; kind <<= 1) {
            if (!(kinds & kind)) continue;
            char *path = asset_path_destination(write->asset_path, program->root, write->asset_root,
                                                write->name, kind == ASSET_PATH_DIRECTORY);
            if (path && !VECTOR_PUSH(outputs, ((AssetOutput){path, kind}))) free(path);
        }
    }
    if (outputs->count > 1) qsort(outputs->data, outputs->count, sizeof *outputs->data, compare_outputs);
    outputs->collected = true;
}

static bool missing_local_asset(const Program *program, const SemanticReference *reference, AssetOutputs *outputs)
{
    const NativeAssetPath *path = reference->asset_path;
    if (!(path->flags & ASSET_PATH_REQUIRE_LOCAL) || !reference->name.length) return false;
    char *location = lsp_asset_location(program, reference);
    bool missing = !location && (errno == ENOENT || errno == ENOTDIR);
    free(location);
    if (!missing) return false;
    bool directory = !(path->flags & ASSET_PATH_FILE);
    unsigned kind = directory ? ASSET_PATH_DIRECTORY : ASSET_PATH_FILE;
    char *expected = asset_path_destination(path, program->root, reference->asset_root, reference->name, directory);
    if (!expected) return true;
    if (!outputs->collected) collect_asset_outputs(outputs, program);
    AssetOutput key = {expected, kind};
    missing = !outputs->count || !bsearch(&key, outputs->data, outputs->count, sizeof key, compare_outputs);
    free(expected);
    return missing;
}

static bool already_published(const PublishedImports *imports, const char *path)
{
    for (size_t i = 0; i < imports->count; ++i) {
        if (!strcmp(imports->data[i], path)) return true;
    }
    return false;
}

static void log_load_error(const Diagnostic *diag)
{
    char *message = wire_diagnostic_message(diag, source_position(diag->source, diag->span.start), false);
    if (!message) return;
    WireOutput out = {0};
    wire_raw(&out, "{\"jsonrpc\":\"2.0\",\"method\":\"window/logMessage\",\"params\":{\"type\":4,\"message\":");
    wire_cstr(&out, message);
    wire_raw(&out, "}}");
    wire_send(stdout, &out);
    free(message);
}

static void begin_publish(WireOutput *out)
{
    wire_raw(out, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
}

// Closed dependencies have no document version. Publish one complete set per URI,
// even when several open documents import the same file.
static bool publish_import(LanguageServer *server, const Source *source, const Diagnostics *errors,
                           const Diagnostic *last)
{
    if (find_path(server, source->path) || already_published(&server->imports, source->path)) return true;
    char *path = path_combine(source->path, (Text){0});
    if (!path || !VECTOR_PUSH(&server->imports, path)) {
        free(path);
        return false;
    }
    WireOutput out = {0};
    begin_publish(&out);
    editor_write_uri(&out, path);
    wire_raw(&out, ",\"diagnostics\":[");
    bool comma = false;
    for (size_t i = 0; i <= errors->count; ++i) {
        const Diagnostic *error = i < errors->count ? &errors->data[i] : last;
        if (error->source != source) continue;
        if (comma) wire_raw(&out, ",");
        diagnostic_code(&out, error, source);
        comma = true;
    }
    wire_raw(&out, "]}}");
    return wire_send(stdout, &out);
}

// Check literal scene loads without executing the caller. Use the same
// project root and open overlays as normal imports. Only walk explicit loads
// from the current compilation, so cycles cannot recurse through scenes.
static bool check_scene(LanguageServer *server, const Program *caller, const SemanticReference *ref,
                        PublishedImports *checked)
{
    if (ref->asset_path != native_asset_path(NATIVE_SCENE_ADD, 0) &&
        ref->asset_path != native_asset_path(NATIVE_SCENE_REPLACE, 1)) return true;
    char *path = lsp_asset_location(caller, ref);
    if (!path) return true;
    if (find_path(server, path) || already_published(checked, path)) {
        free(path);
        return true;
    }
    if (!VECTOR_PUSH(checked, path)) {
        free(path);
        return false;
    }
    Program scene = {.collect_import_errors = true};
    Diagnostic diag = {0};
    const Symbol *callbacks[SCENE_CALLBACK_COUNT] = {0};
    if (lsp_compile(server, path, false, &scene, &diag)) {
        program_scene_callbacks(&scene, scene.entry, callbacks, &diag);
    }
    bool ok = true;
    const Diagnostics *errors = &scene.import_errors;
    for (size_t i = 0; i <= errors->count; ++i) {
        const Diagnostic *error = i < errors->count ? &errors->data[i] : &diag;
        if (error->source && !publish_import(server, error->source, errors, &diag)) ok = false;
    }
    program_destroy(&scene);
    return ok;
}

static bool publish(LanguageServer *server, EditorDocument *doc, bool clear, bool log_errors,
                    PublishedImports *checked)
{
    WireOutput out = {0};
    begin_publish(&out);
    wire_string(&out, value_string_text(doc->uri));
    if (!clear) {
        wire_raw(&out, ",\"version\":");
        wire_int(&out, doc->version);
    }
    wire_raw(&out, ",\"diagnostics\":[");
    if (!clear) {
        Program program = {.analyze_assets = true, .collect_import_errors = true};
        Diagnostic diag = {0};
        Source source = lsp_source(doc);
        bool complete = lsp_compile(server, doc->path, true, &program, &diag);
        // Call recovery may suppress the original syntax error during completion.
        doc->syntax_error = diag.source && diag.code && !strncmp(diag.code, "BL1", 3) &&
            !strcmp(diag.source->path, doc->path) ? diag.span.start : SIZE_MAX;
        AssetOutputs outputs = {0};
        bool comma = false;
        for (size_t i = 0; i < program.warnings.count; ++i) {
            const Diagnostic *warning = &program.warnings.data[i];
            if (warning->source && strcmp(warning->source->path, doc->path) == 0) {
                if (comma) {
                    wire_raw(&out, ",");
                }
                diagnostic_code(&out, warning, &source);
                comma = true;
            }
        }
        for (size_t i = 0; complete && i < program.references.count; ++i) {
            const SemanticReference *ref = program.references.data + i;
            if (ref->asset_path && ref->asset_path->base == ASSET_PATH_SCENE &&
                !check_scene(server, &program, ref, checked)) out.failed = true;
            if (ref->asset_path && !strcmp(ref->source->path, doc->path) && missing_local_asset(&program, ref, &outputs)) {
                Diagnostic missing = {0};
                diagnostic_set(&missing, ref->source, ref->span, "BL3101", "local asset path does not exist");
                missing.warning = true;
                if (comma) wire_raw(&out, ",");
                diagnostic_code(&out, &missing, &source);
                comma = true;
            }
        }
        const Diagnostics *errors = &program.import_errors;
        for (size_t i = 0; i <= errors->count; ++i) {
            const Diagnostic *error = i < errors->count ? &errors->data[i] : &diag;
            if (!error->code) continue;
            if (error->source) {
                if (!program.entry && log_errors) log_load_error(error);
                if (strcmp(error->source->path, doc->path)) {
                    if (!publish_import(server, error->source, errors, &diag)) out.failed = true;
                    continue;
                }
            }
            if (comma) wire_raw(&out, ",");
            diagnostic_code(&out, error, &source);
            comma = true;
        }
        for (size_t i = 0; i < outputs.count; ++i) free(outputs.data[i].path);
        free(outputs.data);
        program_destroy(&program);
    }
    wire_raw(&out, "]}}");
    return wire_send(stdout, &out);
}

static bool retire_imports(LanguageServer *server, PublishedImports previous)
{
    bool ok = true;
    for (size_t i = 0; i < previous.count; ++i) {
        char *path = previous.data[i];
        if (server && !find_path(server, path) && !already_published(&server->imports, path)) {
            WireOutput out = {0};
            begin_publish(&out);
            editor_write_uri(&out, path);
            wire_raw(&out, ",\"diagnostics\":[]}}");
            if (!wire_send(stdout, &out)) ok = false;
        }
        free(path);
    }
    free(previous.data);
    return ok;
}

// Keep diagnostics live while typing. Only copy load failures to Output on open and save.
static bool publish_open_documents(LanguageServer *server, const EditorDocument *report)
{
    PublishedImports previous = server->imports;
    server->imports = (PublishedImports){0};
    PublishedImports checked = {0};
    bool ok = true;
    for (size_t i = 0; ok && i < server->count; ++i) {
        ok = publish(server, &server->data[i], false, &server->data[i] == report, &checked);
    }
    retire_imports(NULL, checked);
    return retire_imports(ok ? server : NULL, previous) && ok;
}

static bool doc_open(LanguageServer *server, Heap *heap, Value doc)
{
    Value uri = wire_get(heap, doc, "uri");
    Value text = wire_get(heap, doc, "text");
    int64_t version;
    if (server->count == OPEN_DOCUMENT_LIMIT || value_type(uri) != TYPE_STRING ||
        value_type(text) != TYPE_STRING || !value_as_integer(wire_get(heap, doc, "version"), &version)) {
        return true;
    }
    char *path = document_path(value_string_text(uri));
    if (!path) {
        return true;
    }
    if (find_path(server, path)) {
        free(path);
        return true;
    }
    if (!VECTOR_PUSH(server, ((EditorDocument){path, uri, text, version, SIZE_MAX}))) {
        free(path);
        return false;
    }
    value_retain(uri);
    value_retain(text);
    return publish_open_documents(server, &server->data[server->count - 1]);
}

static bool doc_change(LanguageServer *server, Heap *heap, EditorDocument *doc, Value identifier, Value params)
{
    int64_t version;
    Value changes = wire_get(heap, params, "contentChanges");
    size_t count = wire_count(heap, changes);
    if (!count || !value_as_integer(wire_get(heap, identifier, "version"), &version) ||
        version <= doc->version) {
        return true;
    }
    Value change = wire_at(heap, changes, count - 1);
    Value text = wire_get(heap, change, "text");
    if (value_type(text) != TYPE_STRING || wire_get(heap, change, "range").kind == VALUE_DICT) {
        return true;
    }
    value_retain(text);
    value_release(doc->text);
    doc->text = text;
    doc->version = version;
    return publish_open_documents(server, NULL);
}

static bool notification(LanguageServer *server, Heap *heap, Text method, Value params)
{
    if (equals(method, "workspace/didChangeConfiguration")) {
        Value settings = wire_get(heap, params, "settings");
        Value blit = wire_get(heap, settings, "blit");
        Value completion = wire_get(heap, blit, "completion");
        Value enabled = wire_get(heap, completion, "functionArguments");
        if (enabled.kind == VALUE_BOOL) server->function_argument_placeholders = enabled.as.boolean;
        return true;
    }
    if (equals(method, "workspace/didChangeWatchedFiles")) {
        return publish_open_documents(server, NULL);
    }
    Value identifier = wire_get(heap, params, "textDocument");
    if (equals(method, "textDocument/didOpen")) {
        return doc_open(server, heap, identifier);
    }
    Text uri = wire_text(wire_get(heap, identifier, "uri"));
    EditorDocument *doc = lsp_document(server, uri);
    if (!doc) {
        return true;
    }
    if (equals(method, "textDocument/didClose")) {
        if (!publish(server, doc, true, false, NULL)) {
            return false;
        }
        doc_destroy(doc);
        *doc = server->data[--server->count];
        return publish_open_documents(server, NULL);
    }
    if (equals(method, "textDocument/didChange")) {
        return doc_change(server, heap, doc, identifier, params);
    }
    return !equals(method, "textDocument/didSave") || publish_open_documents(server, doc);
}

static void response(WireOutput *output, Value id)
{
    wire_raw(output, "{\"jsonrpc\":\"2.0\",\"id\":");
    int64_t integer;
    if (value_type(id) == TYPE_STRING) {
        wire_string(output, value_string_text(id));
    } else if (value_as_integer(id, &integer)) {
        wire_int(output, integer);
    } else {
        wire_raw(output, "null");
    }
}

static bool send_error(Value id, int code, const char *message)
{
    WireOutput out = {0};
    response(&out, id);
    wire_raw(&out, ",\"error\":{\"code\":");
    wire_int(&out, code);
    wire_raw(&out, ",\"message\":");
    wire_cstr(&out, message);
    wire_raw(&out, "}}");
    return wire_send(stdout, &out);
}

static bool initialize(LanguageServer *server, Heap *heap, Value params, Value id)
{
    Text uri = wire_text(wire_get(heap, params, "rootUri"));
    if (!uri.length) {
        Value folders = wire_get(heap, params, "workspaceFolders");
        uri = wire_text(wire_get(heap, wire_at(heap, folders, 0), "uri"));
    }
    char *root = editor_uri_path(uri);
    if (root) {
        server->root = path_real(root, true);
        free(root);
    }
    if (uri.length && !server->root) {
        return send_error(id, -32602, "workspace root must be an existing local directory");
    }
    Value options = wire_get(heap, params, "initializationOptions");
    Value builtins = wire_get(heap, options, "builtinDocuments");
    server->builtin_documents = builtins.kind == VALUE_BOOL && builtins.as.boolean;
    Value enabled = wire_get(heap, options, "functionArgumentPlaceholders");
    server->function_argument_placeholders = enabled.kind == VALUE_BOOL && enabled.as.boolean;
    Value capabilities = wire_get(heap, params, "capabilities");
    Value documents = wire_get(heap, capabilities, "textDocument");
    Value completion = wire_get(heap, documents, "completion");
    Value item = wire_get(heap, completion, "completionItem");
    Value snippets = wire_get(heap, item, "snippetSupport");
    server->snippet_support = snippets.kind == VALUE_BOOL && snippets.as.boolean;
    Value path_command = wire_get(heap, options, "assetPathCompletionCommand");
    if (wire_text(path_command).length) {
        value_retain(path_command);
        server->asset_path_completion_command = path_command;
    }
    server->initialized = true;
    WireOutput out = {0};
    response(&out, id);
    wire_raw(&out, ",\"result\":{\"serverInfo\":{\"name\":\"Blit Language Server\"},\"capabilities\":{"
                   "\"positionEncoding\":\"utf-16\",\"textDocumentSync\":{\"openClose\":true,\"change\":1,\"save\":true},"
                   "\"hoverProvider\":true,\"definitionProvider\":true,\"referencesProvider\":true,"
                   "\"renameProvider\":{\"prepareProvider\":true},\"documentFormattingProvider\":true,"
                   "\"codeActionProvider\":{\"codeActionKinds\":[\"quickfix\"]},"
                   "\"completionProvider\":{\"triggerCharacters\":[\".\",\"/\",\"\\\"\",\",\",\"=\"]},"
                   "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]}}}}");
    return wire_send(stdout, &out);
}

static bool dispatch(LanguageServer *server, Heap *heap, Value root, bool *exit)
{
    Text method = wire_text(wire_get(heap, root, "method"));
    Text version = wire_text(wire_get(heap, root, "jsonrpc"));
    Value id = wire_get(heap, root, "id");
    Value params = wire_get(heap, root, "params");
    int64_t id_value;
    bool request = value_type(id) == TYPE_STRING || value_as_integer(id, &id_value);
    if (!equals(version, "2.0") || !method.length || (id.kind != VALUE_NIL && !request)) {
        return send_error((Value){.kind = VALUE_NIL}, -32600, "invalid JSON-RPC request");
    }
    if (equals(method, "exit")) {
        *exit = true;
        return true;
    }
    if (equals(method, "initialize") && !server->initialized && request) {
        return initialize(server, heap, params, id);
    }
    if (!server->initialized || server->shutdown) {
        return !request || send_error(id, server->shutdown ? -32600 : -32002,
                                      server->shutdown ? "server has shut down" : "server is not initialized");
    }
    if (!request) {
        return notification(server, heap, method, params);
    }
    WireOutput out = {0};
    response(&out, id);
    wire_raw(&out, ",\"result\":");
    if (equals(method, "shutdown")) {
        server->shutdown = true;
        wire_raw(&out, "null");
    } else if (equals(method, "blit/builtinReference")) {
        WireOutput markdown = {0};
        bool found = lsp_builtin_reference(wire_text(wire_get(heap, params, "type")), &markdown);
        if (!found || markdown.failed) {
            string_builder_destroy(&markdown.builder);
            string_builder_destroy(&out.builder);
            return send_error(id, found ? -32603 : -32602, found ? "cannot build reference" : "unknown built-in type");
        }
        wire_string(&out, string_text(markdown.builder.string));
        string_builder_destroy(&markdown.builder);
    } else {
        Value object = wire_get(heap, params, "textDocument");
        Text uri = wire_text(wire_get(heap, object, "uri"));
        const EditorDocument *doc = lsp_document(server, uri);
        const char *error = NULL;
        bool handled = lsp_feature(server, doc, method, heap, params, &out, &error);
        if (!handled && equals(method, "textDocument/codeAction")) {
            handled = true;
            if (doc) lsp_code_actions(server, doc, heap, params, &out);
            else error = "text document must be open in the language server";
        }
        if (!handled || error) {
            string_builder_destroy(&out.builder);
            return send_error(id, handled ? -32602 : -32601, error ? error : "method not found");
        }
    }
    wire_raw(&out, "}");
    return wire_send(stdout, &out);
}

int blit_cli(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--builtin") == 0) {
        WireOutput markdown = {0};
        bool found = lsp_builtin_reference(text_from_cstr(argv[2]), &markdown);
        if (found && !markdown.failed) {
            Text contents = string_text(markdown.builder.string);
            size_t written = fwrite(contents.data, 1, contents.length, stdout);
            string_builder_destroy(&markdown.builder);
            return written == contents.length ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        string_builder_destroy(&markdown.builder);
        fputs(found ? "cannot build reference\n" : "unknown built-in type\n", stderr);
        return EXIT_FAILURE;
    }
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        fputs("Usage: blitls [--stdio]\n"
              "       blitls --builtin TYPE\n"
              "Run the language server over standard input and output or print a built-in API reference.\n", stdout);
        return EXIT_SUCCESS;
    }
    if (argc != 1 && (argc != 2 || strcmp(argv[1], "--stdio") != 0)) {
        fputs("Usage: blitls [--stdio]\n       blitls --builtin TYPE\n", stderr);
        return 2;
    }
    if (!wire_binary_stdio()) {
        fputs("cannot initialize the language server's standard streams\n", stderr);
        return EXIT_FAILURE;
    }
    LanguageServer server = {0};
    char *buffer = NULL;
    size_t capacity = 0;
    bool exit = false;
    while (!exit) {
        Text message;
        WireStatus read = wire_read(stdin, &buffer, &capacity, &message);
        if (read != WIRE_MESSAGE) {
            if (read != WIRE_EOF) {
                fputs("cannot read a complete protocol message\n", stderr);
            }
            break;
        }
        Heap heap = {0};
        Value request;
        size_t offset;
        const char *error = json_parse(&heap, message, 0, (AllocationSite){0}, &request, &offset);
        bool ok = error ? send_error((Value){.kind = VALUE_NIL}, -32700, "invalid JSON") :
                          dispatch(&server, &heap, request, &exit);
        if (!error) {
            value_release(request);
        }
        heap_destroy(&heap);
        if (!ok) {
            break;
        }
    }
    for (size_t i = 0; i < server.count; ++i) {
        doc_destroy(&server.data[i]);
    }
    retire_imports(NULL, server.imports);
    free(server.data);
    free(server.root);
    value_release(server.asset_path_completion_command);
    free(buffer);
    return exit && server.shutdown ? EXIT_SUCCESS : EXIT_FAILURE;
}
