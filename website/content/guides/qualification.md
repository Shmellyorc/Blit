## Build and test

### Run a quick compiler check

If you already built `build-release`, run just the frontend and bytecode tests from the repository root. Look for two passing tests. For a fresh checkout, build first using the commands below.

```sh
ctest --test-dir build-release -R '^(frontend|bytecode)$' --output-on-failure
```

### Build the SDK and run the full suite

## Blit 0.1.0 platform evidence

### Identify your test machine

The table below records a past release. Use these checks to collect fresh observations for your own report. Start with the OS and architecture of your running Blit process.

```blit
import system

print(system.platform())
print(system.architecture())
```

### Record the display

Run in a graphical session. Display names and sizes depend on your machine.

```blit
import monitor

id := monitor.primary()
if id != nil then
    print(monitor.name(id), monitor.size(id))
end
```

### List available graphics tests

Run this in a configured checkout. `-N` lists tests without executing them. An empty listing means this build has no tests with that label.

```sh
ctest --test-dir build-release -N -L gpu
```

### Historical results

## Performance workload

### Establish a baseline

From the repository root, run the bundled simulation on the interpreter. The script checks its own results and prints the checksum `1938039632`. Keep the profiler report for comparison.

```sh
blitprof --no-jit --output vm.json tests/benchmarks/native_simulation.bl
```

### Repeat with JIT requested

Use the same input. Verify the checksum, final position and age match before comparing timings. Check the report for fallback execution.

```sh
blitprof --jit --output jit.json tests/benchmarks/native_simulation.bl
```

### Measure a compiled image
