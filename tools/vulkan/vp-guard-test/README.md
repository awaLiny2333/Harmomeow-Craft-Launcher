# vp-guard-test — host regression for `meowvpguard.c`

`meowvpguard.c` is the SPIR-V guard for Vulkan's
`vertexPipelineStoresAndAtomics` feature used by the `meowvulkan` shim
(`libs/meowcraftlib/src/main/cpp/meowcraftbridge/`). This directory is a
**host-only, self-contained** regression test for that guard: no Vulkan
loader/headers, no device, no network, no Java/OHOS SDK, no external test
framework.

The test compiles the production guard (`meowvpguard.c/.h` +
`meowvpguard_tables.h`) directly and drives it with 12 embedded SPIR-V vectors
(`vp_guard_test_vectors.h`). It asserts both the pipeline-time stage checks and
the stage-blind early verdict (including the F3 deferral rule).

## Run

```sh
sh tools/vulkan/vp-guard-test/run.sh
```

The script is path-parameterized relative to itself and can be run from any
working directory. It writes only to a `mktemp` directory removed on exit.
It builds and runs the test twice:

1. plain: `clang -std=c11 -Wall -Wextra -Werror -O2`
2. sanitized: `clang -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined`

Expected output ends with:

```
vp_guard host test: 119 checks, 0 fail
OK: vp-guard host regression passed (plain + ASan/UBSan)
```

Environment overrides:

| Variable | Meaning |
|---|---|
| `CC` | compiler (default `clang`) |
| `MEOW_VP_GUARD_BRIDGE_DIR` | directory containing `meowvpguard.c/.h` (default `<repo>/Harmomeow-Craft-Launcher/libs/meowcraftlib/src/main/cpp/meowcraftbridge`) |

## Coverage

Each embedded module is a hand-assembled SPIR-V 1.5 module (not vendor compiler
output; see "Boundaries" below).

| Vector | Checks |
|---|---|
| `vertex_ssbo_store` | Vertex `OpStore` to `StorageBuffer` rejects (`GATED_STORE`) in strict/semantic/strict_reads; detect reports `WOULD_REJECT`; missing/`NULL` entry name and wrong restricted stage reject fail-closed (`ENTRYPOINT_NOT_FOUND`); Fragment/Compute/Task stage allow |
| `vertex_ssbo_atomic_iadd` | Vertex `OpAtomicIAdd` rejects (`GATED_ATOMIC`) in strict/semantic; detect would-reject |
| `vertex_image_write` | Vertex `OpImageWrite` rejects (`IMAGE_WRITE`); detect would-reject |
| `vertex_helper_chain_store` | `main → helper1 → helper2` indirect write rejects (`GATED_STORE`); detect would-reject |
| `vertex_ssbo_load_nonwritable` | Read-only storage buffer + `NonWritable`: strict/semantic allow; `strict_reads` rejects (`READ_STORAGE_CONSERVATIVE`); detect allows with `would_reject=0` |
| `vertex_ssbo_load_writable` | Read-only storage buffer without `NonWritable`: strict rejects (`VAR_NOT_NONWRITABLE`, VUID-06341); semantic allows; detect would-rejects; early verdict is mode-sensitive (strict early-rejects, semantic early-allows) |
| `fragment_ssbo_store_atomic_imagewrite` | Fragment SSBO store + atomic + `OpImageWrite` allow (not gated); Vertex stage rejects `ENTRYPOINT_NOT_FOUND` |
| `compute_ssbo_store_atomic` | GLCompute SSBO store + atomic allow; Vertex stage rejects `ENTRYPOINT_NOT_FOUND` |
| `malformed_truncated` | Single parsed Vertex entry but structural parse failure: **early verdict 0 (defer)**; `check_stage(Vertex)` rejects (`MODULE_INVALID`), `check_stage(Fragment)` allows; detect mode reports would-reject |
| `unknown_op_in_func` | Unknown opcode in reachable Vertex code: **early verdict 0 (defer)**; `check_stage(Vertex)` rejects (`UNKNOWN_OP`), `check_stage(Fragment)` allows |
| `multi_ep_vertex_bad_fragment_clean` | Two entries (`vbad` Vertex + `fclean` Fragment): **early verdict 0 (defer)**; Vertex `vbad` rejects, Fragment `fclean` allows, wrong stage/entry pairs reject `ENTRYPOINT_NOT_FOUND`; entry introspection (`entry_count`/`entry_info`) verified |
| `stage_matrix_store` | Six entries (Vertex/TC/TE/Geometry/Fragment/GLCompute, all named `main`) in one module: **early verdict 0 (defer)**; restricted stages reject `GATED_STORE`, Fragment/Compute allow; semantic/strict_reads variants |

Additional API edge checks: `meow_vp_mode_name`, `entry_count(NULL)`,
`entry_info(NULL)`, out-of-range entry index, NULL module record (restricted
stage rejects fail-closed, non-restricted stage allows), empty input (`NULL`,
0 words), `meow_vp_module_early_verdict(NULL)`, and `meow_vp_module_destroy(NULL)`.

### Early-verdict (F3) contract asserted

`meow_vp_module_early_verdict()` returns 1 **only** when the module parsed
cleanly (no structural parse errors, no unknown opcodes), has exactly one
`OpEntryPoint`, that entry is a restricted stage (Vertex/TC/TE/Geometry), and
the guard would reject it. Structural parse failures, unknown opcodes, zero or
multiple entry points, non-restricted single entries, clean restricted entries
and `DETECT` mode all return 0 (defer). Correctness is enforced by
`meow_vp_check_stage()` at pipeline time: malformed/unknown/multi-entry modules
still reject restricted stages fail-closed and allow non-restricted stages.

## Boundaries / what this does not cover

- **Host model only.** This does not load `libmeowvulkan.so`, does not call
  Vulkan, and does not exercise the shim's module table, feature stripping,
  `vkCreateDevice`, `vkCreateShaderModule`, `vkCreateGraphicsPipelines`, or
  error-code/marker paths. Those are shim integration work and device A/B
  verification handled by the lead.
- **Synthetic SPIR-V.** The embedded vectors are hand-assembled SPIR-V 1.5
  modules from the vp-guard research test suite. They are structurally valid
  for the guard's parser but were not produced by glslang/shaderc and were not
  run through `spirv-val` or a vendor compiler. Real vendor dumps (84 old dumps)
  and real Iris/MC shader modules are covered by the research evidence and
  on-device checks, not by this directory.
- **Representativeness.** Current vendor dumps contain no restricted-stage
  storage use; read-only storage coverage here is synthetic. Run real modules in
  `detect` mode before enabling a strict mode on device.
- The guard is a static approximation: `OpExtInst` bodies are not inspected,
  pointer `OpBitcast` is conservatively rejected, and `strict`/`strict_reads`
  are intentionally more conservative than the driver. See `meowvpguard.c`
  header for the full L1/L2/fail-closed policy.

## Files

| File | Purpose |
|---|---|
| `run.sh` | build + run plain and ASan/UBSan variants |
| `vp_guard_test.c` | assertions and test driver |
| `vp_guard_test_vectors.h` | 12 embedded SPIR-V vectors as `uint32_t` arrays |
| `README.md` | this document |
