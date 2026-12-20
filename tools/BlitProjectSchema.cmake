# Share the public manifest schema URL between the CLI and the editor package.
option(BLIT_RELEASE_BUILD "Pin generated project manifests to the SDK's release tag" OFF)
set(blit_project_root "${CMAKE_CURRENT_LIST_DIR}/..")
if(BLIT_RELEASE_BUILD)
    if(NOT DEFINED PROJECT_VERSION)
        file(STRINGS "${blit_project_root}/CMakeLists.txt" blit_project_declaration REGEX "^project\\(Blit VERSION ")
        string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" PROJECT_VERSION "${blit_project_declaration}")
    endif()
    if(NOT PROJECT_VERSION OR (DEFINED BLIT_RELEASE_TAG AND NOT BLIT_RELEASE_TAG STREQUAL "v${PROJECT_VERSION}"))
        message(FATAL_ERROR "The Blit release tag must match the SDK version")
    endif()
    set(blit_project_schema_ref "v${PROJECT_VERSION}")
else()
    # Update this pin when the checked-in project schema changes.
    set(blit_project_schema_ref "fa832928f2aebd9c3bc253d5e3b00b782356807c")
endif()
set(blit_project_schema_url
    "https://raw.githubusercontent.com/Shmellyorc/Blit/${blit_project_schema_ref}/schemas/blit.project.schema.json")

# The exact URL is registered for explicit references. The bundled association
# still serves manifests that omit the $schema field.
configure_file("${blit_project_root}/editors/vscode/package.json" "${blit_vscode_manifest}" @ONLY)
