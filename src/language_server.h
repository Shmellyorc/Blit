#ifndef BLIT_LANGUAGE_SERVER_H
#define BLIT_LANGUAGE_SERVER_H

#include "editor.h"
#include "program.h"

typedef struct {
    char *path;
    Value uri;
    Value text;
    int64_t version;
} EditorDocument;

typedef struct {
    EditorDocument *data;
    size_t count;
    size_t capacity;
    char *root;
    Value asset_path_completion_command;
    bool blueprint_documents;
    bool builtin_documents;
    bool initialized;
    bool shutdown;
} LanguageServer;

Source lsp_source(const EditorDocument *doc);
EditorDocument *lsp_document(LanguageServer *server, Text uri);
bool lsp_compile(LanguageServer *server, const char *path, bool analyze, Program *program, Diagnostic *diag);
bool lsp_compile_override(LanguageServer *server, const Source *source, Program *program, Diagnostic *diag);
char *lsp_asset_location(const Program *program, const SemanticReference *reference);
bool lsp_feature(LanguageServer *server, const EditorDocument *doc, Text method,
                 Heap *heap, Value params, WireOutput *output, const char **error);
bool lsp_builtin_reference(Text name, WireOutput *markdown);

#endif
