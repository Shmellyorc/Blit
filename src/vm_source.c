#include "vm.h"

int vm_run_source(const Program *program, FILE *output, FILE *errors, const VmOptions *options)
{
    VmOptions development = *options;
    development.source_scene_loader = program_stage_scene;
    return vm_run(program, output, errors, &development);
}
