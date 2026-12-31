# Share the public manifest schema URL between the CLI and the editor package.
option(BLIT_RELEASE_BUILD "Validate the SDK release tag against the project version" OFF)
set(blit_project_root "${CMAKE_CURRENT_LIST_DIR}/..")
if(BLIT_RELEASE_BUILD)
    if(NOT DEFINED PROJECT_VERSION)
        file(STRINGS "${blit_project_root}/CMakeLists.txt" blit_project_declaration REGEX "^project\\(Blit VERSION ")
        string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" PROJECT_VERSION "${blit_project_declaration}")
    endif()
    if(NOT PROJECT_VERSION OR (DEFINED BLIT_RELEASE_TAG AND NOT BLIT_RELEASE_TAG STREQUAL "v${PROJECT_VERSION}"))
        message(FATAL_ERROR "The Blit release tag must match the SDK version")
    endif()
endif()
set(blit_project_schema_url
    "https://raw.githubusercontent.com/Shmellyorc/Blit/main/schemas/blit.project.schema.json")

# The exact URL is registered for explicit references. The bundled association
# still serves manifests that omit the $schema field.
configure_file("${blit_project_root}/editors/vscode/package.json" "${blit_vscode_manifest}" @ONLY)
