
# Hanshow 420Q-N — Agent Development Rules

## Toolchain compatibility

This firmware uses the legacy Telink TC32 GCC 4.5.1 compiler and SDK. It is not a modern GCC/Clang project.

- Do not include `<stdbool.h>` in firmware headers or source files that interact with the Telink SDK.
- The SDK defines its own `bool` type in `components/common/types.h`.
- Prefer `uint8_t` for Boolean-like protocol return values.
- Preserve compatibility with the existing compiler and C language version.
- Do not introduce unsupported compiler extensions, standard library features, or dependencies.
- Do not modify the bundled SDK merely to silence compilation errors.

## Mandatory verification

Before declaring any firmware implementation complete:

1. Run the existing host-side unit tests.
2. Run an actual firmware build using the bundled TC32 toolchain.
3. If developing on Windows, use `Firmware/makeit.exe` where supported.
4. If developing on Linux, use the repository's existing Makefile and bundled `tc32_linux` toolchain.
5. Inspect the complete compiler and linker output.
6. Fix all compilation and linking errors.
7. Confirm that `ATC_Paper.bin` was generated successfully.
8. Never claim that a build passed unless it actually completed.

Editor diagnostics, Clang checks, unit tests, and static analysis do not replace the target firmware build.

If the TC32 toolchain cannot execute in the current environment, explicitly report that limitation. Do not claim successful compilation.

## GitHub Actions

After pushing a firmware change:

1. Check the relevant GitHub Actions workflow.
2. Inspect the workflow result and logs.
3. If the build fails, fix the root cause and repeat verification.
4. Report the final commit hash and build status.

A task is not considered build-verified until the target firmware compiles successfully.

## Hardware safety

- Preserve BLE advertising, connection handling, PING/PONG, and diagnostic services.
- Never access PA7 because it is shared with SWire.
- Do not modify unrelated flash regions or factory waveform data.
- Keep BUSY (PA1) input-only.
- Do not initialize unknown EPD power-control pins.
- Do not flash hardware automatically.
- Treat successful compilation and hardware validation as separate milestones.

## Required script-system integration for new panel features

Every future EPD control, GPIO/power, SPI transfer, readback, initialization,
waveform, or diagnostic feature added to standalone BLE commands MUST also be
addressable through the uploadable `epd_script` engine (either by an existing
opcode or a new validated opcode). Preserve the current protocol and default
behavior of old bytecode; add a capability bit for new scripting functions.
Document both the standalone command and script encoding, and add host tests
covering dry-run isolation, physical execution, failures, disconnect cleanup
and resource ownership. Do not mark a feature finished if only the standalone
BLE command can invoke it.
